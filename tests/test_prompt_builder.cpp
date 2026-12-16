#include "test_framework.hpp"
#include "vulcan/prompt_builder.hpp"
#include "vulcan/language_detector.hpp"

using vulcan::SourceLanguage;

namespace {
bool contains(std::string_view haystack, std::string_view needle) {
    return haystack.find(needle) != std::string_view::npos;
}
}  // namespace

TEST_CASE("system prompts share strict rules and add language guidance") {
    const auto py = vulcan::build_system_prompt(SourceLanguage::Python);
    const auto rb = vulcan::build_system_prompt(SourceLanguage::Ruby);
    const auto as = vulcan::build_system_prompt(SourceLanguage::Assembly);
    for (const auto& p : {py, rb, as}) {
        CHECK(contains(p, "```cpp"));
        CHECK(contains(p, "RAII"));
        CHECK(contains(p, "C++20"));
    }
    CHECK(contains(py, "Python -> C++20"));
    CHECK(contains(rb, "Ruby -> C++20"));
    CHECK(contains(as, "calling convention"));
}

TEST_CASE("transpile prompt embeds the source") {
    const auto prompt = vulcan::build_transpile_prompt(SourceLanguage::Ruby, "puts 1");
    CHECK(contains(prompt.user, "<source language=\"ruby\">\nputs 1\n</source>"));
}

TEST_CASE("repair prompt includes failing code and diagnostics") {
    const auto prompt = vulcan::build_repair_prompt(SourceLanguage::Python, "print(1)", "int main() { x }",
                                                    "g++", "error: 'x' was not declared");
    CHECK(contains(prompt.system, "repairing"));
    CHECK(contains(prompt.user, "<failed_cpp>\nint main() { x }\n</failed_cpp>"));
    CHECK(contains(prompt.user, "error: 'x' was not declared"));
    CHECK(contains(prompt.user, "`g++`"));
}

TEST_CASE("truncate_diagnostics keeps head and tail within the limit") {
    const std::string longtext = std::string(5000, 'a') + std::string(5000, 'z');
    const auto out = vulcan::truncate_diagnostics(longtext, 1000);
    CHECK(out.size() <= 1000);
    CHECK(out.front() == 'a');
    CHECK(out.back() == 'z');
    CHECK(contains(out, "truncated"));
    CHECK(vulcan::truncate_diagnostics("short", 1000) == "short");
}

TEST_CASE("extract_cpp_code prefers cpp-tagged fences") {
    CHECK(vulcan::extract_cpp_code("Here:\n```text\nnope\n```\n```cpp\nint main() {}\n```\nDone") ==
          "int main() {}\n");
    CHECK(vulcan::extract_cpp_code("```\nint x;\n```") == "int x;\n");
    CHECK(vulcan::extract_cpp_code("  int main() {}  \n") == "int main() {}\n");
    CHECK(vulcan::extract_cpp_code("   ").empty());
}

TEST_CASE("system prompt embeds the language profile and a worked example") {
    const auto py = vulcan::build_system_prompt(SourceLanguage::Python);
    CHECK(contains(py, "Python -> C++20 profile"));
    CHECK(contains(py, "<example_source>"));
    CHECK(contains(py, "<example_cpp>"));
    CHECK(contains(py, "floor_div"));
    const auto rb = vulcan::build_system_prompt(SourceLanguage::Ruby);
    CHECK(contains(rb, "inject"));
    CHECK(!contains(rb, "Python -> C++20 profile"));
}

TEST_CASE("assembly system prompt adapts to the detected architecture") {
    vulcan::SourceMetadata arm;
    arm.assembly.architecture = vulcan::AsmArchitecture::AArch64;
    vulcan::SourceMetadata x86;
    x86.assembly.architecture = vulcan::AsmArchitecture::X86_64;
    const auto arm_prompt = vulcan::build_system_prompt(SourceLanguage::Assembly, arm);
    const auto x86_prompt = vulcan::build_system_prompt(SourceLanguage::Assembly, x86);
    CHECK(contains(arm_prompt, "AArch64 (ARM64) specifics"));
    CHECK(!contains(arm_prompt, "x86-64 specifics"));
    CHECK(contains(x86_prompt, "x86-64 specifics"));
    CHECK(!contains(x86_prompt, "AArch64 (ARM64) specifics"));
}

TEST_CASE("transpile prompt carries structural hints for ARM input") {
    constexpr const char* src = "        .text\n        .global _start\n_start: mov x0, #1\n"
                                "        eor x1, x1, x0, lsl #3\n        mov x8, #93\n        svc #0\n";
    const auto meta = vulcan::analyze_source(SourceLanguage::Assembly, src);
    const auto prompt = vulcan::build_transpile_prompt(SourceLanguage::Assembly, src, meta);
    CHECK(contains(prompt.user, "Translate the following AArch64 (ARM64) Assembly program"));
    CHECK(contains(prompt.user, "<structural_hints>"));
    CHECK(contains(prompt.user, "Architecture: AArch64"));
    CHECK(contains(prompt.user, "AAPCS64"));
    CHECK(contains(prompt.user, "Target OS: Linux"));
    CHECK(contains(prompt.user, "_start"));
    CHECK(contains(prompt.user, "<source language=\"asm\" arch=\"arm64\">"));
    CHECK(contains(prompt.system, "AArch64 (ARM64) specifics"));
    // Hints come before the source so the model reads them first.
    CHECK(prompt.user.find("<structural_hints>") < prompt.user.find("<source "));
}

TEST_CASE("transpile prompt lists Python construct reminders") {
    constexpr const char* src = "xs = [3, -1]\nprint(xs[-1] // 2)\n";
    const auto meta = vulcan::analyze_source(SourceLanguage::Python, src);
    const auto prompt = vulcan::build_transpile_prompt(SourceLanguage::Python, src, meta);
    CHECK(contains(prompt.user, "[floor_division]"));
    CHECK(contains(prompt.user, "[negative_indexing]"));
    CHECK(contains(prompt.user, "<source language=\"python\">"));
}

TEST_CASE("repair prompt keeps the hints and the architecture") {
    vulcan::SourceMetadata meta;
    meta.assembly.architecture = vulcan::AsmArchitecture::Arm32;
    meta.assembly.calling_convention = vulcan::CallingConvention::Aapcs32;
    const auto prompt = vulcan::build_repair_prompt(SourceLanguage::Assembly, "bx lr", "int main() { x }", "g++",
                                                    "error: x", meta);
    CHECK(contains(prompt.system, "ARM32 (A32 / Thumb-2) specifics"));
    CHECK(contains(prompt.system, "repairing"));
    CHECK(contains(prompt.user, "ARM32 (A32/Thumb) Assembly program failed to compile"));
    CHECK(contains(prompt.user, "<original_source language=\"asm\" arch=\"arm32\">\nbx lr\n</original_source>"));
    CHECK(contains(prompt.user, "AAPCS calling convention"));
}

TEST_CASE("prompts without metadata stay hint-free") {
    const auto prompt = vulcan::build_transpile_prompt(SourceLanguage::Python, "print(1)");
    CHECK(!contains(prompt.user, "<structural_hints>"));
}

TEST_CASE("test generation prompt asks for 3-5 deterministic JSON cases with edge cases") {
    const auto prompt = vulcan::build_test_generation_prompt(vulcan::SourceLanguage::Python, "print(input())\n");
    CHECK(prompt.system.find("between 3 and 5") != std::string::npos);
    CHECK(prompt.system.find("empty input") != std::string::npos);
    CHECK(prompt.system.find("negative numbers") != std::string::npos);
    CHECK(prompt.system.find("deterministic") != std::string::npos);
    CHECK(prompt.system.find("```json") != std::string::npos);
    CHECK(prompt.user.find("print(input())") != std::string::npos);
    CHECK(prompt.user.find("language=\"python\"") != std::string::npos);
}

TEST_CASE("behavioural repair prompt quotes input, expected and actual output") {
    vulcan::TestCaseOutcome failure;
    failure.name = "negative odd";
    failure.stdin_data = "-7\n";
    failure.args = {"--flag"};
    failure.expected_stdout = "-4\n";
    failure.actual_stdout = "-3\n";
    failure.expected_exit_code = 0;
    failure.actual_exit_code = 0;
    failure.detail = "line 1: expected \"-4\", got \"-3\"";
    std::vector<vulcan::TestCaseOutcome> failures(5, failure);
    const auto prompt = vulcan::build_behavior_repair_prompt(vulcan::SourceLanguage::Python, "print(int(input())//2)\n",
                                                             "int main() {}\n", failures, "python3");
    CHECK(prompt.system.find("behaves differently") != std::string::npos);
    CHECK(prompt.user.find("`python3`") != std::string::npos);
    CHECK(prompt.user.find("<current_cpp>\nint main() {}\n</current_cpp>") != std::string::npos);
    CHECK(prompt.user.find("<stdin>\n-7\n</stdin>") != std::string::npos);
    CHECK(prompt.user.find("<expected_stdout>\n-4\n</expected_stdout>") != std::string::npos);
    CHECK(prompt.user.find("<actual_cpp_stdout>\n-3\n</actual_cpp_stdout>") != std::string::npos);
    CHECK(prompt.user.find("<args>\"--flag\"</args>") != std::string::npos);
    CHECK(prompt.user.find("2 more failing case(s) not shown") != std::string::npos);
    CHECK(prompt.user.find("```cpp") != std::string::npos);
}

TEST_CASE("extract_json_block prefers json fences and falls back to bare JSON") {
    CHECK(vulcan::extract_json_block("x\n```json\n[1]\n```\n") == "[1]");
    CHECK(vulcan::extract_json_block("```\n{\"a\":1}\n```") == "{\"a\":1}");
    CHECK(vulcan::extract_json_block("Here: {\"test_cases\": []} done") == "{\"test_cases\": []}");
}
