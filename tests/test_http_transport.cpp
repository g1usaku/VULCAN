#include "test_framework.hpp"
#include "vulcan/http_transport.hpp"

TEST_CASE("is_allowed_url permits https and local http only") {
    CHECK(vulcan::is_allowed_url("https://api.anthropic.com/v1/messages"));
    CHECK(vulcan::is_allowed_url("HTTPS://example.com/v1/chat/completions"));
    CHECK(vulcan::is_allowed_url("http://localhost:11434/v1/chat/completions"));
    CHECK(vulcan::is_allowed_url("http://127.0.0.1/v1"));
    CHECK(!vulcan::is_allowed_url("http://example.com/v1"));
    CHECK(!vulcan::is_allowed_url("http://localhost.evil.com/v1"));
    CHECK(!vulcan::is_allowed_url("http://localhost@evil.com/"));
    CHECK(!vulcan::is_allowed_url("file:///etc/passwd"));
    CHECK(!vulcan::is_allowed_url("https://"));
    CHECK(!vulcan::is_allowed_url("https://a.com/\r\nX: y"));
}

TEST_CASE("is_safe_header_value rejects CR, LF and NUL") {
    CHECK(vulcan::is_safe_header_value("sk-abc123"));
    CHECK(!vulcan::is_safe_header_value("abc\r\nInjected: 1"));
    CHECK(!vulcan::is_safe_header_value(std::string_view("a\0b", 3)));
}

TEST_CASE("parse_retry_after handles delta seconds") {
    CHECK(vulcan::parse_retry_after(" 12\r\n") == 12);
    CHECK(vulcan::parse_retry_after("0") == 0);
    CHECK(!vulcan::parse_retry_after("Wed, 21 Oct 2015 07:28:00 GMT").has_value());
    CHECK(!vulcan::parse_retry_after("").has_value());
}
