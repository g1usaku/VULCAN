#include "test_framework.hpp"
#include "vulcan/prompt_builder.hpp"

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
