// Smoke tests: the shipped examples are detected and analysed as documented.
#include "test_framework.hpp"
#include "vulcan/language_detector.hpp"
#include "vulcan/prompt_builder.hpp"
#include "vulcan/test_cases.hpp"

#include <algorithm>
#include <filesystem>
#include <fstream>
#include <sstream>

#ifndef VULCAN_EXAMPLES_DIR
#error "VULCAN_EXAMPLES_DIR must point at the examples/ directory"
#endif

using namespace vulcan;

namespace {

std::string read_example(std::string_view name) {
    const std::filesystem::path path = std::filesystem::path(VULCAN_EXAMPLES_DIR) / name;
    std::ifstream in(path, std::ios::binary);
    std::ostringstream buffer;
    buffer << in.rdbuf();
    return buffer.str();
}

bool has(const std::vector<Construct>& list, Construct c) {
    return std::find(list.begin(), list.end(), c) != list.end();
}

bool has(const std::vector<std::string>& list, std::string_view s) {
    return std::find(list.begin(), list.end(), s) != list.end();
}

}  // namespace

TEST_CASE("examples: sample.py is Python with edge-case hints") {
    const std::string src = read_example("sample.py");
    REQUIRE(!src.empty());
    CHECK(detect_by_content(src) == SourceLanguage::Python);
    const SourceMetadata meta = analyze_source(SourceLanguage::Python, src);
    for (const Construct c : {Construct::FloorDivision, Construct::Modulo, Construct::NegativeIndexing,
                              Construct::Slicing, Construct::Comprehension, Construct::Generator,
                              Construct::Dictionary, Construct::Set, Construct::Sorting, Construct::NilHandling}) {
        CHECK(has(meta.constructs, c));
    }
}

TEST_CASE("examples: sample.rb is Ruby with block and collection hints") {
    const std::string src = read_example("sample.rb");
    REQUIRE(!src.empty());
    CHECK(detect_by_content(src) == SourceLanguage::Ruby);
    const SourceMetadata meta = analyze_source(SourceLanguage::Ruby, src);
    for (const Construct c : {Construct::Blocks, Construct::EachIterator, Construct::MapSelect,
                              Construct::InjectReduce, Construct::Symbols, Construct::Dictionary,
                              Construct::Classes, Construct::Mixins, Construct::FloorDivision,
                              Construct::Generator, Construct::NilHandling}) {
        CHECK(has(meta.constructs, c));
    }
}

TEST_CASE("examples: sample.asm is x86-64 NASM for Linux") {
    const std::string src = read_example("sample.asm");
    REQUIRE(!src.empty());
    CHECK(detect_language("sample.asm", src) == SourceLanguage::Assembly);
    CHECK(detect_by_content(src) == SourceLanguage::Assembly);
    const AsmMetadata m = analyze_source(SourceLanguage::Assembly, src).assembly;
    CHECK(m.architecture == AsmArchitecture::X86_64);
    CHECK(m.syntax == AsmSyntax::Intel);
    CHECK(m.os == TargetOs::Linux);
    CHECK(m.calling_convention == CallingConvention::SysV);
    for (std::string_view f : {"sum_array", "max_array", "popcount_all", "checksum", "records_total", "print_hex"}) {
        CHECK(has(m.functions, f));
    }
    CHECK(!has(m.functions, "values"));
    CHECK(m.uses_bitwise);
    CHECK(m.uses_indexed_memory);
    CHECK(m.uses_syscalls);
}

TEST_CASE("examples: sample_arm64.s is AArch64 for Linux") {
    const std::string src = read_example("sample_arm64.s");
    REQUIRE(!src.empty());
    CHECK(detect_language("sample_arm64.s", src) == SourceLanguage::Assembly);
    CHECK(detect_by_content(src) == SourceLanguage::Assembly);
    const SourceMetadata meta = analyze_source(SourceLanguage::Assembly, src);
    const AsmMetadata& m = meta.assembly;
    CHECK(m.architecture == AsmArchitecture::AArch64);
    CHECK(m.syntax == AsmSyntax::ArmGnu);
    CHECK(m.os == TargetOs::Linux);
    CHECK(m.calling_convention == CallingConvention::Aapcs64);
    for (std::string_view f : {"sum_array", "max_array", "gcd", "checksum", "records_total", "bit_stats"}) {
        CHECK(has(m.functions, f));
    }
    CHECK(m.uses_bitwise);
    CHECK(m.uses_indexed_memory);
    const Prompt prompt = build_transpile_prompt(SourceLanguage::Assembly, src, meta);
    CHECK(prompt.system.find("AArch64 (ARM64) specifics") != std::string::npos);
    CHECK(prompt.user.find("arch=\"arm64\"") != std::string::npos);
}

TEST_CASE("examples: stats test inputs load from JSON and from a directory") {
    const auto json = vulcan::load_test_cases(std::string(VULCAN_EXAMPLES_DIR) + "/stats_tests.json");
    REQUIRE(json.ok());
    CHECK(json.cases.size() == 5);
    const auto dir = vulcan::load_test_cases(std::string(VULCAN_EXAMPLES_DIR) + "/tests/stats");
    REQUIRE(dir.ok());
    REQUIRE(dir.cases.size() == 2);
    CHECK(dir.cases[0].name == "empty");
    CHECK(dir.cases[0].expected_exit_code == std::optional<int>(1));
    CHECK(detect_language("stats.py", read_example("stats.py")) == SourceLanguage::Python);
}
