#include "test_framework.hpp"
#include "vulcan/pipeline.hpp"

#include <deque>

using namespace vulcan;

namespace {

class FakeLlm final : public ILlmClient {
public:
    std::deque<LlmResponse> replies;
    std::vector<Prompt> prompts;

    LlmResponse complete(const Prompt& prompt) override {
        prompts.push_back(prompt);
        if (replies.empty()) return {false, "", "no more replies", 0, 1};
        LlmResponse r = replies.front();
        replies.pop_front();
        return r;
    }
};

/// Succeeds only for code containing "GOOD".
class FakeVerifier final : public ICodeVerifier {
public:
    mutable int calls = 0;
    CompilerResult verify(std::string_view code) const override {
        ++calls;
        CompilerResult r;
        r.compiler = "fake++";
        r.success = code.find("GOOD") != std::string_view::npos;
        r.exit_code = r.success ? 0 : 1;
        r.diagnostics = r.success ? "" : "error: not good";
        return r;
    }
};

LlmResponse reply(std::string text) { return {true, std::move(text), "", 200, 1}; }

TranspileRequest python_request(int retries = 3) {
    TranspileRequest req;
    req.input_path = "prog.py";
    req.source = "print('hi')\n";
    req.max_retries = retries;
    return req;
}

/// Matches the reference only for code containing "SEMANTIC_OK"; records every call.
class FakeBehavior final : public IBehaviorVerifier {
public:
    mutable int calls = 0;
    mutable std::vector<BehaviorTestCase> last_cases;
    DiffStatus forced = DiffStatus::Mismatch;  ///< Status returned when the marker is absent.

    DiffReport verify(const BehaviorCheck& check) const override {
        ++calls;
        last_cases.assign(check.cases.begin(), check.cases.end());
        DiffReport report;
        report.oracle = "python3";
        const bool ok = check.cpp_code.find("SEMANTIC_OK") != std::string_view::npos;
        report.status = ok ? DiffStatus::Passed : forced;
        if (report.status == DiffStatus::SkippedRuntimeMissing) {
            report.mismatch_details = "reference interpreter not found on PATH (tried: python3, python)";
            return report;
        }
        if (report.status == DiffStatus::BuildFailed) {
            report.build_diagnostics = "undefined reference to `main'";
            return report;
        }
        for (const auto& test : check.cases) {
            TestCaseOutcome outcome;
            outcome.name = test.name;
            outcome.stdin_data = test.stdin_data;
            outcome.expected_stdout = "-4\n";
            outcome.actual_stdout = ok ? "-4\n" : "-3\n";
            outcome.actual_exit_code = 0;
            outcome.passed = ok;
            if (!ok) outcome.detail = "line 1: expected \"-4\", got \"-3\"";
            report.cases.push_back(outcome);
            ++report.test_cases_run;
            if (ok) ++report.test_cases_passed;
        }
        if (!ok) report.mismatch_details = "case 1 'negative': line 1: expected \"-4\", got \"-3\"\n";
        return report;
    }
};

TranspileRequest behavior_request(int behavior_retries = 2) {
    TranspileRequest req = python_request();
    req.source = "print(int(input()) // 2)\n";
    req.verify_behavior = true;
    req.max_behavior_retries = behavior_retries;
    BehaviorTestCase test;
    test.name = "negative";
    test.stdin_data = "-7\n";
    req.test_cases = {test};
    return req;
}

}  // namespace

TEST_CASE("pipeline succeeds on the first compile") {
    FakeLlm llm;
    llm.replies = {reply("```cpp\n// GOOD\nint main(){}\n```")};
    FakeVerifier verifier;
    const auto result = Pipeline(llm, verifier).run(python_request());
    CHECK(result.success);
    CHECK(result.language == SourceLanguage::Python);
    CHECK(result.attempts == 1);
    CHECK(result.cpp_code == "// GOOD\nint main(){}\n");
}

TEST_CASE("pipeline repairs with compiler feedback") {
    FakeLlm llm;
    llm.replies = {reply("```cpp\nbad\n```"), reply("```cpp\nstill bad\n```"), reply("```cpp\nGOOD\n```")};
    FakeVerifier verifier;
    const auto result = Pipeline(llm, verifier).run(python_request());
    CHECK(result.success);
    CHECK(result.attempts == 3);
    CHECK(result.history.size() == 3);
    REQUIRE(llm.prompts.size() == 3);
    CHECK(llm.prompts[1].user.find("error: not good") != std::string::npos);
    CHECK(llm.prompts[2].user.find("still bad") != std::string::npos);
}

TEST_CASE("pipeline stops after max_retries repair rounds") {
    FakeLlm llm;
    for (int i = 0; i < 10; ++i) llm.replies.push_back(reply("```cpp\nbad\n```"));
    FakeVerifier verifier;
    const auto result = Pipeline(llm, verifier).run(python_request(2));
    CHECK(!result.success);
    CHECK(result.attempts == 3);
    CHECK(verifier.calls == 3);
    CHECK(llm.prompts.size() == 3);
    CHECK(!result.error.empty());
}

TEST_CASE("pipeline reports undetectable language and LLM failures") {
    FakeLlm llm;
    FakeVerifier verifier;
    TranspileRequest req;
    req.input_path = "mystery.txt";
    req.source = "hello\n";
    auto result = Pipeline(llm, verifier).run(req);
    CHECK(!result.success);
    CHECK(result.error.find("detect") != std::string::npos);
    CHECK(llm.prompts.empty());

    llm.replies = {{false, "", "HTTP 401: bad key", 401, 1}};
    result = Pipeline(llm, verifier).run(python_request());
    CHECK(!result.success);
    CHECK(result.error.find("401") != std::string::npos);
    CHECK(verifier.calls == 0);
}

TEST_CASE("pipeline detects ARM assembly metadata and adapts prompts") {
    FakeLlm llm;
    llm.replies = {reply("```cpp\nbad\n```"), reply("```cpp\nGOOD\n```")};
    FakeVerifier verifier;
    TranspileRequest req;
    req.input_path = "lift.s";
    req.source = "        .text\n        .global _start\n_start: ldp x29, x30, [sp], #16\n"
                 "        mov x8, #93\n        svc #0\n";
    const auto result = Pipeline(llm, verifier).run(req);
    CHECK(result.success);
    CHECK(result.language == SourceLanguage::Assembly);
    CHECK(result.metadata.assembly.architecture == AsmArchitecture::AArch64);
    CHECK(result.metadata.assembly.calling_convention == CallingConvention::Aapcs64);
    REQUIRE(llm.prompts.size() == 2);
    for (const auto& prompt : llm.prompts) {
        CHECK(prompt.system.find("AArch64 (ARM64) specifics") != std::string::npos);
        CHECK(prompt.user.find("<structural_hints>") != std::string::npos);
        CHECK(prompt.user.find("arch=\"arm64\"") != std::string::npos);
    }
}

TEST_CASE("pipeline honours a caller-forced architecture") {
    FakeLlm llm;
    llm.replies = {reply("```cpp\nGOOD\n```")};
    FakeVerifier verifier;
    TranspileRequest req;
    req.input_path = "ambiguous.asm";
    req.source = "        ret\n";
    req.metadata.assembly.architecture = AsmArchitecture::Arm32;
    const auto result = Pipeline(llm, verifier).run(req);
    CHECK(result.success);
    CHECK(result.metadata.assembly.architecture == AsmArchitecture::Arm32);
    REQUIRE(llm.prompts.size() == 1);
    CHECK(llm.prompts[0].system.find("ARM32 (A32 / Thumb-2) specifics") != std::string::npos);
    CHECK(llm.prompts[0].user.find("ARM32 (A32/Thumb) Assembly") != std::string::npos);
}

TEST_CASE("pipeline sends Python construct hints") {
    FakeLlm llm;
    llm.replies = {reply("```cpp\nGOOD\n```")};
    FakeVerifier verifier;
    TranspileRequest req = python_request();
    req.source = "xs = [1, 2]\nprint(xs[-1] // 2)\n";
    const auto result = Pipeline(llm, verifier).run(req);
    CHECK(result.success);
    CHECK(!result.metadata.constructs.empty());
    REQUIRE(llm.prompts.size() == 1);
    CHECK(llm.prompts[0].user.find("[floor_division]") != std::string::npos);
}

TEST_CASE("pipeline runs behavioural verification after a successful compile") {
    FakeLlm llm;
    llm.replies = {reply("```cpp\n// GOOD SEMANTIC_OK\n```")};
    FakeVerifier verifier;
    FakeBehavior behavior;
    const auto result = Pipeline(llm, verifier, behavior).run(behavior_request());
    CHECK(result.success);
    CHECK(result.diff_passed);
    CHECK(result.test_cases_run == 1);
    CHECK(result.behavior.status == DiffStatus::Passed);
    CHECK(result.behavior_runs == 1);
    CHECK(result.behavior_repairs == 0);
    CHECK(behavior.calls == 1);
    REQUIRE(behavior.last_cases.size() == 1);
    CHECK(behavior.last_cases[0].stdin_data == "-7\n");
}

TEST_CASE("pipeline repairs a semantic mismatch with expected vs actual output") {
    FakeLlm llm;
    llm.replies = {reply("```cpp\n// GOOD truncating division\n```"), reply("```cpp\n// GOOD SEMANTIC_OK\n```")};
    FakeVerifier verifier;
    FakeBehavior behavior;
    const auto result = Pipeline(llm, verifier, behavior).run(behavior_request());
    CHECK(result.success);
    CHECK(result.diff_passed);
    CHECK(result.behavior_repairs == 1);
    CHECK(result.behavior_runs == 2);
    CHECK(result.attempts == 2);
    CHECK(result.cpp_code.find("SEMANTIC_OK") != std::string::npos);
    REQUIRE(llm.prompts.size() == 2);
    const auto& repair = llm.prompts[1].user;
    CHECK(repair.find("differential testing against `python3`") != std::string::npos);
    CHECK(repair.find("<stdin>\n-7\n</stdin>") != std::string::npos);
    CHECK(repair.find("<expected_stdout>\n-4\n</expected_stdout>") != std::string::npos);
    CHECK(repair.find("<actual_cpp_stdout>\n-3\n</actual_cpp_stdout>") != std::string::npos);
    CHECK(repair.find("truncating division") != std::string::npos);
}

TEST_CASE("pipeline fails when behaviour still differs after the behavioural retries") {
    FakeLlm llm;
    for (int i = 0; i < 5; ++i) llm.replies.push_back(reply("```cpp\n// GOOD wrong\n```"));
    FakeVerifier verifier;
    FakeBehavior behavior;
    const auto result = Pipeline(llm, verifier, behavior).run(behavior_request(1));
    CHECK(!result.success);
    CHECK(!result.diff_passed);
    CHECK(result.behavior.status == DiffStatus::Mismatch);
    CHECK(result.behavior_repairs == 1);
    CHECK(result.behavior_runs == 2);
    CHECK(result.error.find("behaviour still differs") != std::string::npos);
    CHECK(result.mismatch_details.find("expected \"-4\"") != std::string::npos);
    CHECK(llm.prompts.size() == 2);
}

TEST_CASE("pipeline compiler-repairs a behavioural fix that no longer compiles") {
    FakeLlm llm;
    llm.replies = {reply("```cpp\n// GOOD wrong\n```"), reply("```cpp\nbroken SEMANTIC_OK\n```"),
                   reply("```cpp\n// GOOD SEMANTIC_OK\n```")};
    FakeVerifier verifier;
    FakeBehavior behavior;
    const auto result = Pipeline(llm, verifier, behavior).run(behavior_request());
    CHECK(result.success);
    CHECK(result.diff_passed);
    CHECK(result.attempts == 3);
    REQUIRE(llm.prompts.size() == 3);
    CHECK(llm.prompts[2].user.find("error: not good") != std::string::npos);
}

TEST_CASE("pipeline treats a missing interpreter as a skip, not a failure") {
    FakeLlm llm;
    llm.replies = {reply("```cpp\n// GOOD\n```")};
    FakeVerifier verifier;
    FakeBehavior behavior;
    behavior.forced = DiffStatus::SkippedRuntimeMissing;
    const auto result = Pipeline(llm, verifier, behavior).run(behavior_request());
    CHECK(result.success);
    CHECK(!result.diff_passed);
    CHECK(result.behavior.status == DiffStatus::SkippedRuntimeMissing);
    CHECK(result.mismatch_details.find("not found") != std::string::npos);
    CHECK(llm.prompts.size() == 1);
}

TEST_CASE("pipeline repairs link failures found while building the test binary") {
    FakeLlm llm;
    llm.replies = {reply("```cpp\n// GOOD no main\n```"), reply("```cpp\n// GOOD SEMANTIC_OK\n```")};
    FakeVerifier verifier;
    FakeBehavior behavior;
    behavior.forced = DiffStatus::BuildFailed;
    const auto result = Pipeline(llm, verifier, behavior).run(behavior_request());
    CHECK(result.success);
    CHECK(result.diff_passed);
    REQUIRE(llm.prompts.size() == 2);
    CHECK(llm.prompts[1].user.find("undefined reference to `main'") != std::string::npos);
}

TEST_CASE("pipeline auto-generates test cases with the LLM") {
    FakeLlm llm;
    llm.replies = {reply("```cpp\n// GOOD SEMANTIC_OK\n```"),
                   reply("```json\n{\"test_cases\": [{\"name\": \"empty\", \"stdin\": \"\"}, "
                         "{\"name\": \"neg\", \"stdin\": \"-1\\n\", \"expected_stdout\": \"-1\\n\"}]}\n```")};
    FakeVerifier verifier;
    FakeBehavior behavior;
    TranspileRequest req = behavior_request();
    req.test_cases.clear();
    req.auto_generate_tests = true;
    const auto result = Pipeline(llm, verifier, behavior).run(req);
    CHECK(result.success);
    CHECK(result.diff_passed);
    REQUIRE(llm.prompts.size() == 2);
    CHECK(llm.prompts[1].system.find("between 3 and 5") != std::string::npos);
    REQUIRE(behavior.last_cases.size() == 2);
    CHECK(behavior.last_cases[1].stdin_data == "-1\n");
    CHECK(!behavior.last_cases[1].trusted_expectation);
    CHECK(result.test_cases.size() == 2);
}

TEST_CASE("pipeline skips behaviour when test generation fails or is not requested") {
    FakeLlm llm;
    llm.replies = {reply("```cpp\n// GOOD\n```"), reply("no json here")};
    FakeVerifier verifier;
    FakeBehavior behavior;
    TranspileRequest req = behavior_request();
    req.test_cases.clear();
    req.auto_generate_tests = true;
    auto result = Pipeline(llm, verifier, behavior).run(req);
    CHECK(result.success);
    CHECK(result.behavior.status == DiffStatus::Error);
    CHECK(behavior.calls == 0);

    llm.replies = {reply("```cpp\n// GOOD\n```")};
    req.verify_behavior = false;
    result = Pipeline(llm, verifier, behavior).run(req);
    CHECK(result.success);
    CHECK(result.behavior.status == DiffStatus::NotRun);
    CHECK(behavior.calls == 0);
}
