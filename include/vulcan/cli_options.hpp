#pragma once
// Command-line options of the `vulcan` executable: parsing, validation and --help.

#include "vulcan/types.hpp"

#include <filesystem>
#include <optional>
#include <ostream>
#include <string>
#include <string_view>
#include <vector>

namespace vulcan {

inline constexpr int kMaxRetriesLimit = 10;
inline constexpr int kMaxTestTimeoutSeconds = 300;

struct CliOptions {
    // Single-file mode.
    std::filesystem::path input;
    std::optional<std::filesystem::path> output;
    // Stage 4: batch (directory) mode.
    std::filesystem::path input_dir;
    std::filesystem::path output_dir;
    std::vector<std::string> excludes;
    bool default_excludes = true;
    int jobs = 1;
    std::optional<std::filesystem::path> report;  ///< .json or .md; both modes
    // Stage 4: LLM backend.
    LlmProvider provider = LlmProvider::Auto;
    std::optional<int> timeout_seconds;           ///< unset = kDefaultRequestTimeout

    SourceLanguage language = SourceLanguage::Auto;
    AsmArchitecture arch = AsmArchitecture::Unknown;  ///< Unknown = auto-detect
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

    [[nodiscard]] bool batch() const noexcept { return !input_dir.empty(); }
};

/// Parses and cross-validates the arguments (without argv[0]). Returns an
/// error message, or empty on success. Touches no files and no network.
[[nodiscard]] std::string parse_cli_arguments(const std::vector<std::string_view>& args, CliOptions& options);

void print_cli_help(std::ostream& out, std::string_view version);

}  // namespace vulcan
