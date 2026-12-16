#include "vulcan/cli_options.hpp"

#include "vulcan/batch_runner.hpp"
#include "vulcan/llm_client.hpp"
#include "vulcan/report_writer.hpp"

#include <charconv>

namespace vulcan {
namespace {

std::optional<int> parse_int(std::string_view text) {
    int value = 0;
    const auto [ptr, ec] = std::from_chars(text.data(), text.data() + text.size(), value);
    if (ec != std::errc{} || ptr != text.data() + text.size()) return std::nullopt;
    return value;
}

std::string range_error(std::string_view flag, int low, long long high) {
    return std::string(flag) + " must be an integer between " + std::to_string(low) + " and " + std::to_string(high);
}

/// Cross-option rules, applied after every flag has been read.
std::string validate(const CliOptions& o) {
    if (o.arch != AsmArchitecture::Unknown && o.language != SourceLanguage::Auto &&
        o.language != SourceLanguage::Assembly) {
        return "--arch only applies to assembly input";
    }
    if (o.test_inputs && o.auto_tests) return "use either --test-inputs or --auto-tests, not both";
    if (o.show_help || o.show_version) return {};

    if (!o.input.empty() && o.batch()) return "use either --input or --input-dir, not both";
    if (o.batch()) {
        if (o.output_dir.empty()) return "--input-dir requires --output-dir";
        if (o.output) return "--output applies to --input; use --output-dir with --input-dir";
        if (o.test_inputs) {
            return "--test-inputs applies to a single --input file; use --auto-tests (or --verify-behavior) with "
                   "--input-dir";
        }
    } else {
        if (o.input.empty()) return "--input (one file) or --input-dir (a directory) is required";
        if (!o.output_dir.empty()) return "--output-dir applies to --input-dir; use --output with --input";
        if (!o.excludes.empty() || !o.default_excludes) return "--exclude applies to --input-dir only";
        if (o.jobs != 1) return "--jobs applies to --input-dir only";
    }
    return {};
}

}  // namespace

std::string parse_cli_arguments(const std::vector<std::string_view>& args, CliOptions& options) {
    for (std::size_t i = 0; i < args.size(); ++i) {
        const std::string_view arg = args[i];
        auto next_value = [&](std::string_view& value) -> bool {
            if (i + 1 >= args.size()) return false;
            value = args[++i];
            return true;
        };

        std::string_view value;
        if (arg == "-h" || arg == "--help") {
            options.show_help = true;
        } else if (arg == "--version") {
            options.show_version = true;
        } else if (arg == "-v" || arg == "--verbose") {
            options.verbose = true;
        } else if (arg == "-i" || arg == "--input") {
            if (!next_value(value)) return "--input requires a path";
            options.input = std::filesystem::path(std::string(value));
        } else if (arg == "-o" || arg == "--output") {
            if (!next_value(value)) return "--output requires a path";
            options.output = std::filesystem::path(std::string(value));
        } else if (arg == "-I" || arg == "--input-dir") {
            if (!next_value(value) || value.empty()) return "--input-dir requires a directory";
            options.input_dir = std::filesystem::path(std::string(value));
        } else if (arg == "-O" || arg == "--output-dir") {
            if (!next_value(value) || value.empty()) return "--output-dir requires a directory";
            options.output_dir = std::filesystem::path(std::string(value));
        } else if (arg == "-x" || arg == "--exclude") {
            if (!next_value(value) || value.empty()) return "--exclude requires a glob or directory name";
            options.excludes.emplace_back(value);
        } else if (arg == "--no-default-excludes") {
            options.default_excludes = false;
        } else if (arg == "-j" || arg == "--jobs") {
            if (!next_value(value)) return "--jobs requires a number";
            const auto n = parse_int(value);
            if (!n || *n < 1 || *n > kMaxJobs) return range_error("--jobs", 1, kMaxJobs);
            options.jobs = *n;
        } else if (arg == "--report") {
            if (!next_value(value) || value.empty()) return "--report requires a .json or .md path";
            std::filesystem::path path{std::string(value)};
            if (!report_format_for(path)) return "--report must end in .json or .md: " + std::string(value);
            options.report = std::move(path);
        } else if (arg == "-p" || arg == "--provider") {
            if (!next_value(value)) return "--provider requires a value";
            const auto provider = parse_llm_provider(value);
            if (!provider) {
                return "unknown provider '" + std::string(value) + "' (use auto, anthropic, openai or local)";
            }
            options.provider = *provider;
        } else if (arg == "--timeout") {
            if (!next_value(value)) return "--timeout requires a number of seconds";
            const auto n = parse_int(value);
            if (!n || *n < 1 || *n > kMaxRequestTimeout.count()) {
                return range_error("--timeout", 1, kMaxRequestTimeout.count());
            }
            options.timeout_seconds = *n;
        } else if (arg == "-l" || arg == "--lang") {
            if (!next_value(value)) return "--lang requires a value";
            const auto language = parse_language(value);
            if (!language) {
                return "unknown language '" + std::string(value) +
                       "' (use auto, python, ruby, asm, x86-64, arm64 or arm32)";
            }
            options.language = *language;
            // `--lang arm64` both selects Assembly and pins the architecture.
            if (const auto arch = parse_asm_architecture(value); arch && *arch != AsmArchitecture::Unknown) {
                options.arch = *arch;
            }
        } else if (arg == "-a" || arg == "--arch") {
            if (!next_value(value)) return "--arch requires a value";
            const auto arch = parse_asm_architecture(value);
            if (!arch) return "unknown architecture '" + std::string(value) + "' (use auto, x86-64, arm64 or arm32)";
            options.arch = *arch;
        } else if (arg == "-r" || arg == "--max-retries") {
            if (!next_value(value)) return "--max-retries requires a number";
            const auto n = parse_int(value);
            if (!n || *n < 0 || *n > kMaxRetriesLimit) return range_error("--max-retries", 0, kMaxRetriesLimit);
            options.max_retries = *n;
        } else if (arg == "--verify-behavior") {
            options.verify_behavior = true;
        } else if (arg == "--no-verify-behavior") {
            options.verify_behavior = false;
        } else if (arg == "-t" || arg == "--test-inputs") {
            if (!next_value(value)) return "--test-inputs requires a JSON file, inline JSON or a directory";
            options.test_inputs = std::string(value);
        } else if (arg == "--auto-tests") {
            options.auto_tests = true;
        } else if (arg == "--behavior-retries") {
            if (!next_value(value)) return "--behavior-retries requires a number";
            const auto n = parse_int(value);
            if (!n || *n < 0 || *n > kMaxRetriesLimit) return range_error("--behavior-retries", 0, kMaxRetriesLimit);
            options.behavior_retries = *n;
        } else if (arg == "--test-timeout") {
            if (!next_value(value)) return "--test-timeout requires a number of seconds";
            const auto n = parse_int(value);
            if (!n || *n < 1 || *n > kMaxTestTimeoutSeconds) {
                return range_error("--test-timeout", 1, kMaxTestTimeoutSeconds);
            }
            options.test_timeout_seconds = *n;
        } else {
            return "unknown argument '" + std::string(arg) + "'";
        }
    }
    return validate(options);
}

void print_cli_help(std::ostream& out, std::string_view version) {
    out << "VULCAN " << version << " - transpile Python, Ruby and x86-64 / ARM Assembly to C++20\n\n"
        << "Usage:\n"
        << "  vulcan --input <path> [--output <path>] [--lang auto|python|ruby|asm] [--arch auto|x86-64|arm64|arm32]\n"
        << "         [--max-retries <n>] [--verify-behavior] [--test-inputs <json_or_dir>] [--auto-tests]\n"
        << "  vulcan --input-dir <dir> --output-dir <dir> [--exclude <glob_or_dir>]... [--jobs <n>]\n"
        << "         [--report <path.json|path.md>] [--auto-tests]\n"
        << "  Both forms accept [--provider auto|anthropic|openai|local] [--timeout <seconds>] [--report <path>].\n\n"
        << "Single file:\n"
        << "  -i, --input <path>       Source file to translate\n"
        << "  -o, --output <path>      Write verified C++20 here (default: stdout)\n\n"
        << "Batch (directory) mode:\n"
        << "  -I, --input-dir <dir>    Translate every .py, .rb, .asm and .s file below <dir> (recursive)\n"
        << "  -O, --output-dir <dir>   Mirror the folder structure here, one .cpp per source (created if missing)\n"
        << "  -x, --exclude <pattern>  Skip a directory/file name or glob (repeatable): build, venv*, *_test.py,\n"
        << "                           vendor/**. Always skipped: .git .hg .svn __pycache__ node_modules .venv venv\n"
        << "                           .tox .mypy_cache .pytest_cache\n"
        << "      --no-default-excludes  Do not skip the directories above\n"
        << "  -j, --jobs <n>           Files translated in parallel, 1-" << kMaxJobs << " (default 1)\n"
        << "      --report <path>      Also write a .json or .md report (works with --input too)\n\n"
        << "LLM backend:\n"
        << "  -p, --provider <name>    auto (default: from VULCAN_API_URL), anthropic, openai, or local\n"
        << "                           (llama.cpp / Ollama / LM Studio; default URL " << kDefaultLocalUrl << ")\n"
        << "      --timeout <s>        Per-request timeout in seconds, 1-" << kMaxRequestTimeout.count()
        << " (default " << kDefaultRequestTimeout.count() << ")\n\n"
        << "Translation:\n"
        << "  -l, --lang <lang>        auto (default), python, ruby, asm, or an architecture name\n"
        << "                           (x86-64, arm64, arm32), which implies asm\n"
        << "  -a, --arch <arch>        Assembly architecture: auto (default, detected), x86-64, arm64, arm32\n"
        << "  -r, --max-retries <n>    Compiler-feedback repair rounds, 0-" << kMaxRetriesLimit << " (default 3)\n"
        << "      --verify-behavior    Differentially test the compiled C++ against the original program\n"
        << "                           (python3/python, ruby); on by default with --test-inputs or --auto-tests\n"
        << "      --no-verify-behavior Turn behavioural verification off\n"
        << "  -t, --test-inputs <json_or_dir>\n"
        << "                           Test cases: a JSON file, inline JSON, or a directory of <name>.in\n"
        << "                           (+ optional .args, .out, .exit) files (single file only)\n"
        << "      --auto-tests         Ask the LLM for 3-5 test cases (default when no --test-inputs)\n"
        << "      --behavior-retries <n>  Behavioural repair rounds, 0-" << kMaxRetriesLimit << " (default 2)\n"
        << "      --test-timeout <s>   Per-run timeout in seconds, 1-" << kMaxTestTimeoutSeconds << " (default 10)\n"
        << "  -v, --verbose            Print progress to stderr\n"
        << "  -h, --help               Show this help\n"
        << "      --version            Show version\n\n"
        << "Environment:\n"
        << "  VULCAN_API_KEY     API key (optional for local servers on localhost / 127.0.0.1)\n"
        << "  VULCAN_API_URL     Anthropic Messages or OpenAI-compatible chat completions URL\n"
        << "                     (default: https://api.anthropic.com/v1/messages, or by --provider)\n"
        << "  VULCAN_MODEL       Model name (required for OpenAI-compatible and local endpoints)\n"
        << "  VULCAN_API_FORMAT  anthropic|openai (optional; inferred from the URL)\n"
        << "  VULCAN_CXX         Compiler to verify with (default: cl/clang++/g++ on PATH)\n"
        << "  VULCAN_PYTHON      Reference Python interpreter (default: python3, then python)\n"
        << "  VULCAN_RUBY        Reference Ruby interpreter (default: ruby)\n\n"
        << "Exit codes: 0 ok, 2 translation failed (any file in batch mode), 3 behaviour differs from the\n"
        << "            original (and nothing else failed), 64 usage, 66 input, 74 I/O, 78 configuration\n";
}

}  // namespace vulcan
