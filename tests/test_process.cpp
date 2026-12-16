#include "test_framework.hpp"
#include "vulcan/process.hpp"

#include <filesystem>

TEST_CASE("quote_windows_argument follows CommandLineToArgvW rules") {
    CHECK(vulcan::quote_windows_argument("simple") == "simple");
    CHECK(vulcan::quote_windows_argument("") == "\"\"");
    CHECK(vulcan::quote_windows_argument("with space") == "\"with space\"");
    CHECK(vulcan::quote_windows_argument("a\"b") == "\"a\\\"b\"");
    CHECK(vulcan::quote_windows_argument("C:\\dir with space\\") == "\"C:\\dir with space\\\\\"");
    CHECK(vulcan::quote_windows_argument("x & del y") == "\"x & del y\"");
}

TEST_CASE("find_executable rejects unknown programs") {
    CHECK(!vulcan::find_executable("definitely-not-a-real-program-vulcan").has_value());
    CHECK(!vulcan::find_executable("").has_value());
}

#ifndef _WIN32
TEST_CASE("run_process passes arguments verbatim without a shell") {
    const auto echo = vulcan::find_executable("echo");
    REQUIRE(echo.has_value());
    const auto r = vulcan::run_process({echo->string(), "a; rm -rf /tmp/x", "$(id)", "`whoami`"},
                                       std::filesystem::temp_directory_path(), std::chrono::seconds{10});
    CHECK(r.launched);
    CHECK(r.exit_code == 0);
    CHECK(r.output == "a; rm -rf /tmp/x $(id) `whoami`\n");
}

TEST_CASE("run_process reports exit codes and timeouts") {
    const auto f = vulcan::find_executable("false");
    REQUIRE(f.has_value());
    CHECK(vulcan::run_process({f->string()}, {}, std::chrono::seconds{10}).exit_code == 1);

    const auto sleep = vulcan::find_executable("sleep");
    REQUIRE(sleep.has_value());
    const auto r = vulcan::run_process({sleep->string(), "30"}, {}, std::chrono::seconds{1});
    CHECK(r.timed_out);
}
#endif
