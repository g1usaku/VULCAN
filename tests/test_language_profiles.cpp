#include "test_framework.hpp"
#include "vulcan/language_profiles.hpp"

using namespace vulcan;

namespace {

bool contains(std::string_view haystack, std::string_view needle) {
    return haystack.find(needle) != std::string_view::npos;
}

constexpr Construct kAllConstructs[] = {
    Construct::FloorDivision, Construct::Modulo,      Construct::NegativeIndexing, Construct::Slicing,
    Construct::Comprehension, Construct::Generator,   Construct::Dictionary,       Construct::Set,
    Construct::StringOps,     Construct::Sorting,     Construct::Exceptions,       Construct::Classes,
    Construct::LargeIntegers, Construct::Lambdas,     Construct::Blocks,           Construct::EachIterator,
    Construct::MapSelect,     Construct::InjectReduce, Construct::Symbols,         Construct::Ranges,
    Construct::Accessors,     Construct::Mixins,      Construct::NilHandling};

}  // namespace

TEST_CASE("python profile covers static typing, containers and edge cases") {
    const LanguageProfile p = python_profile();
    CHECK(contains(p.title, "Python -> C++20"));
    for (std::string_view needle : {"Static type inference", "std::vector", "std::unordered_map", "std::unordered_set",
                                    "insertion order", "floor toward negative infinity", "Negative indexing",
                                    "Slicing never fails", "Empty inputs", "split()", "std::stable_sort",
                                    "std::optional"}) {
        CHECK(contains(p.guidance, needle));
    }
    CHECK(contains(p.example.source, "//"));
    CHECK(contains(p.example.cpp, "floor_div"));
    CHECK(contains(p.example.cpp, "values.back()"));
}

TEST_CASE("ruby profile covers blocks, iterators, hashes, symbols and classes") {
    const LanguageProfile p = ruby_profile();
    CHECK(contains(p.title, "Ruby -> C++20"));
    for (std::string_view needle : {"each", "map", "select", "inject", "reduce", "Hash", "Symbols", "enum class",
                                    "attr_reader", "initialize", "RAII", "std::accumulate", "insertion order",
                                    "floor toward negative infinity"}) {
        CHECK(contains(p.guidance, needle));
    }
    CHECK(contains(p.example.source, "inject"));
    CHECK(contains(p.example.cpp, "std::accumulate"));
}

TEST_CASE("assembly profiles specialise per architecture") {
    const LanguageProfile x86 = assembly_profile(AsmArchitecture::X86_64);
    const LanguageProfile a64 = assembly_profile(AsmArchitecture::AArch64);
    const LanguageProfile a32 = assembly_profile(AsmArchitecture::Arm32);
    for (const auto& p : {x86, a64, a32}) {
        for (std::string_view needle : {"calling convention", "Control flow", "Memory", "Bitwise", "std::span",
                                        "trailing comment", "goto"}) {
            CHECK(contains(p.guidance, needle));
        }
    }
    CHECK(contains(x86.specialization, "x86-64"));
    CHECK(contains(x86.specialization, "rax"));
    CHECK(contains(a64.specialization, "AArch64"));
    CHECK(contains(a64.specialization, "x0-x7"));
    CHECK(contains(a64.specialization, "post-index"));
    CHECK(contains(a32.specialization, "ARM32"));
    CHECK(contains(a32.specialization, "r0-r3"));
    CHECK(contains(a32.specialization, "Conditional execution"));
    CHECK(contains(x86.example.cpp, "// rax"));
    CHECK(contains(a64.example.cpp, "// x3"));
    CHECK(contains(a32.example.cpp, "// r2"));
    CHECK(!assembly_profile(AsmArchitecture::Unknown).guidance.empty());
}

TEST_CASE("select_profile follows language and detected architecture") {
    SourceMetadata meta;
    meta.assembly.architecture = AsmArchitecture::AArch64;
    CHECK(select_profile(SourceLanguage::Assembly, meta).specialization == assembly_profile(AsmArchitecture::AArch64).specialization);
    CHECK(select_profile(SourceLanguage::Python, meta).guidance == python_profile().guidance);
    CHECK(select_profile(SourceLanguage::Ruby, {}).guidance == ruby_profile().guidance);
    CHECK(select_profile(SourceLanguage::Auto, {}).guidance.empty());
}

TEST_CASE("every construct has a note in at least one language") {
    for (const Construct c : kAllConstructs) {
        CHECK(!python_construct_note(c).empty() || !ruby_construct_note(c).empty());
    }
    CHECK(construct_note(SourceLanguage::Python, Construct::Comprehension) == python_construct_note(Construct::Comprehension));
    CHECK(construct_note(SourceLanguage::Ruby, Construct::Blocks) == ruby_construct_note(Construct::Blocks));
    CHECK(construct_note(SourceLanguage::Assembly, Construct::Blocks).empty());
}

TEST_CASE("syntax, OS and calling convention notes") {
    CHECK(contains(syntax_note(AsmSyntax::Att), "reversed"));
    CHECK(contains(syntax_note(AsmSyntax::ArmGnu), "#"));
    CHECK(contains(os_note(TargetOs::Linux, AsmArchitecture::AArch64), "x8"));
    CHECK(contains(os_note(TargetOs::Linux, AsmArchitecture::X86_64), "60 = exit"));
    CHECK(contains(os_note(TargetOs::Linux, AsmArchitecture::Arm32), "r7"));
    CHECK(contains(os_note(TargetOs::MacOS, AsmArchitecture::AArch64), "x16"));
    CHECK(contains(os_note(TargetOs::Windows, AsmArchitecture::X86_64), "ExitProcess"));
    CHECK(contains(calling_convention_note(CallingConvention::SysV), "rdi, rsi"));
    CHECK(contains(calling_convention_note(CallingConvention::Win64), "rcx, rdx"));
    CHECK(syntax_note(AsmSyntax::Unknown).empty());
    CHECK(calling_convention_note(CallingConvention::Unknown).empty());
}

TEST_CASE("describe_source and structural hints") {
    SourceMetadata meta;
    CHECK(describe_source(SourceLanguage::Python, meta) == "Python");
    CHECK(describe_source(SourceLanguage::Assembly, meta) == "Assembly");
    meta.assembly.architecture = AsmArchitecture::Arm32;
    CHECK(describe_source(SourceLanguage::Assembly, meta) == "ARM32 (A32/Thumb) Assembly");

    meta.assembly.syntax = AsmSyntax::ArmGnu;
    meta.assembly.os = TargetOs::Linux;
    meta.assembly.calling_convention = CallingConvention::Aapcs32;
    meta.assembly.functions = {"checksum", "main"};
    meta.assembly.external_calls = {"printf"};
    meta.assembly.uses_bitwise = true;
    const std::string hints = render_structural_hints(SourceLanguage::Assembly, meta);
    CHECK(contains(hints, "Architecture: ARM32"));
    CHECK(contains(hints, "Functions to recover (one C++ function each): checksum, main"));
    CHECK(contains(hints, "printf"));
    CHECK(contains(hints, "AAPCS calling convention"));
    CHECK(contains(hints, "r7"));
    CHECK(contains(hints, "bitwise"));
    CHECK(!contains(hints, "SIMD"));

    SourceMetadata py;
    py.constructs = {Construct::FloorDivision, Construct::Blocks};
    const std::string py_hints = render_structural_hints(SourceLanguage::Python, py);
    CHECK(contains(py_hints, "[floor_division]"));
    CHECK(!contains(py_hints, "[blocks]"));  // no Python note for Ruby-only constructs
    CHECK(render_structural_hints(SourceLanguage::Ruby, {}).empty());
}
