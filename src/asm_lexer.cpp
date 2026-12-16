#include "vulcan/asm_lexer.hpp"

#include <algorithm>
#include <array>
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
    line.tokens = tokenize_operands(line.operands, true);
    line.raw_tokens = tokenize_operands(line.operands, false);
    // MASM "name PROC": the first word is the label.
    if (!line.tokens.empty() && line.tokens.front() == "proc" && line.label.empty()) {
        line.label = std::string(code.substr(0, split));
        line.mnemonic = "proc";
    }
    return line;
}

// --- Registers --------------------------------------------------------------

constexpr std::array<std::string_view, 37> kX86Registers = {
    "rax", "rbx", "rcx", "rdx", "rsi", "rdi", "rbp", "rsp", "rip", "eax", "ebx", "ecx", "edx",
    "esi", "edi", "ebp", "esp", "ax",  "bx",  "cx",  "dx",  "si",  "di",  "bp",  "al",  "bl",
    "cl",  "dl",  "ah",  "bh",  "ch",  "dh",  "sil", "dil", "bpl", "spl", "eflags"};

}  // namespace

std::vector<std::string> tokenize_operands(std::string_view text, bool lower) {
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

std::vector<AsmLine> lex_assembly(std::string_view source) {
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
bool is_local_label(std::string_view name) { return name.starts_with('.') || all_digits(name); }

}  // namespace vulcan
