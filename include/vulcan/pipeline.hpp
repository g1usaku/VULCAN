#pragma once
// Orchestrates detection -> prompt -> LLM -> compile verification -> repair loop.

#include "vulcan/compiler_verifier.hpp"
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

    /// Runs the full translation. `request.max_retries` bounds the number of
    /// repair rounds after the first compile; total verifications <= max_retries + 1.
    [[nodiscard]] TranspileResult run(const TranspileRequest& request) const;

private:
    ILlmClient& llm_;
    const ICodeVerifier& verifier_;
    LogFn log_;

    void log(std::string_view message) const;
};

}  // namespace vulcan
