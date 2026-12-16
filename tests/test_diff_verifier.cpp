#include "test_framework.hpp"
#include "vulcan/diff_verifier.hpp"
#include "vulcan/process.hpp"

#include <algorithm>
#include <filesystem>

using namespace vulcan;

namespace {

BehaviorTestCase stdin_case(std::string name, std::string input) {
    BehaviorTestCase test;
    test.name = std::move(name);
    test.stdin_data = std::move(input);
    return test;
}

std::optional<std::filesystem::path> nothing_installed(std::string_view) { return std::nullopt; }

DiffOptions fast_options() {
    DiffOptions options;
    options.run_timeout = std::chrono::milliseconds{3000};
    return options;
}

}  // namespace

TEST_CASE("normalize_output unifies line endings and trailing whitespace") {
    CHECK(normalize_output("a\r\nb\r\n") == "a\nb\n");
    CHECK(normalize_output("a  \t\nb") == "a\nb\n");
    CHECK(normalize_output("a\n\n\n") == "a\n");
    CHECK(normalize_output("\n\n") == "");
    CHECK(normalize_output("") == "");
    CHECK(normalize_output("x\ry") == "x\ny\n");
    CHECK(normalize_output("  lead\n\nmid\n") == "  lead\n\nmid\n");  // leading spaces and inner blanks kept
}

TEST_CASE("describe_difference pinpoints the first differing line") {
    CHECK(describe_difference("a\nb\n", "a\nb\n").empty());
    CHECK(describe_difference("a\nb\n", "a\nc\n") == "line 2: expected \"b\", got \"c\"");
    CHECK(describe_difference("a\nb\n", "a\n").find("missing output from line 2") != std::string::npos);
    CHECK(describe_difference("a\n", "a\nz\n").find("extra output at line 2") != std::string::npos);
}

TEST_CASE("reference interpreters are chosen per language") {
    const auto python = reference_interpreter_candidates(SourceLanguage::Python);
    CHECK(std::find(python.begin(), python.end(), "python3") != python.end());
    CHECK(std::find(python.begin(), python.end(), "python") != python.end());
    const auto ruby = reference_interpreter_candidates(SourceLanguage::Ruby);
    CHECK(std::find(ruby.begin(), ruby.end(), "ruby") != ruby.end());
    CHECK(reference_interpreter_candidates(SourceLanguage::Assembly).empty());
}

TEST_CASE("DiffVerifier skips with SkippedRuntimeMissing when the interpreter is absent") {
    const DiffVerifier verifier({CompilerKind::Gcc, "/nonexistent/g++"}, fast_options(), nothing_installed);
    const std::vector<BehaviorTestCase> cases{stdin_case("one", "1\n")};
    for (const auto language : {SourceLanguage::Python, SourceLanguage::Ruby}) {
        const auto report = verifier.verify({language, "print(1)\n", "int main(){}\n", cases});
        CHECK(report.status == DiffStatus::SkippedRuntimeMissing);
        CHECK(report.mismatch_details.find("not found") != std::string::npos);
        CHECK(report.test_cases_run == 0);
        CHECK(!report.passed());
    }
}

TEST_CASE("DiffVerifier skips assembly without a standalone harness") {
    const DiffVerifier verifier({CompilerKind::Gcc, "/nonexistent/g++"}, fast_options(), nothing_installed);
    std::vector<BehaviorTestCase> cases{stdin_case("generated", "")};
    cases[0].expected_stdout = "42\n";
    cases[0].trusted_expectation = false;  // LLM guesses are not an oracle
    const auto report = verifier.verify({SourceLanguage::Assembly, "ret\n", "int main(){}\n", cases});
    CHECK(report.status == DiffStatus::SkippedRuntimeMissing);
    CHECK(report.mismatch_details.find("harness") != std::string::npos);
}

TEST_CASE("DiffVerifier reports NotRun without test cases") {
    const DiffVerifier verifier({CompilerKind::Gcc, "/nonexistent/g++"}, fast_options(), nothing_installed);
    const auto report = verifier.verify({SourceLanguage::Python, "print(1)\n", "int main(){}\n", {}});
    CHECK(report.status == DiffStatus::NotRun);
}

#ifndef _WIN32
TEST_CASE("compare_programs matches identical behaviour and flags stdout mismatches") {
    const auto cat = find_executable("cat");
    const auto echo = find_executable("echo");
    REQUIRE(cat.has_value());
    REQUIRE(echo.has_value());
    const DiffVerifier verifier({CompilerKind::Gcc, "/usr/bin/g++"}, fast_options());
    const TempDirectory temp;
    REQUIRE(temp.valid());
    const std::vector<BehaviorTestCase> cases{stdin_case("normal", "1 2 3\n"), stdin_case("empty", ""),
                                              stdin_case("crlf", "x\r\n")};

    const auto same = verifier.compare_programs({cat->string()}, {cat->string()}, cases, temp.path());
    CHECK(same.status == DiffStatus::Passed);
    CHECK(same.test_cases_run == 3);
    CHECK(same.test_cases_passed == 3);

    const auto differ = verifier.compare_programs({cat->string()}, {echo->string(), "nope"}, cases, temp.path());
    CHECK(differ.status == DiffStatus::Mismatch);
    CHECK(differ.test_cases_passed == 0);
    REQUIRE(differ.cases.size() == 3);
    CHECK(differ.cases[0].expected_stdout == "1 2 3\n");
    CHECK(differ.cases[0].actual_stdout == "nope\n");
    CHECK(differ.cases[0].detail.find("line 1: expected \"1 2 3\", got \"nope\"") != std::string::npos);
    CHECK(differ.mismatch_details.find("case 1 'normal'") != std::string::npos);
}

TEST_CASE("compare_programs compares exit codes and passes arguments verbatim") {
    const auto t = find_executable("true");
    const auto f = find_executable("false");
    const auto echo = find_executable("echo");
    REQUIRE(t && f && echo);
    const DiffVerifier verifier({CompilerKind::Gcc, "/usr/bin/g++"}, fast_options());
    const TempDirectory temp;
    const std::vector<BehaviorTestCase> plain{stdin_case("exit", "")};
    const auto report = verifier.compare_programs({t->string()}, {f->string()}, plain, temp.path());
    CHECK(report.status == DiffStatus::Mismatch);
    REQUIRE(report.cases.size() == 1);
    CHECK(report.cases[0].detail.find("exit code expected 0, got 1") != std::string::npos);

    BehaviorTestCase args_case = stdin_case("args", "");
    args_case.args = {"$(id)", "a;b"};
    const std::vector<BehaviorTestCase> with_args{args_case};
    const auto echoed = verifier.compare_programs({echo->string()}, {echo->string()}, with_args, temp.path());
    CHECK(echoed.status == DiffStatus::Passed);
    REQUIRE(echoed.cases.size() == 1);
    CHECK(echoed.cases[0].actual_stdout == "$(id) a;b\n");
}

TEST_CASE("compare_programs kills a hanging C++ binary and marks the case failed") {
    const auto cat = find_executable("cat");
    const auto sleep = find_executable("sleep");
    REQUIRE(cat && sleep);
    DiffOptions options;
    options.run_timeout = std::chrono::milliseconds{250};
    const DiffVerifier verifier({CompilerKind::Gcc, "/usr/bin/g++"}, options);
    const TempDirectory temp;
    const std::vector<BehaviorTestCase> cases{stdin_case("hang", "1\n")};
    const auto start = std::chrono::steady_clock::now();
    const auto report = verifier.compare_programs({cat->string()}, {sleep->string(), "30"}, cases, temp.path());
    CHECK(std::chrono::steady_clock::now() - start < std::chrono::seconds{5});
    CHECK(report.status == DiffStatus::Mismatch);
    REQUIRE(report.cases.size() == 1);
    CHECK(report.cases[0].timed_out);
    CHECK(report.cases[0].detail.find("timed out") != std::string::npos);

    // A hanging *reference* makes the case inconclusive rather than failed.
    const auto ref_hang = verifier.compare_programs({sleep->string(), "30"}, {cat->string()}, cases, temp.path());
    CHECK(ref_hang.status == DiffStatus::Error);
    CHECK(ref_hang.test_cases_run == 0);
    REQUIRE(ref_hang.cases.size() == 1);
    CHECK(ref_hang.cases[0].inconclusive);
}

TEST_CASE("compare_programs uses trusted expected outputs when there is no reference") {
    const auto cat = find_executable("cat");
    REQUIRE(cat.has_value());
    const DiffVerifier verifier({CompilerKind::Gcc, "/usr/bin/g++"}, fast_options());
    const TempDirectory temp;
    BehaviorTestCase good = stdin_case("good", "7\n");
    good.expected_stdout = "7\r\n";
    BehaviorTestCase bad = stdin_case("bad", "8\n");
    bad.expected_stdout = "9\n";
    const std::vector<BehaviorTestCase> cases{good, bad};
    const auto report = verifier.compare_programs({}, {cat->string()}, cases, temp.path());
    CHECK(report.oracle == "expected outputs");
    CHECK(report.status == DiffStatus::Mismatch);
    CHECK(report.test_cases_passed == 1);
}
#endif

TEST_CASE("DiffVerifier end to end against a real Python interpreter") {
    const auto compiler = detect_compiler();
    const DiffVerifier verifier(compiler.value_or(CompilerInfo{}), fast_options());
    if (!compiler || !verifier.find_reference_runtime(SourceLanguage::Python)) {
        std::cout << "  (skipped: needs a C++ compiler and python3 on PATH)\n";
        return;
    }
    const std::string python = "import sys\nn = int(sys.stdin.read() or 0)\nprint(n // 2)\nsys.exit(1 if n < 0 else 0)\n";
    const std::string good = R"(#include <iostream>
int main() {
    long long n = 0;
    std::cin >> n;
    long long q = n / 2;
    if ((n % 2 != 0) && (n < 0)) --q;  // Python floors toward -inf
    std::cout << q << '\n';
    return n < 0 ? 1 : 0;
}
)";
    const std::string truncating = R"(#include <iostream>
int main() {
    long long n = 0;
    std::cin >> n;
    std::cout << n / 2 << '\n';
    return n < 0 ? 1 : 0;
}
)";
    const std::vector<BehaviorTestCase> cases{stdin_case("even", "10\n"), stdin_case("empty", ""),
                                              stdin_case("negative odd", "-7\n")};
    const auto pass = verifier.verify({SourceLanguage::Python, python, good, cases});
    CHECK(pass.status == DiffStatus::Passed);
    CHECK(pass.test_cases_run == 3);
    CHECK(pass.oracle.find("python") != std::string::npos);

    const auto fail = verifier.verify({SourceLanguage::Python, python, truncating, cases});
    CHECK(fail.status == DiffStatus::Mismatch);
    CHECK(fail.test_cases_passed == 2);
    CHECK(fail.mismatch_details.find("negative odd") != std::string::npos);
    CHECK(fail.mismatch_details.find("expected \"-4\", got \"-3\"") != std::string::npos);
}

TEST_CASE("DiffVerifier end to end against a real Ruby interpreter") {
    const auto compiler = detect_compiler();
    const DiffVerifier verifier(compiler.value_or(CompilerInfo{}), fast_options());
    if (!compiler || !verifier.find_reference_runtime(SourceLanguage::Ruby)) {
        std::cout << "  (skipped: needs a C++ compiler and ruby on PATH)\n";
        return;
    }
    const std::string ruby = "puts ARGV.map(&:upcase).join(',')\n";
    const std::string cpp = R"(#include <cctype>
#include <iostream>
#include <string>
int main(int argc, char** argv) {
    std::string out;
    for (int i = 1; i < argc; ++i) {
        std::string word(argv[i]);
        for (char& c : word) c = static_cast<char>(std::toupper(static_cast<unsigned char>(c)));
        if (i > 1) out += ',';
        out += word;
    }
    std::cout << out << '\n';
}
)";
    BehaviorTestCase test;
    test.name = "args";
    test.args = {"ab", "c d"};
    const std::vector<BehaviorTestCase> cases{test, BehaviorTestCase{}};
    const auto report = verifier.verify({SourceLanguage::Ruby, ruby, cpp, cases});
    CHECK(report.status == DiffStatus::Passed);
    CHECK(report.oracle == "ruby");

    const auto broken = verifier.verify({SourceLanguage::Ruby, ruby, "int main() { return 0 }\n", cases});
    CHECK(broken.status == DiffStatus::BuildFailed);
    CHECK(!broken.build_diagnostics.empty());
}
