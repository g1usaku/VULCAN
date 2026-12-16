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
