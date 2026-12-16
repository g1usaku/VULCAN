#include "test_framework.hpp"
#include "vulcan/language_detector.hpp"

using vulcan::SourceLanguage;

TEST_CASE("detect_by_extension maps known extensions") {
    CHECK(vulcan::detect_by_extension("a/b/script.py") == SourceLanguage::Python);
    CHECK(vulcan::detect_by_extension("tool.RB") == SourceLanguage::Ruby);
    CHECK(vulcan::detect_by_extension("boot.asm") == SourceLanguage::Assembly);
    CHECK(vulcan::detect_by_extension("start.s") == SourceLanguage::Assembly);
    CHECK(vulcan::detect_by_extension("start.S") == SourceLanguage::Assembly);
    CHECK(vulcan::detect_by_extension("notes.txt") == SourceLanguage::Auto);
    CHECK(vulcan::detect_by_extension("") == SourceLanguage::Auto);
}

TEST_CASE("detect_by_content recognises Python") {
    constexpr const char* src = "import sys\n\ndef main():\n    print(f\"hi {sys.argv}\")\n\n"
                                "if __name__ == \"__main__\":\n    main()\n";
    CHECK(vulcan::detect_by_content(src) == SourceLanguage::Python);
}

TEST_CASE("detect_by_content recognises Ruby") {
    constexpr const char* src = "require 'set'\n\ndef greet(name)\n  puts \"Hello, #{name}\"\nend\n\n"
                                "[1, 2].each do |n|\n  greet(n)\nend\n";
    CHECK(vulcan::detect_by_content(src) == SourceLanguage::Ruby);
}

TEST_CASE("detect_by_content recognises NASM and GAS assembly") {
    constexpr const char* nasm = "section .text\nglobal _start\n_start:\n    mov rax, 60\n    xor rdi, rdi\n"
                                 "    syscall\n";
    CHECK(vulcan::detect_by_content(nasm) == SourceLanguage::Assembly);
    constexpr const char* gas = ".globl main\nmain:\n    pushq %rbp\n    movq %rsp, %rbp\n    ret\n";
    CHECK(vulcan::detect_by_content(gas) == SourceLanguage::Assembly);
}

TEST_CASE("detect_by_content returns Auto for weak evidence") {
    CHECK(vulcan::detect_by_content("") == SourceLanguage::Auto);
    CHECK(vulcan::detect_by_content("hello world\n") == SourceLanguage::Auto);
}

TEST_CASE("detect_language prefers the extension over content") {
    CHECK(vulcan::detect_language("x.rb", "def f():\n    print(1)\n") == SourceLanguage::Ruby);
    CHECK(vulcan::detect_language("noext", "def f():\n    print(1)\n") == SourceLanguage::Python);
}

TEST_CASE("detect_by_content recognises AArch64 and ARM32 assembly") {
    constexpr const char* a64 = "        .text\n        .global _start\n_start:\n        mov     x0, #1\n"
                                "        ldr     x1, [sp, #8]\n        b.ne    _start\n        svc     #0\n";
    CHECK(vulcan::detect_by_content(a64) == SourceLanguage::Assembly);
    constexpr const char* a32 = "@ arm32\n        .syntax unified\n        push    {r4, lr}\n"
                                "        ldr     r0, [r1, #4]\n        bx      lr\n";
    CHECK(vulcan::detect_by_content(a32) == SourceLanguage::Assembly);
}

TEST_CASE("assembly mnemonics do not hijack Python or Ruby assignments") {
    CHECK(vulcan::detect_by_content("b = 1\nstr = \"x\"\nprint(b, str)\nif b:\n    print(1)\n") ==
          SourceLanguage::Python);
}

TEST_CASE("analyze_source attaches assembly metadata and construct hints") {
    using namespace vulcan;
    const SourceMetadata asm_meta = analyze_source(
        SourceLanguage::Assembly, "        ldp     x29, x30, [sp], #16\n        cbz     x0, 1f\n        ret\n");
    CHECK(asm_meta.assembly.architecture == AsmArchitecture::AArch64);
    CHECK(asm_meta.assembly.calling_convention == CallingConvention::Aapcs64);
    CHECK(asm_meta.constructs.empty());

    const SourceMetadata py = analyze_source(SourceLanguage::Python, "print(-7 // 2)\n");
    CHECK(py.assembly.architecture == AsmArchitecture::Unknown);
    CHECK(!py.constructs.empty());
}

TEST_CASE("analyze_source overrides win and keep dependent fields consistent") {
    using namespace vulcan;
    SourceMetadata overrides;
    overrides.assembly.architecture = AsmArchitecture::AArch64;
    const SourceMetadata forced =
        analyze_source(SourceLanguage::Assembly, "        mov rax, 60\n        syscall\n", overrides);
    CHECK(forced.assembly.architecture == AsmArchitecture::AArch64);
    CHECK(forced.assembly.syntax == AsmSyntax::ArmGnu);
    CHECK(forced.assembly.calling_convention == CallingConvention::Aapcs64);

    SourceMetadata windows;
    windows.assembly.os = TargetOs::Windows;
    const SourceMetadata win =
        analyze_source(SourceLanguage::Assembly, "        mov rax, rcx\n        ret\n", windows);
    CHECK(win.assembly.architecture == AsmArchitecture::X86_64);
    CHECK(win.assembly.calling_convention == CallingConvention::Win64);

    SourceMetadata extra;
    extra.constructs = {Construct::Sorting, Construct::FloorDivision};
    const SourceMetadata merged = analyze_source(SourceLanguage::Python, "x = 7 // 2\n", extra);
    CHECK(merged.constructs.size() == 2);
    CHECK(merged.constructs.front() == Construct::FloorDivision);
}
