#pragma once
// Language-specific LLM prompts for translation and compiler-feedback repair.

#include "vulcan/types.hpp"

#include <cstddef>
#include <span>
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

/// System prompt: shared C++20 output rules, the deep language profile (see
/// language_profiles.hpp) specialised by `metadata` (e.g. AArch64 vs x86-64)
/// and a worked example. `language` must not be SourceLanguage::Auto.
[[nodiscard]] std::string build_system_prompt(SourceLanguage language, const SourceMetadata& metadata = {});

/// First-pass translation prompt: source -> C++20. Input-specific hints from
/// `metadata` (architecture, ABI, functions, detected constructs) are added as
/// a `<structural_hints>` block before the source.
[[nodiscard]] Prompt build_transpile_prompt(SourceLanguage language, std::string_view source,
                                            const SourceMetadata& metadata = {});

/// Repair prompt: original source (+ the same hints) + failing C++ + compiler diagnostics.
[[nodiscard]] Prompt build_repair_prompt(SourceLanguage language, std::string_view source,
                                         std::string_view failed_cpp, std::string_view compiler_name,
                                         std::string_view diagnostics, const SourceMetadata& metadata = {});

/// Behavioural repair prompts quote at most this many failing test cases.
inline constexpr std::size_t kMaxRepairCases = 3;
/// Each quoted stdin / stdout / stderr is truncated to this many characters.
inline constexpr std::size_t kMaxQuotedOutputChars = 2000;

/// Stage 3 test generation: asks for 3-5 deterministic stdin/args test cases
/// (normal cases plus edge cases: empty input, boundaries, negative numbers)
/// as a ```json block that parse_generated_test_cases() understands.
[[nodiscard]] Prompt build_test_generation_prompt(SourceLanguage language, std::string_view source,
                                                  const SourceMetadata& metadata = {});

/// Stage 3 behavioural repair: the candidate compiled, but its stdout or exit
/// code differs from the reference (`oracle`, e.g. "python3") on `failures`.
/// Quotes up to kMaxRepairCases cases with input, expected and actual output.
[[nodiscard]] Prompt build_behavior_repair_prompt(SourceLanguage language, std::string_view source,
                                                  std::string_view cpp_code,
                                                  std::span<const TestCaseOutcome> failures,
                                                  std::string_view oracle, const SourceMetadata& metadata = {});

/// Keeps the first and last parts of overly long diagnostics.
[[nodiscard]] std::string truncate_diagnostics(std::string_view diagnostics,
                                               std::size_t max_chars = kMaxDiagnosticsChars);

/// Pulls the C++ code out of an LLM reply. Prefers a ```cpp / ```c++ fenced
/// block, then any fenced block, then the whole (trimmed) reply.
[[nodiscard]] std::string extract_cpp_code(std::string_view reply);

/// Pulls a JSON document out of an LLM reply: a ```json block, then any fenced
/// block, then the span from the first '[' / '{' to the last ']' / '}'.
[[nodiscard]] std::string extract_json_block(std::string_view reply);

}  // namespace vulcan
