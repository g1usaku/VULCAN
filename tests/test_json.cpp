#include "test_framework.hpp"
#include "vulcan/json.hpp"

namespace json = vulcan::json;

TEST_CASE("json::escape escapes quotes, backslashes and control characters") {
    CHECK(json::escape("a\"b\\c\n\t") == "a\\\"b\\\\c\\n\\t");
    CHECK(json::escape(std::string_view("\x01", 1)) == "\\u0001");
    CHECK(json::quote("x") == "\"x\"");
    CHECK(json::escape("héllo") == "héllo");
}

TEST_CASE("json::parse handles nested documents") {
    const auto doc = json::parse(R"({"a": [1, 2.5, true, null], "b": {"c": "d"}, "e": -3e2})");
    REQUIRE(doc.has_value());
    REQUIRE(doc->find("a") != nullptr);
    CHECK(doc->find("a")->items().size() == 4);
    CHECK(doc->find("a")->at(1)->as_number() == 2.5);
    CHECK(doc->find("a")->at(2)->as_bool());
    CHECK(doc->find("a")->at(3)->is_null());
    CHECK(doc->find("b")->find("c")->as_string() == "d");
    CHECK(doc->find("e")->as_number() == -300.0);
    CHECK(doc->find("missing") == nullptr);
}

TEST_CASE("json::parse decodes escapes including surrogate pairs") {
    const auto doc = json::parse(R"("line\nquote\" \u00e9 \ud83d\ude00")");
    REQUIRE(doc.has_value());
    CHECK(doc->as_string() == "line\nquote\" \xC3\xA9 \xF0\x9F\x98\x80");
}

TEST_CASE("json::parse rejects malformed input") {
    CHECK(!json::parse("").has_value());
    CHECK(!json::parse("{").has_value());
    CHECK(!json::parse("{\"a\":1,}").has_value());
    CHECK(!json::parse("[1 2]").has_value());
    CHECK(!json::parse("\"unterminated").has_value());
    CHECK(!json::parse("true false").has_value());
    CHECK(!json::parse(std::string(1000, '[') + std::string(1000, ']')).has_value());  // depth limit
}

TEST_CASE("json round-trips escaped text") {
    const std::string original = "int main() {\n\tstd::cout << \"\\n\";\n}";
    const auto doc = json::parse(json::quote(original));
    REQUIRE(doc.has_value());
    CHECK(doc->as_string() == original);
}
