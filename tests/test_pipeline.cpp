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
