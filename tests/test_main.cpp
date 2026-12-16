#include "test_framework.hpp"

#include <exception>

int main() {
    int failed_tests = 0;
    for (const auto& test : vulcan_test::registry()) {
        const int before = vulcan_test::failure_count();
        try {
            test.body();
        } catch (const std::exception& e) {
            vulcan_test::report_failure(std::string("unexpected exception: ") + e.what(), test.name, 0);
        }
        const bool passed = vulcan_test::failure_count() == before;
        if (!passed) ++failed_tests;
        std::cout << (passed ? "[PASS] " : "[FAIL] ") << test.name << '\n';
    }
    std::cout << '\n'
              << vulcan_test::registry().size() - static_cast<std::size_t>(failed_tests) << '/'
              << vulcan_test::registry().size() << " tests passed\n";
    return failed_tests == 0 ? 0 : 1;
}
