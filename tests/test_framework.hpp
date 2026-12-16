#pragma once
// Tiny dependency-free test framework (no GoogleTest/Catch2 needed).

#include <functional>
#include <iostream>
#include <string>
#include <string_view>
#include <vector>

namespace vulcan_test {

struct TestCase {
    std::string name;
    std::function<void()> body;
};

inline std::vector<TestCase>& registry() {
    static std::vector<TestCase> tests;
    return tests;
}

inline int& failure_count() {
    static int failures = 0;
    return failures;
}

struct Registrar {
    Registrar(std::string name, std::function<void()> body) {
        registry().push_back({std::move(name), std::move(body)});
    }
};

inline void report_failure(std::string_view expr, std::string_view file, int line) {
    ++failure_count();
    std::cerr << "  FAILED: " << expr << "  (" << file << ':' << line << ")\n";
}

}  // namespace vulcan_test

#define VULCAN_CONCAT_INNER(a, b) a##b
#define VULCAN_CONCAT(a, b) VULCAN_CONCAT_INNER(a, b)

#define TEST_CASE(name)                                                                              \
    static void VULCAN_CONCAT(vulcan_test_fn_, __LINE__)();                                          \
    static const ::vulcan_test::Registrar VULCAN_CONCAT(vulcan_test_reg_, __LINE__)(                 \
        name, &VULCAN_CONCAT(vulcan_test_fn_, __LINE__));                                            \
    static void VULCAN_CONCAT(vulcan_test_fn_, __LINE__)()

#define CHECK(expr)                                                                \
    do {                                                                           \
        if (!(expr)) ::vulcan_test::report_failure(#expr, __FILE__, __LINE__);    \
    } while (false)

#define REQUIRE(expr)                                                              \
    do {                                                                           \
        if (!(expr)) {                                                             \
            ::vulcan_test::report_failure(#expr, __FILE__, __LINE__);             \
            return;                                                                \
        }                                                                          \
    } while (false)
