#pragma once
// Core value types shared by every VULCAN module.

#include <filesystem>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace vulcan {

/// Source languages VULCAN can translate into C++20.
enum class SourceLanguage {
    Python,
    Ruby,
    Assembly,  ///< x86-64 assembly (NASM/Intel or GAS/AT&T syntax)
    Auto,      ///< Detect from file extension and content heuristics
};

/// Human-readable name, e.g. "Python", "x86-64 Assembly".
[[nodiscard]] std::string_view to_display_name(SourceLanguage language) noexcept;

/// Short identifier as used on the CLI, e.g. "python", "ruby", "asm", "auto".
[[nodiscard]] std::string_view to_cli_name(SourceLanguage language) noexcept;

/// Parses a CLI language name (case-insensitive). Accepts
/// auto | python | py | ruby | rb | asm | assembly | x86-64.
[[nodiscard]] std::optional<SourceLanguage> parse_language(std::string_view text);

/// Everything the pipeline needs to translate one input file.
struct TranspileRequest {
    std::filesystem::path input_path;  ///< Used for extension-based detection; may be empty.
    std::string source;                ///< Full source text of the input program.
    SourceLanguage language = SourceLanguage::Auto;
    int max_retries = 3;               ///< Number of compiler-feedback repair rounds.
};

/// Outcome of compiling one candidate translation unit.
struct CompilerResult {
    bool success = false;
    int exit_code = -1;
    bool timed_out = false;
    std::string compiler;     ///< Compiler executable that was used.
    std::string diagnostics;  ///< Captured compiler stdout+stderr.
};

/// Final outcome of a full transpilation run.
struct TranspileResult {
    bool success = false;
    SourceLanguage language = SourceLanguage::Auto;  ///< Language actually used.
    std::string cpp_code;                            ///< Last candidate (verified when success).
    int attempts = 0;                                ///< Number of compile verifications run.
    std::vector<CompilerResult> history;             ///< One entry per verification.
    std::string error;                               ///< Set when success == false.
};

}  // namespace vulcan
