#pragma once
// Line-oriented lexer for assembly listings (NASM/MASM/GAS, x86-64 and ARM):
// strips comments (`;`, `//`, `/* */`, ARM `@`, leading `#`) while honouring
// string literals, splits labels / mnemonics / operands and classifies
// register names per architecture. Used by asm_analyzer.

#include <string>
#include <string_view>
#include <vector>

namespace vulcan {

/// One meaningful source line.
struct AsmLine {
    std::string label;                    ///< Defined label (original case), if any
    std::string mnemonic;                 ///< Lower-cased instruction or directive; may be empty
    std::string operands;                 ///< Raw operand text (original case)
    std::vector<std::string> tokens;      ///< Lower-cased operand tokens without `%`/`$` sigils
    std::vector<std::string> raw_tokens;  ///< The same tokens in original case
};

/// Lexes a whole listing; blank and comment-only lines are dropped. MASM
/// `name PROC` lines are reported with label `name` and mnemonic `proc`.
[[nodiscard]] std::vector<AsmLine> lex_assembly(std::string_view source);

/// Identifier-like tokens of an operand string (string literals skipped).
[[nodiscard]] std::vector<std::string> tokenize_operands(std::string_view text, bool lower);

/// Register classification on lower-cased tokens.
[[nodiscard]] bool is_x86_register(std::string_view token);       ///< rax..r15d, al, xmm0 ...
[[nodiscard]] bool is_x86_simd_register(std::string_view token);  ///< xmm/ymm/zmm
[[nodiscard]] bool is_a64_register(std::string_view token);       ///< x0-x30, w0-w30, xzr, wzr
[[nodiscard]] bool is_arm_simd_register(std::string_view token);  ///< v0-v31 (with arrangement), q0-q31
[[nodiscard]] bool is_a32_register(std::string_view token);       ///< r0-r7, lr, pc, cpsr (ARM32-only names)
[[nodiscard]] bool is_any_register(std::string_view token);       ///< Any of the above plus shared names

/// Local labels: NASM `.loop`, GAS `.L3`, numeric `1`.
[[nodiscard]] bool is_local_label(std::string_view name);

}  // namespace vulcan
