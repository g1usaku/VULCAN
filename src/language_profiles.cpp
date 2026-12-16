// Profile selection and input-specific hint rendering.
#include "vulcan/language_profiles.hpp"

#include <vector>

namespace vulcan {
namespace {

void append_list(std::string& out, std::string_view label, const std::vector<std::string>& items) {
    if (items.empty()) return;
    out += "- ";
    out += label;
    out += ": ";
    for (std::size_t i = 0; i < items.size(); ++i) {
        if (i != 0) out += ", ";
        out += items[i];
    }
    out += '\n';
}

void append_line(std::string& out, std::string_view text) {
    if (text.empty()) return;
    out += "- ";
    out += text;
    out += '\n';
}

std::string render_assembly_hints(const AsmMetadata& m) {
    std::string out;
    if (m.architecture != AsmArchitecture::Unknown) {
        out += "- Architecture: ";
        out += to_display_name(m.architecture);
        out += '\n';
    } else {
        append_line(out, "Architecture: not detected; infer it from the register names and mnemonics.");
    }
    if (m.syntax != AsmSyntax::Unknown) {
        out += "- Syntax: ";
        out += to_display_name(m.syntax);
        out += ". ";
        out += syntax_note(m.syntax);
        out += '\n';
    }
    if (m.os != TargetOs::Unknown) {
        out += "- Target OS: ";
        out += to_display_name(m.os);
        out += ". ";
        out += os_note(m.os, m.architecture);
        out += '\n';
    }
    append_line(out, calling_convention_note(m.calling_convention));
    append_list(out, "Exported symbols", m.entry_points);
    append_list(out, "Functions to recover (one C++ function each)", m.functions);
    append_list(out, "External calls (map to the C++ standard library)", m.external_calls);
    if (m.uses_syscalls) append_line(out, "Uses system calls: replace them with iostreams and main()'s return value.");
    if (m.uses_simd) append_line(out, "Uses SIMD/floating-point registers: lift to scalar loops over float/double lanes.");
    if (m.uses_bitwise) {
        append_line(out, "Uses bitwise logic (masks, shifts, rotates, bit counts): keep it on unsigned types with <bit> helpers.");
    }
    if (m.uses_indexed_memory) {
        append_line(out, "Uses indexed addressing: recover arrays (index * element size) and struct fields (constant offsets).");
    }
    if (m.uses_stack_frame) append_line(out, "Sets up stack frames: frame slots become local variables.");
    return out;
}

}  // namespace

LanguageProfile select_profile(SourceLanguage language, const SourceMetadata& metadata) noexcept {
    switch (language) {
        case SourceLanguage::Python: return python_profile();
        case SourceLanguage::Ruby: return ruby_profile();
        case SourceLanguage::Assembly: return assembly_profile(metadata.assembly.architecture);
        case SourceLanguage::Auto: break;
    }
    return {};
}

std::string_view construct_note(SourceLanguage language, Construct construct) noexcept {
    switch (language) {
        case SourceLanguage::Python: return python_construct_note(construct);
        case SourceLanguage::Ruby: return ruby_construct_note(construct);
        case SourceLanguage::Assembly:
        case SourceLanguage::Auto: break;
    }
    return {};
}

std::string describe_source(SourceLanguage language, const SourceMetadata& metadata) {
    if (language == SourceLanguage::Assembly && metadata.assembly.architecture != AsmArchitecture::Unknown) {
        return std::string(to_display_name(metadata.assembly.architecture)) + " Assembly";
    }
    return std::string(to_display_name(language));
}

std::string render_structural_hints(SourceLanguage language, const SourceMetadata& metadata) {
    if (language == SourceLanguage::Assembly) return render_assembly_hints(metadata.assembly);
    std::string out;
    for (const Construct c : metadata.constructs) {
        const std::string_view note = construct_note(language, c);
        if (note.empty()) continue;
        out += "- [";
        out += to_id(c);
        out += "] ";
        out += note;
        out += '\n';
    }
    return out;
}

}  // namespace vulcan
