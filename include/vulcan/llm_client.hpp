#pragma once
// LLM client with exponential backoff, supporting the Anthropic Messages API
// and OpenAI-compatible chat completions. Configuration comes only from the
// environment: VULCAN_API_KEY, VULCAN_API_URL, VULCAN_MODEL (+ optional VULCAN_API_FORMAT).

#include "vulcan/http_transport.hpp"
#include "vulcan/prompt_builder.hpp"

#include <chrono>
#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <string_view>

namespace vulcan {

enum class ApiFormat { Anthropic, OpenAI };

inline constexpr std::string_view kDefaultAnthropicUrl = "https://api.anthropic.com/v1/messages";
inline constexpr std::string_view kDefaultAnthropicModel = "claude-sonnet-5-5";
inline constexpr std::string_view kAnthropicVersion = "2023-06-01";

struct LlmConfig {
    std::string api_key;  ///< Never logged.
    std::string api_url;
    std::string model;
    ApiFormat format = ApiFormat::Anthropic;
    int max_tokens = 8192;
    int max_attempts = 5;  ///< Total HTTP attempts per completion, including the first.
    std::chrono::milliseconds initial_backoff{1000};
    std::chrono::milliseconds max_backoff{30000};
    std::chrono::seconds request_timeout{180};
};

/// Result of building a config from the environment.
struct LlmConfigResult {
    std::optional<LlmConfig> config;
    std::string error;
};

/// Signature of an environment lookup, injectable for tests.
using EnvLookup = std::function<std::optional<std::string>(const char* name)>;

/// Reads VULCAN_API_KEY (required), VULCAN_API_URL (default: Anthropic Messages API),
/// VULCAN_MODEL (default only for Anthropic) and VULCAN_API_FORMAT (anthropic|openai;
/// default inferred from the URL).
[[nodiscard]] LlmConfigResult load_llm_config(const EnvLookup& lookup);
[[nodiscard]] LlmConfigResult load_llm_config_from_environment();

/// Infers the API format from the URL: "anthropic.com" or a path ending in
/// "/v1/messages" -> Anthropic, everything else -> OpenAI-compatible.
[[nodiscard]] ApiFormat infer_api_format(std::string_view url);

struct LlmResponse {
    bool ok = false;
    std::string text;   ///< Concatenated assistant text on success.
    std::string error;  ///< Failure description (never contains the API key).
    long http_status = 0;
    int attempts = 0;
};

/// Interface used by the pipeline; tests provide fakes.
class ILlmClient {
public:
    virtual ~ILlmClient() = default;
    [[nodiscard]] virtual LlmResponse complete(const Prompt& prompt) = 0;
};

/// Sleep hook, injectable so retry tests run instantly.
using SleepFn = std::function<void(std::chrono::milliseconds)>;

class HttpLlmClient final : public ILlmClient {
public:
    HttpLlmClient(LlmConfig config, std::unique_ptr<IHttpTransport> transport, SleepFn sleep = {});

    [[nodiscard]] LlmResponse complete(const Prompt& prompt) override;

    [[nodiscard]] const LlmConfig& config() const noexcept { return config_; }

private:
    LlmConfig config_;
    std::unique_ptr<IHttpTransport> transport_;
    SleepFn sleep_;
};

namespace llm_detail {

[[nodiscard]] std::string build_request_body(const LlmConfig& config, const Prompt& prompt);
[[nodiscard]] HttpRequest build_http_request(const LlmConfig& config, const Prompt& prompt);

/// Extracts assistant text from a response body; nullopt with `error` filled on failure.
[[nodiscard]] std::optional<std::string> parse_response_text(ApiFormat format, std::string_view body,
                                                             std::string& error);

/// 408, 409, 425, 429, 5xx (incl. 529 overloaded) are transient.
[[nodiscard]] bool is_retryable_status(long status) noexcept;

/// Exponential backoff with full jitter in [base/2, base], capped; honours Retry-After.
[[nodiscard]] std::chrono::milliseconds backoff_delay(const LlmConfig& config, int attempt,
                                                      std::optional<int> retry_after_seconds,
                                                      double jitter_unit);

}  // namespace llm_detail
}  // namespace vulcan
