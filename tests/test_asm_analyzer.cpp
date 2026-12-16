#include "test_framework.hpp"
#include "vulcan/asm_analyzer.hpp"

#include <algorithm>

using namespace vulcan;

namespace {

bool contains(const std::vector<std::string>& list, std::string_view value) {
    return std::find(list.begin(), list.end(), value) != list.end();
}

constexpr const char* kNasmLinux = R"(; sum(rdi = ptr, rsi = n)
        bits 64
section .data
values: dq 1, -2, 3
section .text
global _start
sum:
        xor     eax, eax
.loop:  add     rax, [rdi + rcx*8]
        inc     rcx
        cmp     rcx, rsi
        jl      .loop
        ret
_start:
        lea     rdi, [values]
        mov     esi, 3
        call    sum
        mov     eax, 60
        syscall
)";

constexpr const char* kGasAtt = R"(        .text
        .globl  main
        .type   main, @function
main:
        pushq   %rbp
        movq    %rsp, %rbp
        movl    $0, %eax
        shrq    $3, %rdi
        call    puts@PLT
        popq    %rbp
        ret
)";

constexpr const char* kMasmWindows = R"(includelib kernel32.lib
extrn ExitProcess:proc
.code
main PROC
        sub     rsp, 28h
        mov     rcx, 0
        and     rcx, 0fh
        call    ExitProcess
main ENDP
END
)";

constexpr const char* kAarch64Linux = R"(// sum of int64 array
        .arch armv8-a
        .text
        .global _start
sum:    mov     x2, xzr
1:      ldr     x3, [x0], #8
        add     x2, x2, x3
        subs    x1, x1, #1
        b.ne    1b
        mov     x0, x2
        ret
_start: stp     x29, x30, [sp, #-16]!
        mov     x29, sp
        bl      sum
        bl      printf
        eor     x0, x0, x1, lsl #2
        mov     x8, #93
        svc     #0
)";

constexpr const char* kAarch64Mac = R"(        .globl _main
        .p2align 2
_main:
        adrp    x0, msg@PAGE
        add     x0, x0, msg@PAGEOFF
        ldr     w1, [x0, x2, lsl #2]
        mov     x16, #4
        svc     #0x80
        ret
)";

constexpr const char* kArm32Linux = R"(@ checksum(r0 = buf, r1 = len) -> r0
        .syntax unified
        .arm
        .text
        .global checksum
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
        movne   r0, #1
        pop     {r4, pc}
        mov     r7, #1
        svc     #0
)";

}  // namespace

TEST_CASE("asm analyzer: NASM x86-64 Linux listing") {
    const AsmMetadata m = analyze_assembly(kNasmLinux);
    CHECK(m.architecture == AsmArchitecture::X86_64);
    CHECK(m.syntax == AsmSyntax::Intel);
    CHECK(m.os == TargetOs::Linux);
    CHECK(m.calling_convention == CallingConvention::SysV);
    CHECK(contains(m.entry_points, "_start"));
    CHECK(contains(m.functions, "sum"));
    CHECK(contains(m.functions, "_start"));
    CHECK(!contains(m.functions, "values"));  // data label
    CHECK(!contains(m.functions, ".loop"));   // local label
    CHECK(m.external_calls.empty());
    CHECK(m.uses_syscalls);
    CHECK(m.uses_indexed_memory);
    CHECK(!m.uses_bitwise);  // `xor eax, eax` is only zeroing
    CHECK(!m.uses_simd);
}

TEST_CASE("asm analyzer: GAS AT&T listing with libc call") {
    const AsmMetadata m = analyze_assembly(kGasAtt);
    CHECK(m.architecture == AsmArchitecture::X86_64);
    CHECK(m.syntax == AsmSyntax::Att);
    CHECK(m.os == TargetOs::Linux);  // @function / @PLT are ELF conventions
    CHECK(contains(m.entry_points, "main"));
    CHECK(contains(m.external_calls, "puts"));
    CHECK(m.uses_stack_frame);
    CHECK(m.uses_bitwise);
    CHECK(!m.uses_syscalls);
}

TEST_CASE("asm analyzer: MASM listing targets Windows x64") {
    const AsmMetadata m = analyze_assembly(kMasmWindows);
    CHECK(m.architecture == AsmArchitecture::X86_64);
    CHECK(m.syntax == AsmSyntax::Intel);
    CHECK(m.os == TargetOs::Windows);
    CHECK(m.calling_convention == CallingConvention::Win64);
    CHECK(contains(m.functions, "main"));
    CHECK(contains(m.external_calls, "ExitProcess"));
}

TEST_CASE("asm analyzer: AArch64 Linux listing") {
    const ArchitectureScores s = score_architectures(kAarch64Linux);
    CHECK(s.aarch64 > s.x86_64);
    CHECK(s.aarch64 > s.arm32);
    const AsmMetadata m = analyze_assembly(kAarch64Linux);
    CHECK(m.architecture == AsmArchitecture::AArch64);
    CHECK(m.syntax == AsmSyntax::ArmGnu);
    CHECK(m.os == TargetOs::Linux);
    CHECK(m.calling_convention == CallingConvention::Aapcs64);
    CHECK(contains(m.functions, "sum"));
    CHECK(contains(m.external_calls, "printf"));
    CHECK(!contains(m.external_calls, "sum"));
    CHECK(m.uses_syscalls);
    CHECK(m.uses_bitwise);
    CHECK(m.uses_stack_frame);
}

TEST_CASE("asm analyzer: AArch64 macOS listing") {
    const AsmMetadata m = analyze_assembly(kAarch64Mac);
    CHECK(m.architecture == AsmArchitecture::AArch64);
    CHECK(m.os == TargetOs::MacOS);
    CHECK(contains(m.entry_points, "_main"));
    CHECK(m.uses_indexed_memory);
}

TEST_CASE("asm analyzer: ARM32 listing") {
    const AsmMetadata m = analyze_assembly(kArm32Linux);
    CHECK(m.architecture == AsmArchitecture::Arm32);
    CHECK(m.syntax == AsmSyntax::ArmGnu);
    CHECK(m.os == TargetOs::Linux);
    CHECK(m.calling_convention == CallingConvention::Aapcs32);
    CHECK(contains(m.entry_points, "checksum"));
    CHECK(m.uses_bitwise);
    CHECK(m.uses_syscalls);
}

TEST_CASE("asm analyzer: SIMD registers and unknown input") {
    CHECK(analyze_assembly("        addps   xmm0, xmm1\n        ret\n").uses_simd);
    CHECK(analyze_assembly("        fadd    v0.4s, v1.4s, v2.4s\n        ret\n").uses_simd);
    CHECK(detect_asm_architecture("") == AsmArchitecture::Unknown);
    CHECK(detect_asm_architecture("hello world\n") == AsmArchitecture::Unknown);
    CHECK(analyze_assembly("").calling_convention == CallingConvention::Unknown);
}

TEST_CASE("asm analyzer: comments and strings are ignored") {
    // Registers that only appear in comments or string literals must not count.
    const char* src = "; mov rax, rbx  push rbp\n        .ascii \"x0 x1 ldp stp\"\n        ldr x0, [x1]  // rax\n";
    const ArchitectureScores s = score_architectures(src);
    CHECK(s.x86_64 == 0);
    CHECK(s.aarch64 > 0);
}

TEST_CASE("default calling convention follows architecture and OS") {
    CHECK(default_calling_convention(AsmArchitecture::X86_64, TargetOs::Linux) == CallingConvention::SysV);
    CHECK(default_calling_convention(AsmArchitecture::X86_64, TargetOs::Unknown) == CallingConvention::SysV);
    CHECK(default_calling_convention(AsmArchitecture::X86_64, TargetOs::Windows) == CallingConvention::Win64);
    CHECK(default_calling_convention(AsmArchitecture::AArch64, TargetOs::MacOS) == CallingConvention::Aapcs64);
    CHECK(default_calling_convention(AsmArchitecture::Arm32, TargetOs::Linux) == CallingConvention::Aapcs32);
    CHECK(default_calling_convention(AsmArchitecture::Unknown, TargetOs::Linux) == CallingConvention::Unknown);
}
