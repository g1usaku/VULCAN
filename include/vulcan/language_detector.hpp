#pragma once
// Source-language auto-detection by file extension and syntax heuristics.

#include "vulcan/types.hpp"

#include <filesystem>
#include <string_view>

namespace vulcan {

/// Per-language heuristic scores; useful for diagnostics and tests.
struct LanguageScores {
    int python = 0;
    int ruby = 0;
    int assembly = 0;
};

/// Maps .py/.pyw -> Python, .rb -> Ruby, .asm/.s/.S/.nasm -> Assembly.
/// Returns SourceLanguage::Auto when the extension is unknown.
[[nodiscard]] SourceLanguage detect_by_extension(const std::filesystem::path& path);

/// Scores the source text against simple syntax signatures of each language.
[[nodiscard]] LanguageScores score_content(std::string_view source);

/// Picks the best-scoring language, or Auto when the evidence is too weak or tied.
[[nodiscard]] SourceLanguage detect_by_content(std::string_view source);

/// Extension first (it is the strongest signal), then content heuristics.
/// Returns Auto only if neither signal is conclusive.
[[nodiscard]] SourceLanguage detect_language(const std::filesystem::path& path, std::string_view source);

/// Structural pre-processing for a known language: assembly architecture /
/// syntax / OS / calling convention (see asm_analyzer.hpp) and Python / Ruby
/// construct hints (see source_hints.hpp). Fields set in `overrides` (for
/// example a `--arch arm64` choice) win over detection, and dependent fields
/// such as the calling convention are re-derived to stay consistent.
[[nodiscard]] SourceMetadata analyze_source(SourceLanguage language, std::string_view source,
                                            const SourceMetadata& overrides = {});

}  // namespace vulcan
