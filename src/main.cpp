// VULCAN CLI entry point: argument parsing, file I/O and exit codes only.
#include "vulcan/compiler_verifier.hpp"
#include "vulcan/diff_verifier.hpp"
#include "vulcan/http_transport.hpp"
#include "vulcan/llm_client.hpp"
#include "vulcan/pipeline.hpp"
#include "vulcan/summary.hpp"
#include "vulcan/test_cases.hpp"
#include "vulcan/types.hpp"

#include <charconv>
#include <chrono>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <optional>
#include <sstream>
#include <string>
#include <string_view>
#include <vector>

namespace {

constexpr std::string_view kVersion = "0.1.0";
constexpr std::uintmax_t kMaxInputBytes = 1024 * 1024;  // 1 MiB
constexpr int kMaxRetriesLimit = 10;
constexpr int kMaxTestTimeoutSeconds = 300;

enum ExitCode : int {
    kExitOk = 0,
    kExitUsage = 64,
    kExitInput = 66,
    kExitConfig = 78,
    kExitTranspileFailed = 2,
    kExitBehaviorMismatch = 3,
    kExitIo = 74,
};

struct CliOptions {
    std::filesystem::path input;
    std::optional<std::filesystem::path> output;
    vulcan::SourceLanguage language = vulcan::SourceLanguage::Auto;
    vulcan::AsmArchitecture arch = vulcan::AsmArchitecture::Unknown;  ///< Unknown = auto-detect
    int max_retries = 3;
    // Stage 3: behavioural verification.
    std::optional<bool> verify_behavior;  ///< --verify-behavior / --no-verify-behavior; unset = implied
    std::optional<std::string> test_inputs;
    bool auto_tests = false;
    int behavior_retries = 2;
    int test_timeout_seconds = 10;
    bool verbose = false;
    bool show_help = false;
    bool show_version = false;
};

void print_help(std::ostream& out) {
    out << "VULCAN " << kVersion << " - transpile Python, Ruby and x86-64 / ARM Assembly to C++20\n\n"
        << "Usage:\n"
        << "  vulcan --input <path> [--output <path>] [--lang auto|python|ruby|asm] [--arch auto|x86-64|arm64|arm32]\n"
        << "         [--max-retries <n>] [--verify-behavior] [--test-inputs <json_or_dir>] [--auto-tests]\n\n"
        << "Options:\n"
        << "  -i, --input <path>       Source file to translate (required)\n"
        << "  -o, --output <path>      Write verified C++20 here (default: stdout)\n"
        << "  -l, --lang <lang>        auto (default), python, ruby, asm, or an architecture name\n"
        << "                           (x86-64, arm64, arm32), which implies asm\n"
        << "  -a, --arch <arch>        Assembly architecture: auto (default, detected), x86-64, arm64, arm32\n"
        << "  -r, --max-retries <n>    Compiler-feedback repair rounds, 0-" << kMaxRetriesLimit << " (default 3)\n"
        << "      --verify-behavior    Differentially test the compiled C++ against the original program\n"
        << "                           (python3/python, ruby); on by default with --test-inputs or --auto-tests\n"
        << "      --no-verify-behavior Turn behavioural verification off\n"
        << "  -t, --test-inputs <json_or_dir>\n"
        << "                           Test cases: a JSON file, inline JSON, or a directory of <name>.in\n"
        << "                           (+ optional .args, .out, .exit) files\n"
        << "      --auto-tests         Ask the LLM for 3-5 test cases (default when no --test-inputs)\n"
        << "      --behavior-retries <n>  Behavioural repair rounds, 0-" << kMaxRetriesLimit << " (default 2)\n"
        << "      --test-timeout <s>   Per-run timeout in seconds, 1-" << kMaxTestTimeoutSeconds << " (default 10)\n"
        << "  -v, --verbose            Print progress to stderr\n"
        << "  -h, --help               Show this help\n"
        << "      --version            Show version\n\n"
        << "Environment:\n"
        << "  VULCAN_API_KEY     API key (required)\n"
        << "  VULCAN_API_URL     Anthropic Messages or OpenAI-compatible chat completions URL\n"
        << "                     (default: https://api.anthropic.com/v1/messages)\n"
        << "  VULCAN_MODEL       Model name (required for OpenAI-compatible endpoints)\n"
        << "  VULCAN_API_FORMAT  anthropic|openai (optional; inferred from the URL)\n"
        << "  VULCAN_CXX         Compiler to verify with (default: cl/clang++/g++ on PATH)\n"
        << "  VULCAN_PYTHON      Reference Python interpreter (default: python3, then python)\n"
        << "  VULCAN_RUBY        Reference Ruby interpreter (default: ruby)\n\n"
        << "Exit codes: 0 ok, 2 translation failed, 3 behaviour differs from the original,\n"
        << "            64 usage, 66 input, 74 I/O, 78 configuration\n";
}

std::optional<int> parse_int(std::string_view text) {
    int value = 0;
    const auto [ptr, ec] = std::from_chars(text.data(), text.data() + text.size(), value);
    if (ec != std::errc{} || ptr != text.data() + text.size()) return std::nullopt;
    return value;
}

/// Returns an error message, or empty on success.
std::string parse_arguments(const std::vector<std::string_view>& args, CliOptions& options) {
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
        } else if (arg == "-l" || arg == "--lang") {
            if (!next_value(value)) return "--lang requires a value";
            const auto language = vulcan::parse_language(value);
            if (!language) {
                return "unknown language '" + std::string(value) + "' (use auto, python, ruby, asm, x86-64, arm64 or arm32)";
            }
            options.language = *language;
            // `--lang arm64` both selects Assembly and pins the architecture.
            if (const auto arch = vulcan::parse_asm_architecture(value); arch && *arch != vulcan::AsmArchitecture::Unknown) {
                options.arch = *arch;
            }
        } else if (arg == "-a" || arg == "--arch") {
            if (!next_value(value)) return "--arch requires a value";
            const auto arch = vulcan::parse_asm_architecture(value);
            if (!arch) return "unknown architecture '" + std::string(value) + "' (use auto, x86-64, arm64 or arm32)";
            options.arch = *arch;
        } else if (arg == "-r" || arg == "--max-retries") {
            if (!next_value(value)) return "--max-retries requires a number";
            const auto n = parse_int(value);
            if (!n || *n < 0 || *n > kMaxRetriesLimit) {
                return "--max-retries must be an integer between 0 and " + std::to_string(kMaxRetriesLimit);
            }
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
            if (!n || *n < 0 || *n > kMaxRetriesLimit) {
                return "--behavior-retries must be an integer between 0 and " + std::to_string(kMaxRetriesLimit);
            }
            options.behavior_retries = *n;
        } else if (arg == "--test-timeout") {
            if (!next_value(value)) return "--test-timeout requires a number of seconds";
            const auto n = parse_int(value);
            if (!n || *n < 1 || *n > kMaxTestTimeoutSeconds) {
                return "--test-timeout must be an integer between 1 and " + std::to_string(kMaxTestTimeoutSeconds);
            }
            options.test_timeout_seconds = *n;
        } else {
            return "unknown argument '" + std::string(arg) + "'";
        }
    }
    if (options.arch != vulcan::AsmArchitecture::Unknown && options.language != vulcan::SourceLanguage::Auto &&
        options.language != vulcan::SourceLanguage::Assembly) {
        return "--arch only applies to assembly input";
    }
    if (options.test_inputs && options.auto_tests) return "use either --test-inputs or --auto-tests, not both";
    if (!options.show_help && !options.show_version && options.input.empty()) return "--input is required";
    return {};
}

/// Validates and reads the input file. Returns an error message, or empty on success.
std::string read_input(const std::filesystem::path& path, std::string& content) {
    std::error_code ec;
    const auto status = std::filesystem::status(path, ec);
    if (ec || !std::filesystem::exists(status)) return "input file does not exist: " + path.string();
    if (!std::filesystem::is_regular_file(status)) return "input is not a regular file: " + path.string();
    const auto size = std::filesystem::file_size(path, ec);
    if (ec) return "cannot determine input size: " + path.string();
    if (size > kMaxInputBytes) return "input file exceeds the 1 MiB limit: " + path.string();

    std::ifstream in(path, std::ios::binary);
    if (!in) return "cannot open input file: " + path.string();
    std::ostringstream buffer;
    buffer << in.rdbuf();
    content = buffer.str();
    return {};
}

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

std::string write_output(const std::filesystem::path& output, std::string_view content) {
    std::ofstream out(output, std::ios::binary | std::ios::trunc);
    if (!out) return "cannot open output file: " + output.string();
    out.write(content.data(), static_cast<std::streamsize>(content.size()));
    if (!out) return "failed to write output file: " + output.string();
    return {};
}

}  // namespace

int main(int argc, char** argv) {
    std::vector<std::string_view> args(argv + 1, argv + argc);
    CliOptions options;
    if (const std::string error = parse_arguments(args, options); !error.empty()) {
        std::cerr << "vulcan: " << error << "\nTry 'vulcan --help'.\n";
        return kExitUsage;
    }
    if (options.show_help) {
        print_help(std::cout);
        return kExitOk;
    }
    if (options.show_version) {
        std::cout << "vulcan " << kVersion << '\n';
        return kExitOk;
    }

    vulcan::TranspileRequest request;
    request.input_path = options.input;
    request.language = options.language;
    request.max_retries = options.max_retries;
    request.metadata.assembly.architecture = options.arch;
    // --verify-behavior is implied by --test-inputs / --auto-tests; without either it auto-generates tests.
    request.verify_behavior = options.verify_behavior.value_or(options.test_inputs.has_value() || options.auto_tests);
    request.max_behavior_retries = options.behavior_retries;
    if (request.verify_behavior) {
        if (options.test_inputs) {
            vulcan::TestCaseLoadResult loaded = vulcan::load_test_cases(*options.test_inputs);
            if (!loaded.ok()) {
                std::cerr << "vulcan: --test-inputs: " << loaded.error << '\n';
                return kExitInput;
            }
            request.test_cases = std::move(loaded.cases);
        } else {
            request.auto_generate_tests = true;
        }
    }
    if (const std::string error = read_input(options.input, request.source); !error.empty()) {
        std::cerr << "vulcan: " << error << '\n';
        return kExitInput;
    }
    if (options.output) {
        if (const std::string error = validate_output(*options.output, options.input); !error.empty()) {
            std::cerr << "vulcan: " << error << '\n';
            return kExitIo;
        }
    }

    const vulcan::LlmConfigResult config = vulcan::load_llm_config_from_environment();
    if (!config.config) {
        std::cerr << "vulcan: " << config.error << '\n';
        return kExitConfig;
    }
    const auto compiler = vulcan::detect_compiler();
    if (!compiler) {
        std::cerr << "vulcan: no supported C++ compiler found (install g++/clang++ or run from a VS Developer "
                     "PowerShell for cl; or set VULCAN_CXX)\n";
        return kExitConfig;
    }

    const bool verbose = options.verbose;
    vulcan::LogFn log = [verbose](std::string_view message) {
        if (verbose) std::cerr << "[vulcan] " << message << '\n';
    };
    log("model: " + config.config->model + ", compiler: " + compiler->executable.string());

    vulcan::HttpLlmClient llm(*config.config, vulcan::make_default_transport());
    const vulcan::CompilerVerifier verifier(*compiler);
    vulcan::DiffOptions diff_options;
    diff_options.run_timeout = std::chrono::seconds{options.test_timeout_seconds};
    const vulcan::DiffVerifier diff_verifier(*compiler, diff_options);
    const vulcan::Pipeline pipeline(llm, verifier, diff_verifier, log);

    const vulcan::TranspileResult result = pipeline.run(request);
    const bool show_summary = request.verify_behavior || options.verbose;
    if (!result.success) {
        std::cerr << "vulcan: " << result.error << '\n';
        const bool behaviour_failed = result.behavior.status == vulcan::DiffStatus::Mismatch;
        if (!behaviour_failed && !result.history.empty() && !result.history.back().success) {
            std::cerr << "--- last compiler diagnostics ---\n" << result.history.back().diagnostics << '\n';
        }
        if (show_summary) std::cerr << '\n' << vulcan::render_summary(result);
        return behaviour_failed ? kExitBehaviorMismatch : kExitTranspileFailed;
    }
    if (show_summary) std::cerr << vulcan::render_summary(result) << '\n';

    if (options.output) {
        if (const std::string error = write_output(*options.output, result.cpp_code); !error.empty()) {
            std::cerr << "vulcan: " << error << '\n';
            return kExitIo;
        }
        std::string source_kind(to_display_name(result.language));
        if (result.language == vulcan::SourceLanguage::Assembly &&
            result.metadata.assembly.architecture != vulcan::AsmArchitecture::Unknown) {
            source_kind = std::string(to_display_name(result.metadata.assembly.architecture)) + " " + source_kind;
        }
        std::cerr << "vulcan: wrote " << options.output->string() << " (" << source_kind
                  << ", verified in " << result.attempts << " attempt(s))\n";
    } else {
        std::cout << result.cpp_code;
    }
    return kExitOk;
}
