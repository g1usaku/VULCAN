// VULCAN CLI entry point: argument parsing, file I/O and exit codes only.
#include "vulcan/batch_runner.hpp"
#include "vulcan/cli_options.hpp"
#include "vulcan/compiler_verifier.hpp"
#include "vulcan/diff_verifier.hpp"
#include "vulcan/file_io.hpp"
#include "vulcan/http_transport.hpp"
#include "vulcan/llm_client.hpp"
#include "vulcan/pipeline.hpp"
#include "vulcan/report_writer.hpp"
#include "vulcan/summary.hpp"
#include "vulcan/test_cases.hpp"
#include "vulcan/types.hpp"

#include <chrono>
#include <filesystem>
#include <iostream>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace {

constexpr std::string_view kVersion = "0.1.0";

enum ExitCode : int {
    kExitOk = 0,
    kExitUsage = 64,
    kExitInput = 66,
    kExitConfig = 78,
    kExitTranspileFailed = 2,
    kExitBehaviorMismatch = 3,
    kExitIo = 74,
};

using Clock = std::chrono::steady_clock;

/// Validates the output path before any network call is made.
std::string validate_output(const std::filesystem::path& output, const std::filesystem::path& input) {
    std::error_code ec;
    if (std::filesystem::is_directory(output, ec)) return "output path is a directory: " + output.string();
    if (std::filesystem::exists(output, ec) && std::filesystem::equivalent(output, input, ec)) {
        return "refusing to overwrite the input file";
    }
    const std::filesystem::path parent = std::filesystem::absolute(output, ec).parent_path();
    if (!std::filesystem::is_directory(parent, ec)) return "output directory does not exist: " + parent.string();
    return {};
}

std::string validate_report_path(const std::filesystem::path& report) {
    std::error_code ec;
    if (std::filesystem::is_directory(report, ec)) return "--report path is a directory: " + report.string();
    const std::filesystem::path parent = std::filesystem::absolute(report, ec).parent_path();
    if (!std::filesystem::is_directory(parent, ec)) return "--report directory does not exist: " + parent.string();
    return {};
}

std::string validate_output_dir(const std::filesystem::path& output_dir) {
    std::error_code ec;
    if (std::filesystem::exists(output_dir, ec) && !std::filesystem::is_directory(output_dir, ec)) {
        return "--output-dir exists and is not a directory: " + output_dir.string();
    }
    return {};
}

vulcan::TranspileRequest make_request_template(const vulcan::CliOptions& options) {
    vulcan::TranspileRequest request;
    request.language = options.language;
    request.max_retries = options.max_retries;
    request.metadata.assembly.architecture = options.arch;
    // --verify-behavior is implied by --test-inputs / --auto-tests; without either it auto-generates tests.
    request.verify_behavior = options.verify_behavior.value_or(options.test_inputs.has_value() || options.auto_tests);
    request.max_behavior_retries = options.behavior_retries;
    request.auto_generate_tests = request.verify_behavior && !options.test_inputs;
    return request;
}

/// Shared runtime: LLM configuration, compiler and verifiers.
struct Runtime {
    vulcan::LlmConfig llm;
    vulcan::CompilerInfo compiler;
};

/// Loads the LLM config and detects the compiler; prints the error and returns nullopt on failure.
std::optional<Runtime> load_runtime(const vulcan::CliOptions& options) {
    vulcan::LlmOverrides overrides;
    overrides.provider = options.provider;
    if (options.timeout_seconds) overrides.timeout = std::chrono::seconds{*options.timeout_seconds};
    vulcan::LlmConfigResult config = vulcan::load_llm_config_from_environment(overrides);
    if (!config.config) {
        std::cerr << "vulcan: " << config.error << '\n';
        return std::nullopt;
    }
    const auto compiler = vulcan::detect_compiler();
    if (!compiler) {
        std::cerr << "vulcan: no supported C++ compiler found (install g++/clang++ or run from a VS Developer "
                     "PowerShell for cl; or set VULCAN_CXX)\n";
        return std::nullopt;
    }
    return Runtime{std::move(*config.config), *compiler};
}

bool write_report_or_warn(const vulcan::BatchReport& report, const std::filesystem::path& path) {
    if (const std::string error = vulcan::write_report(report, path); !error.empty()) {
        std::cerr << "vulcan: " << error << '\n';
        return false;
    }
    std::cerr << "vulcan: wrote report " << path.string() << '\n';
    return true;
}

int run_batch(const vulcan::CliOptions& options) {
    if (const std::string error = validate_output_dir(options.output_dir); !error.empty()) {
        std::cerr << "vulcan: " << error << '\n';
        return kExitIo;
    }
    if (options.report) {
        if (const std::string error = validate_report_path(*options.report); !error.empty()) {
            std::cerr << "vulcan: " << error << '\n';
            return kExitIo;
        }
    }
    vulcan::ScanOptions scan_options;
    scan_options.excludes = options.excludes;
    scan_options.use_default_excludes = options.default_excludes;
    const vulcan::ScanResult scan = vulcan::scan_directory(options.input_dir, options.output_dir, scan_options);
    if (!scan.ok()) {
        std::cerr << "vulcan: " << scan.error << '\n';
        return kExitInput;
    }
    if (scan.files.empty()) {
        std::cerr << "vulcan: no supported source files (.py, .rb, .asm, .s) found in " << options.input_dir.string()
                  << '\n';
        return kExitInput;
    }

    const auto runtime = load_runtime(options);
    if (!runtime) return kExitConfig;

    const vulcan::CompilerVerifier verifier(runtime->compiler);
    vulcan::DiffOptions diff_options;
    diff_options.run_timeout = std::chrono::seconds{options.test_timeout_seconds};
    const vulcan::DiffVerifier diff_verifier(runtime->compiler, diff_options);

    vulcan::BatchOptions batch;
    batch.jobs = options.jobs;
    batch.request_template = make_request_template(options);
    batch.progress = [](std::size_t done, std::size_t total, const vulcan::BatchFileResult& result) {
        std::cerr << vulcan::render_progress_line(done, total, result) << '\n';
    };
    if (options.verbose) {
        batch.log = [](std::string_view message) { std::cerr << "[vulcan] " << message << '\n'; };
    }

    const vulcan::LlmConfig& llm_config = runtime->llm;
    vulcan::TranspilerFactory factory = [&llm_config, &verifier, &diff_verifier]() -> vulcan::TranspileFn {
        // One client (and HTTP transport) per worker thread.
        auto llm = std::make_shared<vulcan::HttpLlmClient>(llm_config, vulcan::make_default_transport());
        return [llm, &verifier, &diff_verifier](const vulcan::TranspileRequest& request, const vulcan::LogFn& log) {
            const vulcan::Pipeline pipeline(*llm, verifier, diff_verifier, log);
            return pipeline.run(request);
        };
    };

    std::cerr << "vulcan: translating " << scan.files.size() << " file(s) from " << options.input_dir.string()
              << " with " << vulcan::describe_endpoint(llm_config) << ", compiler "
              << runtime->compiler.executable.string() << ", jobs " << options.jobs << '\n';
    for (const std::string& skipped : scan.skipped) std::cerr << "vulcan: skipped " << skipped << '\n';

    const vulcan::BatchRunner runner(std::move(factory), std::move(batch));
    vulcan::BatchReport report = runner.run(scan.files);
    report.input_dir = options.input_dir;
    report.output_dir = options.output_dir;
    report.backend = vulcan::describe_endpoint(llm_config);
    report.skipped = scan.skipped;

    std::cerr << '\n' << vulcan::render_batch_table(report);
    if (options.report && !write_report_or_warn(report, *options.report)) return kExitIo;

    if (report.failed() == 0) return kExitOk;
    const bool only_mismatches = report.failed() == report.count(vulcan::BatchFileStatus::BehaviorMismatch);
    return only_mismatches ? kExitBehaviorMismatch : kExitTranspileFailed;
}

int run_single(const vulcan::CliOptions& options) {
    vulcan::TranspileRequest request = make_request_template(options);
    request.input_path = options.input;
    if (request.verify_behavior && options.test_inputs) {
        vulcan::TestCaseLoadResult loaded = vulcan::load_test_cases(*options.test_inputs);
        if (!loaded.ok()) {
            std::cerr << "vulcan: --test-inputs: " << loaded.error << '\n';
            return kExitInput;
        }
        request.test_cases = std::move(loaded.cases);
    }
    if (const std::string error = vulcan::read_source_file(options.input, request.source); !error.empty()) {
        std::cerr << "vulcan: " << error << '\n';
        return kExitInput;
    }
    if (options.output) {
        if (const std::string error = validate_output(*options.output, options.input); !error.empty()) {
            std::cerr << "vulcan: " << error << '\n';
            return kExitIo;
        }
    }
    if (options.report) {
        if (const std::string error = validate_report_path(*options.report); !error.empty()) {
            std::cerr << "vulcan: " << error << '\n';
            return kExitIo;
        }
    }

    const auto runtime = load_runtime(options);
    if (!runtime) return kExitConfig;

    const bool verbose = options.verbose;
    vulcan::LogFn log = [verbose](std::string_view message) {
        if (verbose) std::cerr << "[vulcan] " << message << '\n';
    };
    log("LLM: " + vulcan::describe_endpoint(runtime->llm) + "; compiler: " + runtime->compiler.executable.string());

    vulcan::HttpLlmClient llm(runtime->llm, vulcan::make_default_transport());
    const vulcan::CompilerVerifier verifier(runtime->compiler);
    vulcan::DiffOptions diff_options;
    diff_options.run_timeout = std::chrono::seconds{options.test_timeout_seconds};
    const vulcan::DiffVerifier diff_verifier(runtime->compiler, diff_options);
    const vulcan::Pipeline pipeline(llm, verifier, diff_verifier, log);

    const auto started = Clock::now();
    const vulcan::TranspileResult result = pipeline.run(request);
    const auto elapsed = std::chrono::duration_cast<std::chrono::milliseconds>(Clock::now() - started);

    int exit_code = kExitOk;
    const bool show_summary = request.verify_behavior || options.verbose;
    if (!result.success) {
        std::cerr << "vulcan: " << result.error << '\n';
        const bool behaviour_failed = result.behavior.status == vulcan::DiffStatus::Mismatch;
        if (!behaviour_failed && !result.history.empty() && !result.history.back().success) {
            std::cerr << "--- last compiler diagnostics ---\n" << result.history.back().diagnostics << '\n';
        }
        if (show_summary) std::cerr << '\n' << vulcan::render_summary(result);
        exit_code = behaviour_failed ? kExitBehaviorMismatch : kExitTranspileFailed;
    } else {
        if (show_summary) std::cerr << vulcan::render_summary(result) << '\n';
        if (options.output) {
            if (const std::string error = vulcan::write_text_file(*options.output, result.cpp_code); !error.empty()) {
                std::cerr << "vulcan: " << error << '\n';
                return kExitIo;
            }
            std::string source_kind(to_display_name(result.language));
            if (result.language == vulcan::SourceLanguage::Assembly &&
                result.metadata.assembly.architecture != vulcan::AsmArchitecture::Unknown) {
                source_kind = std::string(to_display_name(result.metadata.assembly.architecture)) + " " + source_kind;
            }
            std::cerr << "vulcan: wrote " << options.output->string() << " (" << source_kind << ", verified in "
                      << result.attempts << " attempt(s))\n";
        } else {
            std::cout << result.cpp_code;
        }
    }

    if (options.report) {
        vulcan::BatchReport report;
        report.backend = vulcan::describe_endpoint(runtime->llm);
        report.elapsed = elapsed;
        report.files.push_back(vulcan::summarize_result(
            options.input, options.output.value_or(std::filesystem::path("(stdout)")), result, elapsed));
        if (!write_report_or_warn(report, *options.report) && exit_code == kExitOk) exit_code = kExitIo;
    }
    return exit_code;
}

}  // namespace

int main(int argc, char** argv) {
    const std::vector<std::string_view> args(argv + 1, argv + argc);
    vulcan::CliOptions options;
    if (const std::string error = vulcan::parse_cli_arguments(args, options); !error.empty()) {
        std::cerr << "vulcan: " << error << "\nTry 'vulcan --help'.\n";
        return kExitUsage;
    }
    if (options.show_help) {
        vulcan::print_cli_help(std::cout, kVersion);
        return kExitOk;
    }
    if (options.show_version) {
        std::cout << "vulcan " << kVersion << '\n';
        return kExitOk;
    }
    return options.batch() ? run_batch(options) : run_single(options);
}
