#pragma once
// Core value types shared by every VULCAN module.

#include <filesystem>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace vulcan {

/// Source languages VULCAN can translate into C++20.
enum class SourceLanguage {
    Python,
    Ruby,
    Assembly,  ///< x86-64 or ARM (AArch64 / ARM32) assembly; see AsmArchitecture
    Auto,      ///< Detect from file extension and content heuristics
};

/// Human-readable name, e.g. "Python", "Assembly".
[[nodiscard]] std::string_view to_display_name(SourceLanguage language) noexcept;

/// Short identifier as used on the CLI, e.g. "python", "ruby", "asm", "auto".
[[nodiscard]] std::string_view to_cli_name(SourceLanguage language) noexcept;

/// Parses a CLI language name (case-insensitive). Accepts
/// auto | python | py | ruby | rb | asm | assembly, plus every architecture
/// name accepted by parse_asm_architecture (x86-64, arm64, arm32, ...).
[[nodiscard]] std::optional<SourceLanguage> parse_language(std::string_view text);

/// Instruction-set architecture of an assembly input.
enum class AsmArchitecture {
    Unknown,  ///< Not detected / not assembly
    X86_64,
    AArch64,  ///< 64-bit ARM (ARMv8-A and later)
    Arm32,    ///< 32-bit ARM (A32 / Thumb-2)
};

/// Assembler dialect of an assembly input.
enum class AsmSyntax {
    Unknown,
    Intel,   ///< NASM / MASM / GAS `.intel_syntax`: `op dst, src`
    Att,     ///< GAS AT&T: `op src, dst`, `%reg`, `$imm`
    ArmGnu,  ///< GNU/LLVM ARM unified syntax
};

/// Operating system an assembly input targets (system calls, symbol naming).
enum class TargetOs { Unknown, Linux, MacOS, Windows };

/// Calling convention used to recover parameters and return values.
enum class CallingConvention {
    Unknown,
    SysV,     ///< System V AMD64: rdi, rsi, rdx, rcx, r8, r9 -> rax
    Win64,    ///< Microsoft x64: rcx, rdx, r8, r9 (+ shadow space) -> rax
    Aapcs64,  ///< AArch64 PCS: x0-x7 -> x0
    Aapcs32,  ///< 32-bit ARM AAPCS: r0-r3 -> r0
};

/// Source constructs whose C++ translation needs special care. Detected by a
/// cheap pre-scan of Python / Ruby inputs and surfaced to the LLM as hints.
enum class Construct {
    FloorDivision,        ///< Python `//`, Ruby integer `/` (both floor toward -inf)
    Modulo,               ///< `%` (sign follows the divisor in Python and Ruby)
    NegativeIndexing,     ///< `xs[-1]`
    Slicing,              ///< `xs[a:b]`, `s[::-1]`, Ruby `xs[1..]`
    Comprehension,        ///< list / dict / set comprehensions, generator expressions
    Generator,            ///< `yield` (Python generators, Ruby block yield)
    Dictionary,           ///< dict / Hash usage
    Set,                  ///< set / Set usage
    StringOps,            ///< split / join / strip / format / interpolation
    Sorting,              ///< sorted / sort / sort_by (stability matters)
    Exceptions,           ///< try/except/raise, begin/rescue/raise
    Classes,              ///< user-defined classes
    LargeIntegers,        ///< `**` or other arbitrary-precision arithmetic
    Lambdas,              ///< lambda / proc / closures
    Blocks,               ///< Ruby blocks `do |x|` / `{ |x| }`
    EachIterator,         ///< `each`, `each_with_index`, `times`, `upto`
    MapSelect,            ///< `map`/`collect`, `select`/`filter`/`reject`
    InjectReduce,         ///< `inject` / `reduce` / `sum`
    Symbols,              ///< `:name`, `&:method`
    Ranges,               ///< `(1..10)`, `range(...)`
    Accessors,            ///< `attr_reader` / `attr_accessor` / `@property`
    Mixins,               ///< Ruby `module` / `include`
    NilHandling,          ///< `None` / `nil` / `&.` / `Optional`
};

/// Stable snake_case identifier, e.g. "floor_division".
[[nodiscard]] std::string_view to_id(Construct construct) noexcept;

[[nodiscard]] std::string_view to_display_name(AsmArchitecture arch) noexcept;
[[nodiscard]] std::string_view to_display_name(AsmSyntax syntax) noexcept;
[[nodiscard]] std::string_view to_display_name(TargetOs os) noexcept;
[[nodiscard]] std::string_view to_display_name(CallingConvention convention) noexcept;

/// Short CLI name: "x86-64", "arm64", "arm32", "auto".
[[nodiscard]] std::string_view to_cli_name(AsmArchitecture arch) noexcept;

/// Parses an architecture name (case-insensitive):
/// x86-64 | x86_64 | amd64 | x64 -> X86_64; arm64 | aarch64 -> AArch64;
/// arm | arm32 | armv7 | aarch32 | thumb -> Arm32; auto -> Unknown.
[[nodiscard]] std::optional<AsmArchitecture> parse_asm_architecture(std::string_view text);

/// Structural facts about an assembly input.
struct AsmMetadata {
    AsmArchitecture architecture = AsmArchitecture::Unknown;
    AsmSyntax syntax = AsmSyntax::Unknown;
    TargetOs os = TargetOs::Unknown;
    CallingConvention calling_convention = CallingConvention::Unknown;
    std::vector<std::string> entry_points;    ///< global / exported symbols, in source order
    std::vector<std::string> functions;       ///< local call targets and entry points
    std::vector<std::string> external_calls;  ///< called or `extern` symbols not defined in the file
    bool uses_syscalls = false;
    bool uses_simd = false;             ///< xmm/ymm/zmm or ARM v/q registers
    bool uses_bitwise = false;          ///< and/or/xor/shift/rotate/bit-count instructions
    bool uses_indexed_memory = false;   ///< base + index*scale addressing
    bool uses_stack_frame = false;      ///< rbp / x29 / r11 frame setup
};

/// Pre-processing results that let prompts adapt to the concrete input.
struct SourceMetadata {
    AsmMetadata assembly;              ///< Meaningful only for SourceLanguage::Assembly
    std::vector<Construct> constructs; ///< Python / Ruby constructs that need care (sorted, unique)
};

/// Everything the pipeline needs to translate one input file.
struct TranspileRequest {
    std::filesystem::path input_path;  ///< Used for extension-based detection; may be empty.
    std::string source;                ///< Full source text of the input program.
    SourceLanguage language = SourceLanguage::Auto;
    int max_retries = 3;               ///< Number of compiler-feedback repair rounds.
    /// Caller-supplied hints (e.g. `--arch arm64`). Fields left Unknown/empty
    /// are filled in by the pipeline's pre-processing; set fields win.
    SourceMetadata metadata;
};

/// Outcome of compiling one candidate translation unit.
struct CompilerResult {
    bool success = false;
    int exit_code = -1;
    bool timed_out = false;
    std::string compiler;     ///< Compiler executable that was used.
    std::string diagnostics;  ///< Captured compiler stdout+stderr.
};

/// Final outcome of a full transpilation run.
struct TranspileResult {
    bool success = false;
    SourceLanguage language = SourceLanguage::Auto;  ///< Language actually used.
    SourceMetadata metadata;                         ///< Metadata the prompts were built from.
    std::string cpp_code;                            ///< Last candidate (verified when success).
    int attempts = 0;                                ///< Number of compile verifications run.
    std::vector<CompilerResult> history;             ///< One entry per verification.
    std::string error;                               ///< Set when success == false.
};

}  // namespace vulcan
