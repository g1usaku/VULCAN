// Stage 4: CLI parsing and cross-option validation (no files, no network).
#include "test_framework.hpp"
#include "vulcan/cli_options.hpp"

#include <sstream>

using namespace vulcan;

namespace {

std::string parse(std::vector<std::string_view> args, CliOptions& options) {
    return parse_cli_arguments(args, options);
}

}  // namespace

TEST_CASE("CLI parses batch mode options") {
    CliOptions o;
    const std::string error = parse({"--input-dir", "legacy", "--output-dir", "cpp", "--exclude", "build", "-x",
                                     "venv*", "--jobs", "4", "--report", "out/report.md", "--auto-tests"},
                                    o);
    CHECK(error.empty());
    CHECK(o.batch());
    CHECK(o.input_dir == std::filesystem::path("legacy"));
    CHECK(o.output_dir == std::filesystem::path("cpp"));
    CHECK(o.excludes == std::vector<std::string>({"build", "venv*"}));
    CHECK(o.jobs == 4);
    REQUIRE(o.report.has_value());
    CHECK(o.report->filename() == "report.md");
    CHECK(o.auto_tests);
}

TEST_CASE("CLI parses --provider and --timeout") {
    CliOptions o;
    CHECK(parse({"--input", "a.py", "--provider", "ollama", "--timeout", "600"}, o).empty());
    CHECK(o.provider == LlmProvider::Local);
    CHECK(o.timeout_seconds == 600);

    CliOptions bad;
    CHECK(parse({"--input", "a.py", "--provider", "gemini"}, bad).find("unknown provider") != std::string::npos);
    CHECK(parse({"--input", "a.py", "--timeout", "0"}, bad).find("--timeout must be") != std::string::npos);
    CHECK(parse({"--input", "a.py", "--timeout", "abc"}, bad).find("--timeout must be") != std::string::npos);
}

TEST_CASE("CLI rejects inconsistent mode combinations") {
    const auto error_for = [](std::vector<std::string_view> args) {
        CliOptions o;
        return parse_cli_arguments(args, o);
    };
    CHECK(error_for({}).find("--input-dir") != std::string::npos);
    CHECK(error_for({"--input", "a.py", "--input-dir", "d", "--output-dir", "o"}).find("not both") != std::string::npos);
    CHECK(error_for({"--input-dir", "d"}).find("requires --output-dir") != std::string::npos);
    CHECK(error_for({"--input-dir", "d", "--output-dir", "o", "--output", "x.cpp"}).find("--output-dir") !=
          std::string::npos);
    CHECK(error_for({"--input-dir", "d", "--output-dir", "o", "--test-inputs", "t.json"}).find("single") !=
          std::string::npos);
    CHECK(error_for({"--input", "a.py", "--output-dir", "o"}).find("applies to --input-dir") != std::string::npos);
    CHECK(error_for({"--input", "a.py", "--exclude", "build"}).find("--input-dir only") != std::string::npos);
    CHECK(error_for({"--input", "a.py", "--jobs", "2"}).find("--input-dir only") != std::string::npos);
    CHECK(error_for({"--input-dir", "d", "--output-dir", "o", "--jobs", "0"}).find("--jobs must be") !=
          std::string::npos);
    CHECK(error_for({"--input-dir", "d", "--output-dir", "o", "--jobs", "65"}).find("--jobs must be") !=
          std::string::npos);
    CHECK(error_for({"--input", "a.py", "--report", "r.txt"}).find(".json or .md") != std::string::npos);
    CHECK(error_for({"--input", "a.py", "--report", "r.json"}).empty());
}

TEST_CASE("CLI keeps the Stage 1-3 options working") {
    CliOptions o;
    CHECK(parse({"-i", "x.s", "--lang", "arm64", "-r", "5", "--test-inputs", "t.json", "--test-timeout", "3"}, o)
              .empty());
    CHECK(o.language == SourceLanguage::Assembly);
    CHECK(o.arch == AsmArchitecture::AArch64);
    CHECK(o.max_retries == 5);
    CHECK(o.test_timeout_seconds == 3);
    CliOptions conflict;
    CHECK(parse({"-i", "a.py", "--test-inputs", "t", "--auto-tests"}, conflict).find("either") != std::string::npos);
    CliOptions help;
    CHECK(parse({"--help"}, help).empty());
    CHECK(help.show_help);
}

TEST_CASE("--help documents the Stage 4 flags") {
    std::ostringstream out;
    print_cli_help(out, "test");
    const std::string text = out.str();
    for (const char* flag : {"--provider", "--timeout", "--input-dir", "--output-dir", "--exclude", "--jobs",
                             "--report", "--no-default-excludes"}) {
        CHECK(text.find(flag) != std::string::npos);
    }
    CHECK(text.find("http://localhost:11434/v1/chat/completions") != std::string::npos);
}
