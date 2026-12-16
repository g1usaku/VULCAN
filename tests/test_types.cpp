#include "test_framework.hpp"
#include "vulcan/types.hpp"

using vulcan::SourceLanguage;

TEST_CASE("parse_language accepts CLI names and aliases") {
    CHECK(vulcan::parse_language("auto") == SourceLanguage::Auto);
    CHECK(vulcan::parse_language("Python") == SourceLanguage::Python);
    CHECK(vulcan::parse_language("py") == SourceLanguage::Python);
    CHECK(vulcan::parse_language("ruby") == SourceLanguage::Ruby);
    CHECK(vulcan::parse_language("rb") == SourceLanguage::Ruby);
    CHECK(vulcan::parse_language("ASM") == SourceLanguage::Assembly);
    CHECK(vulcan::parse_language("x86-64") == SourceLanguage::Assembly);
    CHECK(!vulcan::parse_language("cobol").has_value());
}

TEST_CASE("language names round-trip through the CLI name") {
    for (auto lang : {SourceLanguage::Python, SourceLanguage::Ruby, SourceLanguage::Assembly, SourceLanguage::Auto}) {
        CHECK(vulcan::parse_language(vulcan::to_cli_name(lang)) == lang);
    }
    CHECK(vulcan::to_display_name(SourceLanguage::Assembly) == "Assembly");
}

TEST_CASE("parse_language maps architecture names to Assembly") {
    CHECK(vulcan::parse_language("arm64") == SourceLanguage::Assembly);
    CHECK(vulcan::parse_language("AArch64") == SourceLanguage::Assembly);
    CHECK(vulcan::parse_language("arm32") == SourceLanguage::Assembly);
    CHECK(vulcan::parse_language("amd64") == SourceLanguage::Assembly);
}

TEST_CASE("parse_asm_architecture accepts aliases and round-trips CLI names") {
    using vulcan::AsmArchitecture;
    CHECK(vulcan::parse_asm_architecture("x86_64") == AsmArchitecture::X86_64);
    CHECK(vulcan::parse_asm_architecture("X64") == AsmArchitecture::X86_64);
    CHECK(vulcan::parse_asm_architecture("aarch64") == AsmArchitecture::AArch64);
    CHECK(vulcan::parse_asm_architecture("ARMv7") == AsmArchitecture::Arm32);
    CHECK(vulcan::parse_asm_architecture("thumb") == AsmArchitecture::Arm32);
    CHECK(vulcan::parse_asm_architecture("auto") == AsmArchitecture::Unknown);
    CHECK(!vulcan::parse_asm_architecture("mips").has_value());
    for (auto arch : {AsmArchitecture::X86_64, AsmArchitecture::AArch64, AsmArchitecture::Arm32,
                      AsmArchitecture::Unknown}) {
        CHECK(vulcan::parse_asm_architecture(vulcan::to_cli_name(arch)) == arch);
    }
}

TEST_CASE("construct ids are snake_case and distinct") {
    using vulcan::Construct;
    CHECK(vulcan::to_id(Construct::FloorDivision) == "floor_division");
    CHECK(vulcan::to_id(Construct::InjectReduce) == "inject_reduce");
    CHECK(vulcan::to_id(Construct::NilHandling) == "nil_handling");
    CHECK(vulcan::to_id(Construct::Blocks) != vulcan::to_id(Construct::Lambdas));
}

TEST_CASE("DiffStatus has a display name for every value") {
    using vulcan::DiffStatus;
    CHECK(vulcan::to_display_name(DiffStatus::Passed) == "passed");
    CHECK(vulcan::to_display_name(DiffStatus::SkippedRuntimeMissing) == "skipped (runtime missing)");
    for (auto s : {DiffStatus::NotRun, DiffStatus::Mismatch, DiffStatus::BuildFailed, DiffStatus::Error}) {
        CHECK(!vulcan::to_display_name(s).empty());
    }
    vulcan::DiffReport report;
    CHECK(!report.passed());
    report.status = DiffStatus::Passed;
    CHECK(report.passed());
}
