#pragma once
// Language-specific LLM prompts for translation and compiler-feedback repair.

#include "vulcan/types.hpp"

#include <cstddef>
#include <string>
#include <string_view>

namespace vulcan {

/// A system + user prompt pair, provider-agnostic.
struct Prompt {
    std::string system;
    std::string user;
};

/// Compiler diagnostics longer than this are truncated before being sent back.
inline constexpr std::size_t kMaxDiagnosticsChars = 12000;

/// System prompt with shared C++20 output rules plus language-specific guidance.
/// `language` must not be SourceLanguage::Auto.
[[nodiscard]] std::string build_system_prompt(SourceLanguage language);

/// First-pass translation prompt: source -> C++20.
[[nodiscard]] Prompt build_transpile_prompt(SourceLanguage language, std::string_view source);

/// Repair prompt: original source + failing C++ + compiler diagnostics.
[[nodiscard]] Prompt build_repair_prompt(SourceLanguage language, std::string_view source,
                                         std::string_view failed_cpp, std::string_view compiler_name,
                                         std::string_view diagnostics);

/// Keeps the first and last parts of overly long diagnostics.
[[nodiscard]] std::string truncate_diagnostics(std::string_view diagnostics,
                                               std::size_t max_chars = kMaxDiagnosticsChars);

/// Pulls the C++ code out of an LLM reply. Prefers a ```cpp / ```c++ fenced
/// block, then any fenced block, then the whole (trimmed) reply.
[[nodiscard]] std::string extract_cpp_code(std::string_view reply);

}  // namespace vulcan
