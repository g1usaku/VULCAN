#include "vulcan/types.hpp"

#include <algorithm>
#include <cctype>

namespace vulcan {

std::string_view to_display_name(SourceLanguage language) noexcept {
    switch (language) {
        case SourceLanguage::Python: return "Python";
        case SourceLanguage::Ruby: return "Ruby";
        case SourceLanguage::Assembly: return "x86-64 Assembly";
        case SourceLanguage::Auto: return "Auto";
    }
    return "Unknown";
}

std::string_view to_cli_name(SourceLanguage language) noexcept {
    switch (language) {
        case SourceLanguage::Python: return "python";
        case SourceLanguage::Ruby: return "ruby";
        case SourceLanguage::Assembly: return "asm";
        case SourceLanguage::Auto: return "auto";
    }
    return "unknown";
}

std::optional<SourceLanguage> parse_language(std::string_view text) {
    std::string lowered(text);
    std::transform(lowered.begin(), lowered.end(), lowered.begin(),
                   [](unsigned char c) { return static_cast<char>(std::tolower(c)); });

    if (lowered == "auto") return SourceLanguage::Auto;
    if (lowered == "python" || lowered == "py") return SourceLanguage::Python;
    if (lowered == "ruby" || lowered == "rb") return SourceLanguage::Ruby;
    if (lowered == "asm" || lowered == "assembly" || lowered == "x86-64" || lowered == "x86_64") {
        return SourceLanguage::Assembly;
    }
    return std::nullopt;
}

}  // namespace vulcan
