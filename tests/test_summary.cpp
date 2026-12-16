#include "test_framework.hpp"
#include "vulcan/summary.hpp"

using namespace vulcan;

TEST_CASE("render_table aligns columns and truncates long cells") {
    const auto table = render_table({"A", "Long header"}, {{"x", "1"}, {"yyyy", "a\nb"}}, 48);
    CHECK(table ==
          "+------+-------------+\n"
          "| A    | Long header |\n"
          "+------+-------------+\n"
          "| x    | 1           |\n"
          "| yyyy | a b         |\n"
          "+------+-------------+\n");
    const auto cut = render_table({"h"}, {{std::string(20, 'z')}}, 8);
    CHECK(cut.find("zzzzz...") != std::string::npos);
}

TEST_CASE("render_summary shows compilation, behaviour and per-case rows") {
    TranspileResult result;
    result.success = false;
    result.language = SourceLanguage::Python;
    result.attempts = 3;
    result.behavior_repairs = 1;
    result.error = "behaviour still differs";
    CompilerResult compiled;
    compiled.success = true;
    compiled.compiler = "g++";
    result.history = {compiled, compiled, compiled};
    result.behavior.status = DiffStatus::Mismatch;
    result.behavior.oracle = "python3";
    result.behavior.test_cases_run = 2;
    result.behavior.test_cases_passed = 1;
    TestCaseOutcome pass;
    pass.name = "empty";
    pass.passed = true;
    pass.actual_exit_code = 0;
    TestCaseOutcome fail;
    fail.name = "negative";
    fail.stdin_data = "-7\n";
    fail.actual_exit_code = 0;
    fail.detail = "line 1: expected \"-4\", got \"-3\"";
    result.behavior.cases = {pass, fail};

    const auto text = render_summary(result);
    CHECK(text.find("| Compilation | PASS  3 compile(s) with g++") != std::string::npos);
    CHECK(text.find("FAIL  1/2 test case(s) vs python3") != std::string::npos);
    CHECK(text.find("1 compiler, 1 behavioural") != std::string::npos);
    CHECK(text.find("FAILED: behaviour still differs") != std::string::npos);
    CHECK(text.find("oracle: python3") != std::string::npos);
    CHECK(text.find("| (empty)") != std::string::npos);
    CHECK(text.find("| -7\\n") != std::string::npos);
    CHECK(text.find("expected \"-4\", got \"-3\"") != std::string::npos);
}

TEST_CASE("render_summary explains skipped behavioural checks") {
    TranspileResult result;
    result.success = true;
    result.language = SourceLanguage::Ruby;
    result.attempts = 1;
    result.behavior.status = DiffStatus::SkippedRuntimeMissing;
    result.behavior.mismatch_details = "reference interpreter not found on PATH (tried: ruby)";
    const auto text = render_summary(result);
    CHECK(text.find("SKIP  skipped (runtime missing): reference interpreter not found") != std::string::npos);
    CHECK(text.find("Behavioural test cases") == std::string::npos);
}
