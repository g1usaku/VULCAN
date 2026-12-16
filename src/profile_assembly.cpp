// Assembly (x86-64, AArch64, ARM32) -> C++20 lifting profile.
#include "vulcan/language_profiles.hpp"

namespace vulcan {
namespace {

// Note: keep every raw string literal well below MSVC's 16 KB literal limit.
constexpr std::string_view kGuidance = R"(Assembly -> C++20 lifting profile:

Lifting workflow (do this analysis silently, then write the code)
1. Functions: split the listing at exported symbols, `call`/`bl` targets, tail-call `jmp`/`b` targets and the entry point (`_start`, `main`). Local labels (`.loop`, `.L3`, `1:`) are basic blocks of the enclosing function. Assembler macros expand inline.
2. Signatures: from the calling convention, parameters are the argument registers read before being written; the return value is the result register written before `ret`; callee-saved registers saved in the prologue are locals, not parameters. A pointer parameter paired with a count -> `std::span<const T>` (or `std::span<T>` if written); a lone pointer -> `const T*` / `T*`; a pointer + length of bytes -> `std::span<const std::uint8_t>` or `std::string_view`.
3. Control flow: compare + conditional branch over a block -> `if`; two-armed diamonds -> `if/else`; a backward branch to a loop header -> `while`, `do/while` or `for` (recognise counter initialisation, condition and increment); jump tables -> `switch`; conditional selects/moves -> `?:`. Never emit `goto` unless the control flow is irreducible.
4. Memory: `[base + index*scale + disp]` -> `base[index]` where `scale` is the element size; fixed displacements from one base pointer -> fields of a struct whose layout matches the offsets (declare it with fixed-width members; add `static_assert(sizeof(T) == N)` when the layout matters); pointer increments by the element size -> range-based loops; stack slots (`[rbp - 8]`, `[sp, #16]`) -> local variables.
5. Types: operand width selects the type (8/16/32/64 bits -> `std::uint8_t`/`std::uint16_t`/`std::uint32_t`/`std::uint64_t`); signedness comes from signed vs unsigned conditions, sign vs zero extension, arithmetic vs logical shifts and signed vs unsigned multiply/divide. Preserve wraparound: do arithmetic in unsigned types of the original width and convert explicitly; avoid signed overflow (undefined behaviour in C++).
6. Bitwise logic: AND/OR/XOR/NOT and shifts map to `&`, `|`, `^`, `~`, `<<`, `>>` on unsigned operands; rotates -> `std::rotl` / `std::rotr`; population count and leading/trailing zero counts -> `std::popcount`, `std::countl_zero`, `std::countr_zero` from `<bit>`; byte swaps -> a small portable helper (`std::byteswap` is C++23). Masks and shift counts stay as named `constexpr` values when they carry meaning.
7. Data: `.data`/`.rodata` tables and strings -> `constexpr std::array` / `std::string_view`; `.bss` buffers -> zero-initialised `std::array` (or locals when only one function uses them); `equ`/`.equ`/`.set` -> `constexpr`; computed lengths (`$ - label`, `. - label`) -> `.size()`.
8. System interface: `write(1 or 2, buf, len)` -> `std::cout` / `std::cerr` writing exactly those bytes; `read(0, ...)` -> `std::cin`; `exit` / `exit_group` -> return the status from `main()`; libc calls (`printf`, `puts`, `putchar`, `strlen`, `memcpy`, `memset`, `malloc`/`free`) -> iostreams, `std::string_view::size()`, `std::copy`, `std::fill`, containers. The program's output must be byte-identical, including newlines, padding and number formatting.

Readability rules
- Name variables after their role (`sum`, `max_value`, `index`, `remaining`, `checksum`), never after registers.
- Annotate concisely: put a short trailing comment where each register-held variable or parameter is introduced, mapping it back (`std::uint64_t total = 0;  // rax`), a one-line comment above each lifted function naming its original label and argument registers (`// sum_array(rdi = data, rsi = count) -> rax`), and comments on non-obvious lifted instructions (`// div rcx: quotient in rax, remainder in rdx`). One comment per mapping, not one per line.
- Do not emulate registers, flags, the stack or raw memory unless observable behaviour depends on it. Prefer `<algorithm>`, `<numeric>` and `<bit>` when they express the loop exactly.)";

constexpr std::string_view kX86Specialization = R"(x86-64 specifics:
- Registers: rax..r15 (64-bit), eax..r15d (32-bit: a write zero-extends into the full register), ax..r15w (16-bit), al/ah..r15b (8-bit); rsp is the stack pointer, rbp the optional frame pointer, rip-relative operands (`[rel label]`, `label(%rip)`) address globals.
- Flags: `cmp a, b` then `jl/jle/jg/jge` = signed comparison of a with b; `jb/jbe/ja/jae` = unsigned; `je/jz` / `jne/jnz` = equality; `test a, a` + `jz` = `a == 0`; `test x, 1` = low-bit check (`x % 2`); `js`/`jns` = sign; `setcc` / `cmovcc` -> boolean / conditional expressions; `dec reg` + `jnz` = counted loop.
- Idioms: `xor r, r` = 0; `lea r, [a + b*k + c]` without a dereference is arithmetic; `imul r, src, k` = multiply; `cqo`/`cdq` + `idiv` = signed division (quotient rax, remainder rdx, truncating toward zero like C++); `xor edx, edx` + `div` = unsigned division; `neg`, `not`, `shl`/`sal`, `shr` (logical), `sar` (arithmetic), `rol`/`ror`, `bt`/`bts`/`btr`, `bsf`/`bsr`/`tzcnt`/`lzcnt`/`popcnt`, `bswap`; `movzx`/`movsx`/`movsxd` = zero/sign extension; `rep movsb`/`rep stosb` -> `std::copy` / `std::fill`.
- SSE/AVX: scalar `movsd`/`addsd`/`mulsd`/`cvtsi2sd` -> `double` (`ss` suffix -> `float`); packed `ps`/`pd`/`p*` operations -> plain loops over the lanes (no intrinsics).
- Frames: `push rbp; mov rbp, rsp; sub rsp, N` ... `leave; ret` is the prologue/epilogue; `[rbp - k]` slots are locals; pushes/pops of callee-saved registers are not data.)";

constexpr std::string_view kAarch64Specialization = R"(AArch64 (ARM64) specifics:
- Registers: x0-x30 are 64-bit and w0-w30 their low 32 bits (a write to wN zero-extends into xN); xzr/wzr read as zero; sp is the stack pointer, x29 the frame pointer, x30 the link register (return address); v0-v31 (with q/d/s/h/b views) hold SIMD and floating-point values.
- AAPCS64: integer/pointer arguments in x0-x7 (w0-w7 when 32-bit), floating-point arguments in d0-d7/s0-s7, result in x0 (x0:x1 for 128-bit) or d0/s0; x19-x28 are callee-saved (long-lived locals); x9-x15 are temporaries; x8 is the indirect-result register and the Linux syscall number. `stp x29, x30, [sp, #-16]!` / `ldp x29, x30, [sp], #16` are prologue/epilogue, not data.
- Addressing: `[xN, #imm]` offset (struct field or array element), `[xN, #imm]!` pre-index (pointer += imm, then access), `[xN], #imm` post-index (access, then pointer += imm -> `*p++` loops), `[xN, xM, lsl #k]` = `base[index]` with 2^k-byte elements, `[xN, wM, sxtw #k]` sign-extended 32-bit index. Load/store width: `ldr`/`str` with x = 8 bytes, with w = 4, `ldrh`/`strh` = 2, `ldrb`/`strb` = 1; `ldrsw`/`ldrsh`/`ldrsb` sign-extend. `adrp xN, sym` + `add xN, xN, :lo12:sym` (Apple: `sym@PAGE` / `sym@PAGEOFF`) = the address of `sym`; `ldr xN, =sym` loads a literal.
- Flags and branches: `cmp`/`cmn`/`subs`/`adds`/`tst` set NZCV; `b.eq`/`b.ne` equality, `b.lt`/`b.le`/`b.gt`/`b.ge` signed, `b.lo`/`b.ls`/`b.hi`/`b.hs` (= `b.cc`/`b.cs`) unsigned, `b.mi`/`b.pl` sign; `cbz`/`cbnz` compare a register with zero; `tbz`/`tbnz xN, #b` test bit b (`(x >> b) & 1`); `csel`/`csinc`/`csneg`/`cset`/`cinc` -> conditional expressions; `subs x, x, #1` + `b.ne` = counted loop.
- Arithmetic idioms: `madd d, a, b, c` = `a * b + c`; `msub d, a, b, c` = `c - a * b` (after `udiv`/`sdiv` this is the remainder); `udiv`/`sdiv` truncate toward zero and return 0 when dividing by zero (no trap) -> guard the divisor if it can be zero; `neg`, `mvn` (= `~`), `bic` (= `a & ~b`), `orr`, `eor`, `and`; `lsl`/`lsr`/`asr`/`ror` shifts and rotates (`ror w, w, #27` = rotate left by 5); `ubfx`/`sbfx`/`bfi`/`ubfiz` -> shift-and-mask expressions; `clz`, `rbit` + `clz` (trailing zeros), `rev`/`rev16` -> `<bit>` helpers; `movz` + `movk` sequences assemble one 64-bit constant.)";

constexpr std::string_view kArm32Specialization = R"(ARM32 (A32 / Thumb-2) specifics:
- Registers: r0-r12 are 32-bit general-purpose registers, r13 = sp, r14 = lr (return address), r15 = pc; r11 (A32) or r7 (Thumb) is the frame pointer. All integer values are 32-bit -> `std::uint32_t` / `std::int32_t`; 64-bit values live in register pairs (r0:r1).
- AAPCS: arguments in r0-r3 then on the stack, result in r0 (r0:r1 for 64-bit), r4-r11 callee-saved; `push {r4-r7, lr}` ... `pop {r4-r7, pc}` is the prologue/epilogue and `bx lr` / `pop {..., pc}` returns.
- Conditional execution: almost any instruction may carry a condition suffix (`addeq`, `movgt`, `ldrne`) or sit inside an `it`/`ite`/`itt` block -> wrap it in `if` or use a conditional expression; the `s` suffix (`adds`, `subs`, `movs`) updates the flags.
- Branches: `beq`/`bne`, signed `blt`/`ble`/`bgt`/`bge`, unsigned `blo`/`bls`/`bhi`/`bhs` (`bcc`/`bcs`), `bmi`/`bpl`; Thumb `cbz`/`cbnz` compare with zero; `bl` calls, `blx` calls through a register or switches instruction set.
- Flexible second operand: `add r0, r1, r2, lsl #2` = `r1 + (r2 << 2)`, `eor r2, r3, r2, ror #27` = `r3 ^ std::rotr(r2, 27)`, `mov r0, r1, asr #3`; `ldr r0, =label` loads an address or a 32-bit constant; `movw`/`movt` build a constant in two halves.
- Memory: `ldr`/`str` (4 bytes), `ldrh`/`strh` (2), `ldrb`/`strb` (1), `ldrsb`/`ldrsh` (sign-extending), `ldrd`/`strd` (8); addressing `[rN, #imm]`, pre-index `[rN, #imm]!`, post-index `[rN], #imm`, scaled `[rN, rM, lsl #k]`; `ldm`/`stm` (`ia`, `db`, `!` write-back) move several consecutive words -> struct copies or unrolled array accesses.
- No hardware divide on many cores: calls to `__aeabi_idiv`/`__aeabi_uidiv`/`__aeabi_uidivmod` are plain `/` and `%`.)";

constexpr std::string_view kX86ExampleSource = R"(; uint64_t count_bits(const uint64_t* data /* rdi */, uint64_t n /* rsi */)
count_bits:
        xor     eax, eax
        test    rsi, rsi
        jz      .done
.loop:  popcnt  rdx, [rdi]
        add     rax, rdx
        add     rdi, 8
        dec     rsi
        jnz     .loop
.done:  ret)";

constexpr std::string_view kX86ExampleCpp = R"(#include <bit>
#include <cstdint>
#include <span>

// count_bits(rdi = data, rsi = n) -> rax
[[nodiscard]] std::uint64_t count_bits(std::span<const std::uint64_t> data) noexcept {
    std::uint64_t total = 0;  // rax (xor eax, eax)
    for (const std::uint64_t word : data) {  // rdi += 8 / dec rsi; empty span = `test rsi, rsi; jz .done`
        total += static_cast<std::uint64_t>(std::popcount(word));  // popcnt rdx, [rdi]
    }
    return total;
})";

constexpr std::string_view kAarch64ExampleSource = R"(// int64_t clamp_sum(const int32_t* a /* x0 */, int64_t n /* x1 */, int64_t limit /* x2 */)
clamp_sum:
        mov     x3, xzr
        cbz     x1, 2f
1:      ldrsw   x4, [x0], #4
        cmp     x4, x2
        csel    x4, x4, x2, lt
        add     x3, x3, x4
        subs    x1, x1, #1
        b.ne    1b
2:      mov     x0, x3
        ret)";

constexpr std::string_view kAarch64ExampleCpp = R"(#include <algorithm>
#include <cstdint>
#include <span>

// clamp_sum(x0 = a, x1 = n, x2 = limit) -> x0
[[nodiscard]] std::int64_t clamp_sum(std::span<const std::int32_t> a, std::int64_t limit) noexcept {
    std::int64_t total = 0;  // x3 (mov x3, xzr)
    for (const std::int32_t value : a) {  // ldrsw x4, [x0], #4: sign-extending post-increment load
        total += std::min<std::int64_t>(value, limit);  // cmp x4, x2 / csel ..., lt
    }
    return total;  // cbz x1 skips the loop when n == 0
})";

constexpr std::string_view kArm32ExampleSource = R"(@ uint32_t checksum(const uint8_t* buf /* r0 */, uint32_t len /* r1 */)
checksum:
        push    {r4, lr}
        mov     r2, #0
        cmp     r1, #0
        beq     2f
1:      ldrb    r3, [r0], #1
        eor     r2, r3, r2, ror #27
        subs    r1, r1, #1
        bne     1b
2:      mov     r0, r2
        pop     {r4, pc})";

constexpr std::string_view kArm32ExampleCpp = R"(#include <bit>
#include <cstdint>
#include <span>

// checksum(r0 = buf, r1 = len) -> r0
[[nodiscard]] std::uint32_t checksum(std::span<const std::uint8_t> buf) noexcept {
    std::uint32_t hash = 0;  // r2
    for (const std::uint8_t byte : buf) {  // ldrb r3, [r0], #1 (post-increment)
        hash = byte ^ std::rotr(hash, 27);  // eor r2, r3, r2, ror #27
    }
    return hash;  // push {r4, lr} / pop {r4, pc} only save registers
})";

}  // namespace

LanguageProfile assembly_profile(AsmArchitecture arch) noexcept {
    switch (arch) {
        case AsmArchitecture::X86_64:
            return {"Assembly -> C++20 lifting profile (x86-64)", kGuidance, kX86Specialization,
                    {kX86ExampleSource, kX86ExampleCpp}};
        case AsmArchitecture::AArch64:
            return {"Assembly -> C++20 lifting profile (AArch64)", kGuidance, kAarch64Specialization,
                    {kAarch64ExampleSource, kAarch64ExampleCpp}};
        case AsmArchitecture::Arm32:
            return {"Assembly -> C++20 lifting profile (ARM32)", kGuidance, kArm32Specialization,
                    {kArm32ExampleSource, kArm32ExampleCpp}};
        case AsmArchitecture::Unknown: break;
    }
    // Architecture not detected: give the generic rules plus the most common dialect notes.
    return {"Assembly -> C++20 lifting profile", kGuidance, kX86Specialization, {kX86ExampleSource, kX86ExampleCpp}};
}

std::string_view syntax_note(AsmSyntax syntax) noexcept {
    switch (syntax) {
        case AsmSyntax::Intel:
            return "Intel syntax: `op dst, src`; memory operands in brackets with size keywords (`qword [rdi + rcx*8]`, `dword ptr [...]`); NASM `db/dw/dd/dq`, `resb/resq`, `equ`, `%macro`; MASM `PROC/ENDP`.";
        case AsmSyntax::Att:
            return "AT&T syntax: `op src, dst` (operands reversed); registers prefixed with `%`, immediates with `$`; memory `disp(base, index, scale)`; size suffixes b/w/l/q (`movq`, `addl`); `call f@PLT` calls an external function.";
        case AsmSyntax::ArmGnu:
            return "GNU ARM syntax: `op dst, src1, src2`; immediates prefixed with `#`; numeric local labels referenced as `1b` (backward) / `1f` (forward); `.word`/`.xword`/`.quad`/`.ascii`/`.asciz`/`.skip` data; `.equ` constants; `.macro` expands inline.";
        case AsmSyntax::Unknown: break;
    }
    return {};
}

std::string_view os_note(TargetOs os, AsmArchitecture arch) noexcept {
    switch (os) {
        case TargetOs::Linux:
            switch (arch) {
                case AsmArchitecture::X86_64:
                    return "Linux x86-64 system calls: number in rax, arguments rdi, rsi, rdx, r10, r8, r9, `syscall`; 0 = read, 1 = write, 60 = exit, 231 = exit_group.";
                case AsmArchitecture::AArch64:
                    return "Linux AArch64 system calls: number in x8, arguments x0-x5, `svc #0`; 63 = read, 64 = write, 93 = exit, 94 = exit_group.";
                case AsmArchitecture::Arm32:
                    return "Linux ARM EABI system calls: number in r7, arguments r0-r6, `svc #0` (`swi 0`); 3 = read, 4 = write, 1 = exit, 248 = exit_group.";
                case AsmArchitecture::Unknown: break;
            }
            return "Linux system calls: translate write/read/exit to iostreams and the return value of main().";
        case TargetOs::MacOS:
            return arch == AsmArchitecture::AArch64
                       ? "macOS ARM64: global symbols carry a leading underscore (`_main` -> `main`); system calls use x16 for the number and `svc #0x80` (1 = exit, 3 = read, 4 = write)."
                       : "macOS x86-64: global symbols carry a leading underscore (`_main` -> `main`); system call numbers are 0x2000000 + BSD number (0x2000001 = exit, 0x2000004 = write).";
        case TargetOs::Windows:
            return "Windows: Win32 API calls (`GetStdHandle` + `WriteFile`/`WriteConsoleA` -> `std::cout`, `ExitProcess(n)` -> `return n` from main); the 32-byte shadow space and stack alignment in prologues are ABI bookkeeping, not data.";
        case TargetOs::Unknown: break;
    }
    return {};
}

std::string_view calling_convention_note(CallingConvention convention) noexcept {
    switch (convention) {
        case CallingConvention::SysV:
            return "System V AMD64 calling convention: integer/pointer arguments in rdi, rsi, rdx, rcx, r8, r9 (floating point in xmm0-xmm7), result in rax (rdx:rax for 128-bit, xmm0 for floating point); rbx, rbp, r12-r15 are callee-saved.";
        case CallingConvention::Win64:
            return "Microsoft x64 calling convention: arguments in rcx, rdx, r8, r9 (xmm0-xmm3 for floating point) then the stack above 32 bytes of shadow space, result in rax/xmm0; rbx, rbp, rdi, rsi, r12-r15 are callee-saved.";
        case CallingConvention::Aapcs64:
            return "AAPCS64 calling convention: arguments in x0-x7 (d0-d7 for floating point), result in x0/d0; x19-x28 callee-saved; x30 holds the return address.";
        case CallingConvention::Aapcs32:
            return "AAPCS calling convention: arguments in r0-r3 then the stack, result in r0 (r0:r1 for 64-bit); r4-r11 callee-saved; lr holds the return address.";
        case CallingConvention::Unknown: break;
    }
    return {};
}

}  // namespace vulcan
