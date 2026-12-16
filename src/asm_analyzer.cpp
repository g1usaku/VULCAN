#include "vulcan/asm_analyzer.hpp"

#include <algorithm>
#include <array>
#include <cctype>
#include <optional>
#include <string>
#include <unordered_set>
#include <vector>

namespace vulcan {
namespace {

constexpr std::size_t kMaxListedSymbols = 32;  // keep prompts bounded for huge listings

std::string to_lower(std::string_view text) {
    std::string out(text);
    std::transform(out.begin(), out.end(), out.begin(),
                   [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
    return out;
}

std::string_view trim(std::string_view text) {
    const auto first = text.find_first_not_of(" \t\r");
    if (first == std::string_view::npos) return {};
    const auto last = text.find_last_not_of(" \t\r");
    return text.substr(first, last - first + 1);
}

bool is_token_char(char c) {
    const auto u = static_cast<unsigned char>(c);
    return std::isalnum(u) != 0 || c == '_' || c == '.' || c == '$' || c == '%';
}

bool is_blank(char c) { return c == ' ' || c == '\t'; }

template <std::size_t N>
bool in(std::string_view word, const std::array<std::string_view, N>& set) {
    return std::find(set.begin(), set.end(), word) != set.end();
}

bool all_digits(std::string_view text) {
    return !text.empty() && std::all_of(text.begin(), text.end(),
                                        [](unsigned char c) { return std::isdigit(c) != 0; });
}

/// Register number for names such as "x12" with the given prefix, or -1.
int register_index(std::string_view token, std::string_view prefix) {
    if (!token.starts_with(prefix)) return -1;
    const std::string_view digits = token.substr(prefix.size());
    if (!all_digits(digits) || digits.size() > 2) return -1;
    return std::stoi(std::string(digits));
}

/// Removes `;`, `//`, `@ ...` (ARM32) and `/* */` comments, honouring quotes.
std::string_view strip_comment(std::string_view line) {
    line = trim(line);
    if (line.starts_with('#')) return {};  // GAS x86 comment / C preprocessor line in .S files
    char quote = 0;
    for (std::size_t i = 0; i < line.size(); ++i) {
        const char c = line[i];
        if (quote != 0) {
            if (c == '\\') ++i;
            else if (c == quote) quote = 0;
            continue;
        }
        if (c == '"' || c == '\'') {
            quote = c;
        } else if (c == ';' || (c == '/' && i + 1 < line.size() && (line[i + 1] == '/' || line[i + 1] == '*'))) {
            return trim(line.substr(0, i));
        } else if (c == '@' && (i == 0 || is_blank(line[i - 1])) && (i + 1 == line.size() || is_blank(line[i + 1]))) {
            return trim(line.substr(0, i));
        }
    }
    return line;
}

struct AsmLine {
    std::string label;      ///< Defined label (original case), if any
    std::string mnemonic;   ///< Lower-cased instruction or directive
    std::string operands;   ///< Raw operand text (original case)
    std::vector<std::string> tokens;  ///< Lower-cased operand tokens without `%`/`$` sigils
    std::vector<std::string> raw_tokens;  ///< Operand tokens in original case
};

std::vector<std::string> tokenize(std::string_view text, bool lower) {
    std::vector<std::string> tokens;
    std::size_t i = 0;
    while (i < text.size()) {
        if (text[i] == '"' || text[i] == '\'') {  // skip string / char literals
            const char q = text[i++];
            while (i < text.size() && text[i] != q) i += (text[i] == '\\') ? 2 : 1;
            ++i;
            continue;
        }
        if (!is_token_char(text[i])) {
            ++i;
            continue;
        }
        std::size_t j = i;
        while (j < text.size() && is_token_char(text[j])) ++j;
        std::string_view tok = text.substr(i, j - i);
        while (!tok.empty() && (tok.front() == '%' || tok.front() == '$')) tok.remove_prefix(1);
        if (!tok.empty()) tokens.push_back(lower ? to_lower(tok) : std::string(tok));
        i = j;
    }
    return tokens;
}

AsmLine parse_line(std::string_view raw) {
    AsmLine line;
    std::string_view code = strip_comment(raw);
    // Leading "label:" (also numeric local labels such as "1:").
    std::size_t end = 0;
    while (end < code.size() && (is_token_char(code[end]) || code[end] == '@')) ++end;
    if (end > 0 && end < code.size() && code[end] == ':' && (end + 1 == code.size() || code[end + 1] != ':')) {
        line.label = std::string(code.substr(0, end));
        code = trim(code.substr(end + 1));
    }
    if (code.empty()) return line;
    const auto split = code.find_first_of(" \t");
    line.mnemonic = to_lower(code.substr(0, split));
    line.operands = split == std::string_view::npos ? std::string{} : std::string(trim(code.substr(split)));
    line.tokens = tokenize(line.operands, true);
    line.raw_tokens = tokenize(line.operands, false);
    // MASM "name PROC": the first word is the label.
    if (!line.tokens.empty() && line.tokens.front() == "proc" && line.label.empty()) {
        line.label = std::string(code.substr(0, split));
        line.mnemonic = "proc";
    }
    return line;
}

std::vector<AsmLine> parse_listing(std::string_view source) {
    std::vector<AsmLine> lines;
    std::size_t pos = 0;
    while (pos <= source.size()) {
        const auto nl = source.find('\n', pos);
        const auto raw = source.substr(pos, nl == std::string_view::npos ? std::string_view::npos : nl - pos);
        pos = (nl == std::string_view::npos) ? source.size() + 1 : nl + 1;
        AsmLine line = parse_line(raw);
        if (!line.label.empty() || !line.mnemonic.empty()) lines.push_back(std::move(line));
    }
    return lines;
}

// --- Registers --------------------------------------------------------------

constexpr std::array<std::string_view, 37> kX86Registers = {
    "rax", "rbx", "rcx", "rdx", "rsi", "rdi", "rbp", "rsp", "rip", "eax", "ebx", "ecx", "edx",
    "esi", "edi", "ebp", "esp", "ax",  "bx",  "cx",  "dx",  "si",  "di",  "bp",  "al",  "bl",
    "cl",  "dl",  "ah",  "bh",  "ch",  "dh",  "sil", "dil", "bpl", "spl", "eflags"};

bool is_x86_register(std::string_view t) {
    if (in(t, kX86Registers)) return true;
    // r8d / r10w / r15b are x86-only; plain r8-r15 also exist on ARM32.
    if (t.size() >= 3 && t.front() == 'r' && (t.back() == 'd' || t.back() == 'w' || t.back() == 'b')) {
        const int n = register_index(t.substr(0, t.size() - 1), "r");
        if (n >= 8 && n <= 15) return true;
    }
    return register_index(t, "xmm") >= 0 || register_index(t, "ymm") >= 0 || register_index(t, "zmm") >= 0;
}

bool is_x86_simd_register(std::string_view t) {
    return register_index(t, "xmm") >= 0 || register_index(t, "ymm") >= 0 || register_index(t, "zmm") >= 0;
}

bool is_a64_register(std::string_view t) {
    if (t == "xzr" || t == "wzr") return true;
    const int x = register_index(t, "x");
    const int w = register_index(t, "w");
    return (x >= 0 && x <= 30) || (w >= 0 && w <= 30);
}

bool is_arm_simd_register(std::string_view t) {
    const auto dot = t.find('.');
    const std::string_view base = t.substr(0, dot);  // v0.4s -> v0
    const int v = register_index(base, "v");
    const int q = register_index(base, "q");
    return (v >= 0 && v <= 31) || (q >= 0 && q <= 31);
}

bool is_a32_register(std::string_view t) {
    const int r = register_index(t, "r");
    return (r >= 0 && r <= 7) || t == "lr" || t == "pc" || t == "cpsr" || t == "apsr";
}

bool is_any_register(std::string_view t) {
    const int r = register_index(t, "r");
    return is_x86_register(t) || is_a64_register(t) || is_a32_register(t) || (r >= 0 && r <= 15) || t == "sp" ||
           t == "fp" || t == "ip";
}

// --- Mnemonics --------------------------------------------------------------

constexpr std::array<std::string_view, 54> kX86Mnemonics = {
    "lea",   "leaq",   "movq",   "movl",   "movb",   "movw",  "movabs", "movzx",  "movsx",  "movsxd", "movzbl",
    "call",  "callq",  "retq",   "pushq",  "popq",   "jmp",   "je",     "jne",    "jz",     "jnz",    "jg",
    "jge",   "jl",     "jle",    "ja",     "jae",    "jb",    "jbe",    "js",     "jns",    "syscall", "int",
    "leave", "cqo",    "cdq",    "cdqe",   "idiv",   "div",   "imul",   "xchg",   "rep",    "popcnt", "lzcnt",
    "tzcnt", "bsr",    "bsf",    "shl",    "sar",    "inc",   "dec",    "test",   "xor",    "not"};

constexpr std::array<std::string_view, 31> kA64Mnemonics = {
    "ldp",  "stp",  "adrp", "tbz",   "tbnz", "movz", "movk",   "movn", "csel", "csinc", "csinv",
    "cset", "cinc", "cneg", "csetm", "ldur", "stur", "ldursw", "sxtw", "uxtw", "madd",  "msub",
    "ldrsw", "br",  "blr",  "smulh", "umulh", "fmov", "ubfiz", "sbfiz", "bfxil"};

constexpr std::array<std::string_view, 15> kArmConditions = {"eq", "ne", "gt", "lt", "ge", "le", "hi", "lo",
                                                            "hs", "ls", "cs", "cc", "mi", "pl", "al"};

constexpr std::array<std::string_view, 12> kA32Mnemonics = {"bx",    "blx",   "swi",   "ldmia", "ldmfd", "stmdb",
                                                           "stmfd", "ldm",   "stm",   "it",    "ite",   "itt"};

bool is_arm32_conditional(std::string_view m) {
    if (m.size() == 3 && m.front() == 'b' && in(m.substr(1), kArmConditions)) return true;  // beq, bne ...
    for (const std::string_view base : {"mov", "add", "sub", "ldr", "str", "cmp", "orr", "eor", "bx", "pop"}) {
        if (m.size() == base.size() + 2 && m.starts_with(base) && in(m.substr(base.size()), kArmConditions)) {
            return true;
        }
    }
    return false;
}

constexpr std::array<std::string_view, 33> kBitwiseMnemonics = {
    "and", "andq", "andl", "or",   "orq",  "orl",  "not",  "shl",   "shlq", "shr",  "shrq",
    "sar", "sarq", "rol",  "ror",  "bt",   "bts",  "btr",  "bswap", "andn", "orr",  "eor",
    "bic", "mvn",  "lsl",  "lsr",  "asr",  "ubfx", "sbfx", "bfi",   "clz",  "rbit", "rev"};

bool is_bitwise(const AsmLine& line) {
    const std::string_view m = line.mnemonic;
    if (m == "xor" || m == "xorq" || m == "xorl") {  // `xor r, r` is just zeroing
        return line.tokens.size() < 2 || line.tokens[0] != line.tokens[1];
    }
    if (m == "eor" && line.tokens.size() == 3 && line.tokens[1] == line.tokens[2]) return false;
    return in(m, kBitwiseMnemonics) || m == "popcnt" || m == "lzcnt" || m == "tzcnt" || m == "bsr" || m == "bsf" ||
           m == "tst" || m == "tbz" || m == "tbnz";
}

bool is_call(std::string_view m) { return m == "call" || m == "callq" || m == "bl" || m == "blx"; }

void push_unique(std::vector<std::string>& list, std::string_view value) {
    if (list.size() >= kMaxListedSymbols) return;
    if (std::find(list.begin(), list.end(), value) == list.end()) list.emplace_back(value);
}

bool is_local_label(std::string_view name) { return name.starts_with('.') || all_digits(name); }

bool has_indexed_operand(const AsmLine& line) {
    const std::string& ops = line.operands;
    for (std::size_t open = ops.find_first_of("[("); open != std::string::npos;
         open = ops.find_first_of("[(", open + 1)) {
        const char close_char = ops[open] == '[' ? ']' : ')';
        const auto close = ops.find(close_char, open);
        if (close == std::string::npos) break;
        const std::string_view inner(ops.data() + open + 1, close - open - 1);
        if (inner.find('*') != std::string_view::npos) return true;
        int registers = 0;
        for (const auto& tok : tokenize(inner, true)) registers += is_any_register(tok) ? 1 : 0;
        if (registers >= 2) return true;
    }
    return false;
}

void score_line(const AsmLine& line, ArchitectureScores& s) {
    const std::string_view m = line.mnemonic;
    const bool brace_list = line.operands.starts_with('{');
    for (const auto& tok : line.tokens) {
        if (is_x86_register(tok)) ++s.x86_64;
        if (is_a64_register(tok)) ++s.aarch64;
        if (is_a32_register(tok)) ++s.arm32;
    }
    if (m.empty()) return;
    if (in(m, kX86Mnemonics) || ((m == "push" || m == "pop") && !brace_list) || m.starts_with("cmov") ||
        (m.starts_with("set") && m.size() <= 5 && m != "set")) {
        s.x86_64 += 2;
    }
    if (in(m, kA64Mnemonics) || (m.starts_with("b.") && in(m.substr(2), kArmConditions))) s.aarch64 += 2;
    if (in(m, kA32Mnemonics) || is_arm32_conditional(m) || ((m == "push" || m == "pop") && brace_list)) {
        s.arm32 += 2;
    }
    // Directives.
    if (m == "bits" || m == "default" || m == ".intel_syntax" || m == ".att_syntax" || m.starts_with("res") ||
        m == "dq" || m == ".code64") {
        s.x86_64 += 4;
    }
    if (m == ".xword") s.aarch64 += 4;
    if (m == ".arm" || m == ".thumb" || m == ".thumb_func" || m == ".syntax" || m == ".fpu" ||
        m == ".eabi_attribute") {
        s.arm32 += 4;
    }
    if (m == ".arch" && !line.tokens.empty()) {
        const std::string& arch = line.tokens.front();
        if (arch.starts_with("armv8") || arch.starts_with("armv9")) s.aarch64 += 4;
        else if (arch.starts_with("armv")) s.arm32 += 4;
    }
}

AsmArchitecture pick_architecture(const ArchitectureScores& s) {
    const int best = std::max({s.x86_64, s.aarch64, s.arm32});
    if (best <= 0) return AsmArchitecture::Unknown;
    const int winners = (s.x86_64 == best) + (s.aarch64 == best) + (s.arm32 == best);
    if (winners != 1) return AsmArchitecture::Unknown;
    if (s.x86_64 == best) return AsmArchitecture::X86_64;
    if (s.aarch64 == best) return AsmArchitecture::AArch64;
    return AsmArchitecture::Arm32;
}

AsmSyntax detect_syntax(const std::vector<AsmLine>& lines, AsmArchitecture arch) {
    if (arch == AsmArchitecture::AArch64 || arch == AsmArchitecture::Arm32) return AsmSyntax::ArmGnu;
    if (arch != AsmArchitecture::X86_64) return AsmSyntax::Unknown;
    int att = 0;
    int intel = 0;
    for (const auto& line : lines) {
        if (line.mnemonic == ".intel_syntax") return AsmSyntax::Intel;
        if (line.mnemonic == ".att_syntax") return AsmSyntax::Att;
        const std::string& ops = line.operands;
        for (std::size_t i = 0; i + 1 < ops.size(); ++i) {
            if (ops[i] == '%' && std::isalpha(static_cast<unsigned char>(ops[i + 1])) != 0) ++att;
        }
        if (ops.find('[') != std::string::npos || line.mnemonic == "bits" || line.mnemonic == "section" ||
            line.mnemonic == "global" || line.mnemonic == "proc" || line.mnemonic.starts_with("res")) {
            ++intel;
        }
    }
    return att > intel ? AsmSyntax::Att : AsmSyntax::Intel;
}

TargetOs detect_os(const std::vector<AsmLine>& lines) {
    int linux_score = 0;
    int mac = 0;
    int windows = 0;
    for (const auto& line : lines) {
        const std::string& m = line.mnemonic;
        const std::string lowered_ops = to_lower(line.operands);
        for (const auto& tok : line.tokens) {
            if (tok == "exitprocess" || tok == "getstdhandle" || tok == "writeconsolea" || tok == "writeconsolew" ||
                tok == "writefile" || tok == "readfile" || tok == "messageboxa" || tok == "heapalloc") {
                windows += 3;
            }
            if (tok.starts_with("0x2000") || tok.starts_with("0x02000") || tok.starts_with("__text") ||
                tok.starts_with("__data") || tok == "__cstring") {
                mac += 3;
            }
            if (tok == "_start") linux_score += 2;
            if (tok == "_main") mac += 1;
        }
        if (m == "includelib" || m == "proc" || m == "endp" || m == ".code") windows += 3;
        if (lowered_ops.find("@page") != std::string::npos) mac += 3;
        if (lowered_ops.find("@plt") != std::string::npos || lowered_ops.find("@function") != std::string::npos ||
            lowered_ops.find("%function") != std::string::npos || lowered_ops.find(".note.gnu") != std::string::npos) {
            linux_score += 3;
        }
        if (m == "syscall") linux_score += 1;
        if ((m == "svc" || m == "swi") && !line.tokens.empty()) {
            if (line.tokens.front() == "0x80") mac += 3;
            else if (line.tokens.front() == "0") linux_score += 2;
        }
        if (m == "int" && !line.tokens.empty() && (line.tokens.front() == "0x80" || line.tokens.front() == "80h")) {
            linux_score += 3;
        }
        if (line.label == "_start") linux_score += 2;
    }
    const int best = std::max({linux_score, mac, windows});
    if (best <= 0) return TargetOs::Unknown;
    if ((linux_score == best) + (mac == best) + (windows == best) != 1) return TargetOs::Unknown;
    if (linux_score == best) return TargetOs::Linux;
    if (mac == best) return TargetOs::MacOS;
    return TargetOs::Windows;
}

bool sets_up_frame(const AsmLine& line) {
    const std::string_view m = line.mnemonic;
    const auto& t = line.tokens;
    if ((m == "push" || m == "pushq") && !t.empty() && t.front() == "rbp") return true;
    if ((m == "mov" || m == "movq") && t.size() == 2 && ((t[0] == "rbp" && t[1] == "rsp") || (t[0] == "rsp" && t[1] == "rbp"))) {
        return true;
    }
    if (m == "stp" && t.size() >= 2 && t[0] == "x29" && t[1] == "x30") return true;
    if ((m == "mov" || m == "add") && !t.empty() && (t[0] == "x29" || t[0] == "fp" || t[0] == "r11") && t.size() >= 2 &&
        t[1] == "sp") {
        return true;
    }
    return m == "push" && line.operands.starts_with('{') &&
           std::any_of(t.begin(), t.end(), [](const std::string& r) { return r == "fp" || r == "r11"; });
}

/// For section-switching lines: true for code sections, false for data; nullopt otherwise.
std::optional<bool> section_kind(const AsmLine& line) {
    const std::string& m = line.mnemonic;
    if (m == ".text" || m == ".code") return true;
    if (m == ".data" || m == ".bss" || m == ".rodata" || m == ".const" || m == ".cstring") return false;
    if ((m == "section" || m == ".section" || m == "segment") && !line.tokens.empty()) {
        const std::string& name = line.tokens.front();
        return name.find("text") != std::string::npos || name.find("code") != std::string::npos;
    }
    return std::nullopt;
}

/// Data-definition directives (`dq`, `.word`, `resb`, ...) mark a label as data, not code.
bool is_data_directive(std::string_view m) {
    static constexpr std::array<std::string_view, 21> kData = {
        "db",    "dw",    "dd",     "dq",     "dt",   "resb",   "resw",  "resd",   "resq",  "equ",  "times",
        ".byte", ".word", ".short", ".hword", ".long", ".quad", ".xword", ".ascii", ".asciz", ".skip"};
    return in(m, kData) || m == ".string" || m == ".zero" || m == ".space" || m == ".int" || m == ".float" ||
           m == ".double";
}

}  // namespace

ArchitectureScores score_architectures(std::string_view source) {
    ArchitectureScores s;
    for (const auto& line : parse_listing(source)) score_line(line, s);
    return s;
}

AsmArchitecture detect_asm_architecture(std::string_view source) {
    return pick_architecture(score_architectures(source));
}

CallingConvention default_calling_convention(AsmArchitecture arch, TargetOs os) noexcept {
    switch (arch) {
        case AsmArchitecture::X86_64: return os == TargetOs::Windows ? CallingConvention::Win64 : CallingConvention::SysV;
        case AsmArchitecture::AArch64: return CallingConvention::Aapcs64;
        case AsmArchitecture::Arm32: return CallingConvention::Aapcs32;
        case AsmArchitecture::Unknown: break;
    }
    return CallingConvention::Unknown;
}

AsmMetadata analyze_assembly(std::string_view source) {
    const std::vector<AsmLine> lines = parse_listing(source);

    ArchitectureScores scores;
    for (const auto& line : lines) score_line(line, scores);

    AsmMetadata meta;
    meta.architecture = pick_architecture(scores);
    meta.syntax = detect_syntax(lines, meta.architecture);
    meta.os = detect_os(lines);
    meta.calling_convention = default_calling_convention(meta.architecture, meta.os);

    std::unordered_set<std::string> defined;
    for (const auto& line : lines) {
        if (!line.label.empty()) defined.insert(line.label);
    }

    std::unordered_set<std::string> call_targets;
    for (const auto& line : lines) {
        const std::string& m = line.mnemonic;
        if ((m == "global" || m == ".globl" || m == ".global" || m == "public") && !line.raw_tokens.empty()) {
            for (const auto& sym : line.raw_tokens) push_unique(meta.entry_points, sym);
        } else if ((m == "extern" || m == ".extern" || m == "extrn") && !line.raw_tokens.empty()) {
            push_unique(meta.external_calls, line.raw_tokens.front());
        } else if (is_call(m) && !line.raw_tokens.empty() && !line.operands.starts_with('*')) {
            const std::string& target = line.raw_tokens.front();
            if (is_any_register(to_lower(target))) continue;  // indirect call
            if (defined.contains(target)) call_targets.insert(target);
            else if (!is_local_label(target)) push_unique(meta.external_calls, target);
        }

        if (m == "syscall" || m == "sysenter" || m == "svc" || m == "swi" ||
            (m == "int" && !line.tokens.empty() && (line.tokens.front() == "0x80" || line.tokens.front() == "80h"))) {
            meta.uses_syscalls = true;
        }
        for (const auto& tok : line.tokens) {
            if (is_x86_simd_register(tok) || is_arm_simd_register(tok)) meta.uses_simd = true;
        }
        if (is_bitwise(line)) meta.uses_bitwise = true;
        if (has_indexed_operand(line)) meta.uses_indexed_memory = true;
        if (sets_up_frame(line)) meta.uses_stack_frame = true;
    }

    // Functions: exported symbols, call targets and every non-local label in a code section.
    bool in_code = true;  // listings without section directives are treated as code
    for (const auto& line : lines) {
        if (const auto section = section_kind(line)) in_code = *section;
        if (line.label.empty() || is_local_label(line.label)) continue;
        if (in_code && !is_data_directive(line.mnemonic)) {
            push_unique(meta.functions, line.label);
            continue;
        }
        const bool exported = std::find(meta.entry_points.begin(), meta.entry_points.end(), line.label) !=
                              meta.entry_points.end();
        if (exported || call_targets.contains(line.label)) push_unique(meta.functions, line.label);
    }
    return meta;
}

}  // namespace vulcan
