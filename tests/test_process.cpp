#include "test_framework.hpp"
#include "vulcan/process.hpp"

#include <atomic>
#include <chrono>
#include <filesystem>
#include <fstream>
#include <thread>
#include <vector>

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

TEST_CASE("run_process is safe to call from several threads at once") {
    // Batch mode (--jobs) spawns compilers and binaries concurrently. A pipe
    // leaked into a sibling's long-running child would delay EOF until that
    // child exits, so short runs must stay fast while slow ones are running.
    const auto echo = vulcan::find_executable("echo");
    const auto sleep = vulcan::find_executable("sleep");
    REQUIRE(echo.has_value());
    REQUIRE(sleep.has_value());

    std::atomic<bool> stop{false};
    std::vector<std::thread> sleepers;
    for (int t = 0; t < 12; ++t) {
        sleepers.emplace_back([&] {
            while (!stop) (void)vulcan::run_process({sleep->string(), "1"}, {}, std::chrono::seconds{10});
        });
    }

    std::atomic<int> wrong{0};
    std::atomic<int> slow{0};
    std::vector<std::thread> workers;
    for (int t = 0; t < 4; ++t) {
        workers.emplace_back([&, t] {
            for (int i = 0; i < 25; ++i) {
                const std::string token = std::to_string(t) + "-" + std::to_string(i);
                const auto start = std::chrono::steady_clock::now();
                const auto r = vulcan::run_process({echo->string(), token}, {}, std::chrono::seconds{10});
                if (std::chrono::steady_clock::now() - start > std::chrono::milliseconds{800}) ++slow;
                if (r.exit_code != 0 || r.output != token + "\n") ++wrong;
            }
        });
    }
    for (auto& w : workers) w.join();
    stop = true;
    for (auto& s : sleepers) s.join();
    CHECK(wrong == 0);
    CHECK(slow == 0);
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

#ifndef _WIN32
TEST_CASE("run_process feeds a stdin file and separates stderr") {
    const auto cat = vulcan::find_executable("cat");
    REQUIRE(cat.has_value());
    const auto dir = std::filesystem::temp_directory_path();
    const auto input = dir / "vulcan_test_process_stdin.txt";
    {
        std::ofstream out(input, std::ios::binary | std::ios::trunc);
        out << "line one\nline two\n";
    }
    vulcan::ProcessSpec spec;
    spec.argv = {cat->string(), "-", "/definitely/missing/file"};
    spec.working_dir = dir;
    spec.timeout = std::chrono::milliseconds{5000};
    spec.stdin_path = input;
    spec.separate_stderr = true;
    const auto r = vulcan::run_process(spec);
    std::filesystem::remove(input);
    CHECK(r.launched);
    CHECK(r.exit_code != 0);  // the missing file makes cat fail
    CHECK(r.output == "line one\nline two\n");
    CHECK(r.error_output.find("missing") != std::string::npos);
}

TEST_CASE("run_process uses an empty stdin by default and honours millisecond timeouts") {
    const auto cat = vulcan::find_executable("cat");
    REQUIRE(cat.has_value());
    vulcan::ProcessSpec spec;
    spec.argv = {cat->string()};
    spec.timeout = std::chrono::milliseconds{5000};
    const auto r = vulcan::run_process(spec);
    CHECK(r.exit_code == 0);
    CHECK(r.output.empty());

    const auto sleep = vulcan::find_executable("sleep");
    REQUIRE(sleep.has_value());
    spec.argv = {sleep->string(), "30"};
    spec.timeout = std::chrono::milliseconds{200};
    const auto start = std::chrono::steady_clock::now();
    const auto slow = vulcan::run_process(spec);
    CHECK(slow.timed_out);
    CHECK(std::chrono::steady_clock::now() - start < std::chrono::seconds{5});
}

TEST_CASE("run_process reports a missing stdin file") {
    const auto cat = vulcan::find_executable("cat");
    REQUIRE(cat.has_value());
    vulcan::ProcessSpec spec;
    spec.argv = {cat->string()};
    spec.stdin_path = "/definitely/missing/stdin";
    const auto r = vulcan::run_process(spec);
    CHECK(!r.launched);
    CHECK(r.error.find("stdin") != std::string::npos);
}
#endif
