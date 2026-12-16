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

}  // namespace vulcan
