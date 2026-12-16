#include "vulcan/diff_verifier.hpp"

#include "vulcan/process.hpp"

#include <algorithm>
#include <cstdlib>
#include <fstream>

namespace vulcan {
namespace {

constexpr std::size_t kMaxReportedFailures = 5;
constexpr std::size_t kMaxQuotedLine = 120;

bool write_file(const std::filesystem::path& path, std::string_view content) {
    std::ofstream out(path, std::ios::binary | std::ios::trunc);
    out.write(content.data(), static_cast<std::streamsize>(content.size()));
    return static_cast<bool>(out);
}

std::string quote_line(std::string_view line) {
    std::string out = "\"";
    out += line.substr(0, kMaxQuotedLine);
    if (line.size() > kMaxQuotedLine) out += "...";
    out += '"';
    return out;
}

std::vector<std::string_view> split_lines(std::string_view text) {
    std::vector<std::string_view> lines;
    if (text.empty()) return lines;
    std::size_t start = 0;
    while (start <= text.size()) {
        const auto end = text.find('\n', start);
        if (end == std::string_view::npos) {
            lines.push_back(text.substr(start));
            break;
        }
        lines.push_back(text.substr(start, end - start));
        start = end + 1;
        if (start == text.size()) break;
    }
    return lines;
}

std::string case_label(const BehaviorTestCase& test, std::size_t index) {
    std::string label = "case " + std::to_string(index + 1);
    if (!test.name.empty()) label += " '" + test.name + "'";
    return label;
}

bool has_trusted_expectation(const BehaviorTestCase& test) {
    return test.trusted_expectation && test.expected_stdout.has_value();
}

std::string ms_text(std::chrono::milliseconds ms) { return std::to_string(ms.count()) + " ms"; }

}  // namespace

std::vector<std::string> reference_interpreter_candidates(SourceLanguage language) {
    std::vector<std::string> names;
    const char* override_var = nullptr;
    switch (language) {
        case SourceLanguage::Python:
            override_var = "VULCAN_PYTHON";
#ifdef _WIN32
            names = {"python", "python3"};  // python3.exe is often only a Microsoft Store stub
#else
            names = {"python3", "python"};
#endif
            break;
        case SourceLanguage::Ruby:
            override_var = "VULCAN_RUBY";
            names = {"ruby"};
            break;
        case SourceLanguage::Assembly:
        case SourceLanguage::Auto:
            return names;
    }
    if (const char* value = std::getenv(override_var); value && *value) {  // NOLINT(concurrency-mt-unsafe)
        names.insert(names.begin(), value);
    }
    return names;
}

std::string normalize_output(std::string_view text) {
    std::string unified;
    unified.reserve(text.size());
    for (std::size_t i = 0; i < text.size(); ++i) {
        if (text[i] == '\r') {
            unified += '\n';
            if (i + 1 < text.size() && text[i + 1] == '\n') ++i;
        } else {
            unified += text[i];
        }
    }
    std::string out;
    out.reserve(unified.size());
    for (const std::string_view line : split_lines(unified)) {
        const auto last = line.find_last_not_of(" \t");
        out += last == std::string_view::npos ? std::string_view{} : line.substr(0, last + 1);
        out += '\n';
    }
    while (!out.empty() && out.back() == '\n') out.pop_back();
    if (!out.empty()) out += '\n';
    return out;
}

std::string describe_difference(std::string_view expected, std::string_view actual) {
    if (expected == actual) return {};
    const auto want = split_lines(expected);
    const auto got = split_lines(actual);
    const std::size_t common = std::min(want.size(), got.size());
    for (std::size_t i = 0; i < common; ++i) {
        if (want[i] != got[i]) {
            return "line " + std::to_string(i + 1) + ": expected " + quote_line(want[i]) + ", got " +
                   quote_line(got[i]);
        }
    }
    if (want.size() > got.size()) {
        return "missing output from line " + std::to_string(got.size() + 1) + ": expected " +
               quote_line(want[got.size()]);
    }
    return "unexpected extra output at line " + std::to_string(want.size() + 1) + ": " + quote_line(got[want.size()]);
}

DiffVerifier::DiffVerifier(CompilerInfo compiler, DiffOptions options, ExecutableLocator locate)
    : compiler_(std::move(compiler)), options_(options), locate_(std::move(locate)) {
    if (!locate_) locate_ = [](std::string_view name) { return find_executable(name); };
}

std::optional<ReferenceRuntime> DiffVerifier::find_reference_runtime(SourceLanguage language) const {
    for (const std::string& name : reference_interpreter_candidates(language)) {
        const auto path = locate_(name);
        if (!path) continue;
        ReferenceRuntime runtime;
        runtime.name = std::filesystem::path(name).filename().string();
        runtime.argv = {path->string()};
        if (language == SourceLanguage::Python) {
            runtime.argv.insert(runtime.argv.end(), {"-X", "utf8"});  // byte-stable stdout on every OS
            runtime.script_name = "reference.py";
        } else {
            runtime.script_name = "reference.rb";
        }
        return runtime;
    }
    return std::nullopt;
}

DiffReport DiffVerifier::compare_programs(const std::vector<std::string>& reference_argv,
                                          const std::vector<std::string>& candidate_argv,
                                          std::span<const BehaviorTestCase> cases,
                                          const std::filesystem::path& work_dir) const {
    DiffReport report;
    report.oracle = reference_argv.empty() ? "expected outputs" : std::filesystem::path(reference_argv.front()).stem().string();

    // Separate working directories so neither program sees files the other wrote.
    const std::filesystem::path ref_dir = work_dir / "ref";
    const std::filesystem::path cpp_dir = work_dir / "cpp";
    std::error_code ec;
    std::filesystem::create_directories(ref_dir, ec);
    std::filesystem::create_directories(cpp_dir, ec);

    auto run = [&](const std::vector<std::string>& base, const BehaviorTestCase& test,
                   const std::filesystem::path& stdin_path, const std::filesystem::path& dir) {
        ProcessSpec spec;
        spec.argv = base;
        spec.argv.insert(spec.argv.end(), test.args.begin(), test.args.end());
        spec.working_dir = dir;
        spec.timeout = options_.run_timeout;
        spec.stdin_path = stdin_path;
        spec.separate_stderr = true;
        spec.max_output_bytes = options_.max_output_bytes;
        return run_process(spec);
    };

    std::size_t reported = 0;
    for (std::size_t i = 0; i < cases.size(); ++i) {
        const BehaviorTestCase& test = cases[i];
        TestCaseOutcome outcome;
        outcome.name = test.name.empty() ? "case " + std::to_string(i + 1) : test.name;
        outcome.stdin_data = test.stdin_data;
        outcome.args = test.args;

        const std::filesystem::path stdin_path = work_dir / ("case_" + std::to_string(i + 1) + ".stdin");
        if (!write_file(stdin_path, test.stdin_data)) {
            outcome.inconclusive = true;
            outcome.detail = "could not write the stdin payload";
            report.cases.push_back(std::move(outcome));
            continue;
        }

        // Expected behaviour: the reference runtime, or a trusted expectation.
        if (!reference_argv.empty()) {
            const ProcessResult ref = run(reference_argv, test, stdin_path, ref_dir);
            if (!ref.launched || ref.timed_out) {
                outcome.inconclusive = true;
                outcome.detail = !ref.launched ? "reference runtime failed to start: " + ref.error
                                               : "reference runtime timed out after " + ms_text(options_.run_timeout);
                report.cases.push_back(std::move(outcome));
                continue;
            }
            outcome.expected_stdout = normalize_output(ref.output);
            outcome.expected_exit_code = ref.exit_code;
        } else if (has_trusted_expectation(test)) {
            outcome.expected_stdout = normalize_output(*test.expected_stdout);
            outcome.expected_exit_code = test.expected_exit_code.value_or(0);
        } else {
            outcome.inconclusive = true;
            outcome.detail = "no reference runtime and no trusted expected output";
            report.cases.push_back(std::move(outcome));
            continue;
        }

        const ProcessResult cpp = run(candidate_argv, test, stdin_path, cpp_dir);
        outcome.actual_stdout = normalize_output(cpp.output);
        outcome.actual_exit_code = cpp.exit_code;
        outcome.actual_stderr = cpp.error_output;
        outcome.timed_out = cpp.timed_out;
        ++report.test_cases_run;

        std::vector<std::string> problems;
        if (!cpp.launched) {
            problems.push_back("C++ binary failed to start: " + cpp.error);
        } else if (cpp.timed_out) {
            problems.push_back("C++ binary timed out after " + ms_text(options_.run_timeout));
        } else {
            if (cpp.exit_code != outcome.expected_exit_code) {
                problems.push_back("exit code expected " + std::to_string(outcome.expected_exit_code) + ", got " +
                                   std::to_string(cpp.exit_code));
            }
            if (std::string diff = describe_difference(outcome.expected_stdout, outcome.actual_stdout); !diff.empty()) {
                problems.push_back("stdout " + diff);
            }
        }
        outcome.passed = problems.empty();
        for (const auto& problem : problems) {
            if (!outcome.detail.empty()) outcome.detail += "; ";
            outcome.detail += problem;
        }
        if (outcome.passed) {
            ++report.test_cases_passed;
        } else if (reported++ < kMaxReportedFailures) {
            report.mismatch_details += case_label(test, i) + ": " + outcome.detail + "\n";
        }
        report.cases.push_back(std::move(outcome));
    }

    if (report.test_cases_run == 0) {
        report.status = DiffStatus::Error;
        report.mismatch_details = "no test case produced a conclusive reference result";
        if (!report.cases.empty()) report.mismatch_details += " (" + report.cases.front().detail + ")";
    } else if (report.test_cases_passed == report.test_cases_run) {
        report.status = DiffStatus::Passed;
    } else {
        report.status = DiffStatus::Mismatch;
        const int failed = report.test_cases_run - report.test_cases_passed;
        if (static_cast<std::size_t>(failed) > kMaxReportedFailures) {
            report.mismatch_details += "... and " + std::to_string(failed - static_cast<int>(kMaxReportedFailures)) +
                                       " more failing case(s)\n";
        }
    }
    return report;
}

DiffReport DiffVerifier::verify(const BehaviorCheck& check) const {
    DiffReport report;
    if (check.cases.empty()) {
        report.mismatch_details = "no test cases";
        return report;
    }

    std::optional<ReferenceRuntime> runtime;
    if (check.language == SourceLanguage::Python || check.language == SourceLanguage::Ruby) {
        runtime = find_reference_runtime(check.language);
    }
    if (!runtime) {
        const bool harness = std::all_of(check.cases.begin(), check.cases.end(), has_trusted_expectation);
        if (!harness) {
            report.status = DiffStatus::SkippedRuntimeMissing;
            if (check.language == SourceLanguage::Assembly) {
                report.mismatch_details =
                    "assembly has no standalone test harness; supply expected_stdout for every case in --test-inputs";
            } else {
                std::string tried;
                for (const auto& name : reference_interpreter_candidates(check.language)) {
                    tried += tried.empty() ? name : ", " + name;
                }
                report.mismatch_details = "reference interpreter not found on PATH (tried: " + tried + ")";
            }
            return report;
        }
    }

    const TempDirectory temp;
    if (!temp.valid()) {
        report.status = DiffStatus::Error;
        report.mismatch_details = "could not create a temporary directory";
        return report;
    }

    const ExecutableBuild build = build_executable(compiler_, check.cpp_code, temp.path(), options_.build_timeout);
    if (!build.compile.success) {
        report.status = DiffStatus::BuildFailed;
        report.build_diagnostics = build.compile.diagnostics;
        report.mismatch_details = "the C++ translation could not be linked into an executable";
        return report;
    }

    std::vector<std::string> reference_argv;
    if (runtime) {
        const std::filesystem::path script = temp.path() / runtime->script_name;
        if (!write_file(script, check.source)) {
            report.status = DiffStatus::Error;
            report.mismatch_details = "could not write the reference script";
            return report;
        }
        reference_argv = runtime->argv;
        reference_argv.push_back(script.string());
    }

    report = compare_programs(reference_argv, {build.executable.string()}, check.cases, temp.path());
    if (runtime) report.oracle = runtime->name;
    return report;
}

}  // namespace vulcan
