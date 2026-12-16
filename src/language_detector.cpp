#include "vulcan/language_detector.hpp"

#include "vulcan/asm_analyzer.hpp"
#include "vulcan/source_hints.hpp"

#include <algorithm>
#include <iterator>
#include <cctype>
#include <string>

namespace vulcan {
namespace {

std::string to_lower(std::string_view text) {
    std::string out(text);
    std::transform(out.begin(), out.end(), out.begin(),
                   [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
    return out;
}

std::string_view trim(std::string_view line) {
    const auto first = line.find_first_not_of(" \t\r");
    if (first == std::string_view::npos) return {};
    const auto last = line.find_last_not_of(" \t\r");
    return line.substr(first, last - first + 1);
}

bool starts_with_any(std::string_view line, std::initializer_list<std::string_view> prefixes) {
    return std::any_of(prefixes.begin(), prefixes.end(),
                       [line](std::string_view p) { return line.starts_with(p); });
}

bool ends_with(std::string_view line, std::string_view suffix) { return line.ends_with(suffix); }

// Common x86-64 and ARM (AArch64 / ARM32) mnemonics, matched as the first token
// of an (optionally labelled) line.
constexpr std::string_view kMnemonics[] = {
    // x86-64
    "mov", "movq", "movl", "lea", "leaq", "push", "pushq", "pop", "popq", "add", "addq", "sub", "subq", "imul",
    "idiv", "xor", "and", "or", "cmp", "cmpq", "test", "jmp", "je", "jne", "jg", "jl", "jz", "jnz", "call", "ret",
    "syscall", "inc", "dec", "shl", "shr",
    // AArch64 / ARM32
    "ldr", "str", "ldrb", "strb", "ldp", "stp", "adr", "adrp", "bl", "blr", "bx", "cbz", "cbnz", "svc", "movz",
    "movk", "orr", "eor", "lsl", "lsr", "asr", "subs", "adds", "csel", "madd", "beq", "bne", "b.eq", "b.ne"};

bool is_asm_instruction(std::string_view line) {
    // Assignments and comparisons are high-level code, never instructions ("b = 1", "test == x").
    if (line.find(" = ") != std::string_view::npos || line.find("==") != std::string_view::npos) return false;
    // Strip a leading label ("loop: mov ...").
    if (const auto colon = line.find(':'); colon != std::string_view::npos) {
        const auto label = line.substr(0, colon);
        if (!label.empty() && label.find(' ') == std::string_view::npos) line = trim(line.substr(colon + 1));
    }
    const auto end = line.find_first_of(" \t");
    const std::string token = to_lower(line.substr(0, end));
    if (token.starts_with("b.") && token.size() <= 4) return true;  // AArch64 b.lt, b.hi, ...
    return std::find(std::begin(kMnemonics), std::end(kMnemonics), token) != std::end(kMnemonics);
}

}  // namespace

SourceLanguage detect_by_extension(const std::filesystem::path& path) {
    const std::string raw_ext = path.extension().string();
    if (raw_ext == ".S") return SourceLanguage::Assembly;  // preprocessed GAS
    const std::string ext = to_lower(raw_ext);
    if (ext == ".py" || ext == ".pyw") return SourceLanguage::Python;
    if (ext == ".rb") return SourceLanguage::Ruby;
    if (ext == ".asm" || ext == ".s" || ext == ".nasm") return SourceLanguage::Assembly;
    return SourceLanguage::Auto;
}

LanguageScores score_content(std::string_view source) {
    LanguageScores s;
    std::size_t pos = 0;
    while (pos <= source.size()) {
        const auto nl = source.find('\n', pos);
        const auto raw = source.substr(pos, nl == std::string_view::npos ? std::string_view::npos : nl - pos);
        pos = (nl == std::string_view::npos) ? source.size() + 1 : nl + 1;

        const std::string_view line = trim(raw);
        if (line.empty()) continue;

        if (line.starts_with("#!")) {
            if (line.find("python") != std::string_view::npos) s.python += 10;
            if (line.find("ruby") != std::string_view::npos) s.ruby += 10;
            continue;
        }

        // Python signatures.
        if (starts_with_any(line, {"def ", "class ", "elif ", "for ", "while ", "if ", "with ", "try"}) &&
            ends_with(line, ":")) {
            s.python += 2;
        }
        if (starts_with_any(line, {"import ", "from "}) && line.find(" import ") != std::string_view::npos) s.python += 3;
        if (line.starts_with("import ") && line.find('"') == std::string_view::npos) s.python += 1;
        if (line.find("print(") != std::string_view::npos) s.python += 1;
        if (line.find("self.") != std::string_view::npos || line.find("__init__") != std::string_view::npos ||
            line.find("__name__") != std::string_view::npos) {
            s.python += 2;
        }
        if (line.starts_with("f\"") || line.find(" f\"") != std::string_view::npos ||
            line.find("(f\"") != std::string_view::npos) {
            s.python += 1;
        }

        // Ruby signatures.
        if (line == "end") s.ruby += 2;
        if (line.starts_with("def ") && !ends_with(line, ":")) s.ruby += 2;
        if (starts_with_any(line, {"puts ", "require ", "require_relative ", "module ", "attr_accessor",
                                   "attr_reader", "elsif "})) {
            s.ruby += 3;
        }
        if (line.find(" do |") != std::string_view::npos || line.find("{ |") != std::string_view::npos ||
            line.find(".each") != std::string_view::npos) {
            s.ruby += 2;
        }
        if (line.find("#{") != std::string_view::npos) s.ruby += 1;
        if (line.starts_with("@") && line.find('=') != std::string_view::npos) s.ruby += 1;

        // Assembly signatures.
        if (starts_with_any(line, {"section ", "segment ", "global ", "extern ", ".section", ".text", ".data",
                                   ".bss", ".globl", ".global", ".intel_syntax", "bits ", ".arch ", ".syntax ",
                                   ".arm", ".thumb", ".align ", ".p2align ", ".type ", ".asciz ", ".ascii "})) {
            s.assembly += 4;
        }
        if (is_asm_instruction(line)) s.assembly += 2;
        if (line.find("%rax") != std::string_view::npos || line.find("%rsp") != std::string_view::npos ||
            line.find("rax,") != std::string_view::npos || line.find("rdi,") != std::string_view::npos) {
            s.assembly += 1;
        }
        if (line.find("[sp") != std::string_view::npos || line.find(", #") != std::string_view::npos ||
            line.find("x29") != std::string_view::npos) {
            s.assembly += 1;  // ARM operands: stack slots, immediates, frame pointer, register lists
        }
        if (line.starts_with(";") || line.starts_with("//") || line.starts_with("@ ")) s.assembly += 1;
    }
    return s;
}

SourceLanguage detect_by_content(std::string_view source) {
    const LanguageScores s = score_content(source);
    constexpr int kMinimumEvidence = 3;

    const int best = std::max({s.python, s.ruby, s.assembly});
    if (best < kMinimumEvidence) return SourceLanguage::Auto;

    const int winners = (s.python == best) + (s.ruby == best) + (s.assembly == best);
    if (winners != 1) return SourceLanguage::Auto;

    if (s.python == best) return SourceLanguage::Python;
    if (s.ruby == best) return SourceLanguage::Ruby;
    return SourceLanguage::Assembly;
}

SourceLanguage detect_language(const std::filesystem::path& path, std::string_view source) {
    if (const SourceLanguage by_ext = detect_by_extension(path); by_ext != SourceLanguage::Auto) return by_ext;
    return detect_by_content(source);
}

SourceMetadata analyze_source(SourceLanguage language, std::string_view source, const SourceMetadata& overrides) {
    SourceMetadata meta;
    meta.constructs = scan_constructs(language, source);
    if (language == SourceLanguage::Assembly) {
        meta.assembly = analyze_assembly(source);
        const AsmMetadata& given = overrides.assembly;
        AsmMetadata& out = meta.assembly;
        if (given.architecture != AsmArchitecture::Unknown && given.architecture != out.architecture) {
            out.architecture = given.architecture;
            // Re-derive dependent fields so they stay consistent with the forced architecture.
            out.syntax = given.architecture == AsmArchitecture::X86_64
                             ? (out.syntax == AsmSyntax::Att ? AsmSyntax::Att : AsmSyntax::Intel)
                             : AsmSyntax::ArmGnu;
            out.calling_convention = default_calling_convention(out.architecture, out.os);
        }
        if (given.syntax != AsmSyntax::Unknown) out.syntax = given.syntax;
        if (given.os != TargetOs::Unknown) {
            out.os = given.os;
            out.calling_convention = default_calling_convention(out.architecture, out.os);
        }
        if (given.calling_convention != CallingConvention::Unknown) out.calling_convention = given.calling_convention;
    }
    for (const Construct c : overrides.constructs) {
        if (std::find(meta.constructs.begin(), meta.constructs.end(), c) == meta.constructs.end()) {
            meta.constructs.push_back(c);
        }
    }
    std::sort(meta.constructs.begin(), meta.constructs.end());
    return meta;
}

}  // namespace vulcan
