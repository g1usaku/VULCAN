#pragma once
// Deep, language-specific translation profiles used by prompt_builder:
// Python -> C++20, Ruby -> C++20 and Assembly (x86-64, AArch64, ARM32) -> C++20.
// Each profile has core guidance, an optional dialect specialisation, a worked
// example (few-shot) and short per-construct reminders that are only sent when
// the pre-scan (source_hints / asm_analyzer) found that construct in the input.

#include "vulcan/types.hpp"

#include <string>
#include <string_view>

namespace vulcan {

/// A small source -> C++20 pair that demonstrates the expected style.
struct WorkedExample {
    std::string_view source;  ///< Snippet in the source language
    std::string_view cpp;     ///< Its idiomatic C++20 translation (compiles standalone)
};

struct LanguageProfile {
    std::string_view title;           ///< e.g. "Python -> C++20 profile"
    std::string_view guidance;        ///< Language-wide translation rules
    std::string_view specialization;  ///< Dialect / architecture rules; may be empty
    WorkedExample example;            ///< May be empty
};

[[nodiscard]] LanguageProfile python_profile() noexcept;
[[nodiscard]] LanguageProfile ruby_profile() noexcept;

/// Lifting profile; `arch` selects the register / ABI / addressing specialisation.
/// Unknown architecture yields the generic lifting rules with x86-64 and ARM notes.
[[nodiscard]] LanguageProfile assembly_profile(AsmArchitecture arch) noexcept;

/// Profile for `language`, specialised by `metadata` (e.g. the detected architecture).
[[nodiscard]] LanguageProfile select_profile(SourceLanguage language, const SourceMetadata& metadata) noexcept;

/// One-line reminder for a detected construct, or empty when the core guidance suffices.
[[nodiscard]] std::string_view python_construct_note(Construct construct) noexcept;
[[nodiscard]] std::string_view ruby_construct_note(Construct construct) noexcept;
[[nodiscard]] std::string_view construct_note(SourceLanguage language, Construct construct) noexcept;

/// Notes on the assembler dialect, OS system interface and calling convention.
[[nodiscard]] std::string_view syntax_note(AsmSyntax syntax) noexcept;
[[nodiscard]] std::string_view os_note(TargetOs os, AsmArchitecture arch) noexcept;
[[nodiscard]] std::string_view calling_convention_note(CallingConvention convention) noexcept;

/// Human-readable source description, e.g. "Python" or "AArch64 (ARM64) Assembly".
[[nodiscard]] std::string describe_source(SourceLanguage language, const SourceMetadata& metadata);

/// Bullet list of input-specific hints for the user prompt (architecture, ABI,
/// functions to recover, construct reminders ...). Empty when there is nothing to add.
[[nodiscard]] std::string render_structural_hints(SourceLanguage language, const SourceMetadata& metadata);

}  // namespace vulcan
