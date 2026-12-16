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
    CHECK(vulcan::to_display_name(SourceLanguage::Assembly) == "x86-64 Assembly");
}
