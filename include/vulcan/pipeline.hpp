#pragma once
// Orchestrates detection -> prompt -> LLM -> compile verification -> repair loop,
// then (Stage 3) behavioural differential testing -> semantic repair loop.

#include "vulcan/compiler_verifier.hpp"
#include "vulcan/diff_verifier.hpp"
#include "vulcan/llm_client.hpp"
#include "vulcan/types.hpp"

#include <functional>
#include <string_view>

namespace vulcan {

/// Progress callback for human-readable status lines (written to stderr by the CLI).
using LogFn = std::function<void(std::string_view message)>;

class Pipeline {
public:
    Pipeline(ILlmClient& llm, const ICodeVerifier& verifier, LogFn log = {});
    /// With a behavioural verifier, `request.verify_behavior` enables Stage 3.
    Pipeline(ILlmClient& llm, const ICodeVerifier& verifier, const IBehaviorVerifier& behavior, LogFn log = {});

    /// Runs the full translation. `request.max_retries` bounds the compiler
    /// repair rounds per candidate (total compiles <= max_retries + 1 without
    /// Stage 3). With `request.verify_behavior`, every compiling candidate is
    /// differentially tested; a stdout / exit-code mismatch triggers up to
    /// `request.max_behavior_retries` behavioural repair rounds, each of which
    /// gets a fresh compiler repair budget. A skipped behavioural run (missing
    /// interpreter, no harness, no tests) does not fail the translation.
    [[nodiscard]] TranspileResult run(const TranspileRequest& request) const;

private:
    ILlmClient& llm_;
    const ICodeVerifier& verifier_;
    const IBehaviorVerifier* behavior_ = nullptr;
    LogFn log_;

    void log(std::string_view message) const;
    void prepare_test_cases(const TranspileRequest& request, SourceLanguage language, TranspileResult& result) const;
};

}  // namespace vulcan
