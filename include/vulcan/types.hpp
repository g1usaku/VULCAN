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

/// LLM backend family. `Auto` infers it from VULCAN_API_URL (a loopback URL
/// selects Local); the others pin the wire format and default endpoint.
enum class LlmProvider {
    Auto,
    Anthropic,  ///< Anthropic Messages API
    OpenAI,     ///< OpenAI Chat Completions (or any hosted OpenAI-compatible API)
    Local,      ///< Local OpenAI-compatible server: llama.cpp, Ollama, LM Studio
};

/// "auto", "anthropic", "openai", "local".
[[nodiscard]] std::string_view to_cli_name(LlmProvider provider) noexcept;

/// "Anthropic", "OpenAI", "Local server", "Auto".
[[nodiscard]] std::string_view to_display_name(LlmProvider provider) noexcept;

/// Parses a provider name (case-insensitive): auto | anthropic | claude |
/// openai | local | ollama | llama.cpp | llamacpp | lmstudio | lm-studio.
[[nodiscard]] std::optional<LlmProvider> parse_llm_provider(std::string_view text);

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

/// One behavioural test: a stdin payload and/or CLI arguments fed to both the
/// original program (reference runtime) and the compiled C++20 binary.
struct BehaviorTestCase {
    std::string name;               ///< Optional label shown in reports.
    std::string stdin_data;         ///< Bytes written to the program's stdin.
    std::vector<std::string> args;  ///< Extra command-line arguments (never shell-interpreted).
    /// Expected stdout / exit status. The reference runtime, when available,
    /// always wins; these are the oracle only when it is not (e.g. assembly).
    std::optional<std::string> expected_stdout;
    std::optional<int> expected_exit_code;
    /// false for LLM-generated expectations, which are never used as an oracle.
    bool trusted_expectation = true;
};

/// Outcome of a differential-testing run.
enum class DiffStatus {
    NotRun,                 ///< Behavioural verification was not requested or had no test cases.
    Passed,                 ///< Every conclusive test case matched.
    Mismatch,               ///< At least one stdout or exit-code difference.
    SkippedRuntimeMissing,  ///< No interpreter on PATH, or assembly without a standalone harness.
    BuildFailed,            ///< The C++ compiled but could not be linked into a runnable binary.
    Error,                  ///< Infrastructure failure (temp dir, reference crashed on every case, ...).
};

/// "passed", "mismatch", "skipped (runtime missing)", ...
[[nodiscard]] std::string_view to_display_name(DiffStatus status) noexcept;

/// Per-test-case comparison between the reference and the C++ binary.
struct TestCaseOutcome {
    std::string name;
    std::string stdin_data;
    std::vector<std::string> args;
    std::string expected_stdout;  ///< Normalised reference stdout.
    std::string actual_stdout;    ///< Normalised C++ stdout.
    int expected_exit_code = 0;
    int actual_exit_code = -1;
    std::string actual_stderr;    ///< C++ stderr (diagnostic context only, never compared).
    bool timed_out = false;       ///< The C++ binary exceeded the per-run timeout.
    bool inconclusive = false;    ///< The reference itself timed out or failed to start.
    bool passed = false;
    std::string detail;           ///< First difference, e.g. `line 2: expected "3", got "2"`.
};

/// Aggregated differential-testing results.
struct DiffReport {
    DiffStatus status = DiffStatus::NotRun;
    std::string oracle;            ///< "python3", "ruby", "expected outputs", ...
    int test_cases_run = 0;        ///< Conclusive cases compared.
    int test_cases_passed = 0;
    std::vector<TestCaseOutcome> cases;
    std::string mismatch_details;  ///< Human-readable summary of failures / skip reason.
    std::string build_diagnostics; ///< Linker / compiler output when status == BuildFailed.

    [[nodiscard]] bool passed() const noexcept { return status == DiffStatus::Passed; }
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

    // Stage 3: behavioural (differential) verification.
    bool verify_behavior = false;              ///< Run DiffVerifier after a successful compile.
    bool auto_generate_tests = false;          ///< Ask the LLM for test cases when `test_cases` is empty.
    std::vector<BehaviorTestCase> test_cases;  ///< Caller-supplied cases (e.g. --test-inputs).
    int max_behavior_retries = 2;              ///< Behavioural repair rounds after a mismatch.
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

    // Stage 3: behavioural (differential) verification, mirroring the last DiffReport.
    bool diff_passed = false;      ///< true only when behaviour was verified and matched.
    int test_cases_run = 0;        ///< Conclusive test cases in the last run.
    std::string mismatch_details;  ///< Failure / skip summary from the last run.
    DiffReport behavior;           ///< Full last report (status, per-case outcomes).
    int behavior_runs = 0;         ///< Differential runs performed.
    int behavior_repairs = 0;      ///< LLM behavioural repair rounds used.
    std::vector<BehaviorTestCase> test_cases;  ///< Cases actually used (supplied or generated).
};

}  // namespace vulcan
