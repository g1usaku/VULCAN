#pragma once
// LLM client with exponential backoff, supporting the Anthropic Messages API,
// OpenAI Chat Completions and local OpenAI-compatible servers (llama.cpp,
// Ollama, LM Studio). Configuration comes only from the environment:
// VULCAN_API_KEY, VULCAN_API_URL, VULCAN_MODEL (+ optional VULCAN_API_FORMAT),
// plus CLI overrides (--provider, --timeout) passed in as LlmOverrides.

#include "vulcan/http_transport.hpp"
#include "vulcan/prompt_builder.hpp"
#include "vulcan/types.hpp"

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
inline constexpr std::string_view kDefaultOpenAiUrl = "https://api.openai.com/v1/chat/completions";
/// Ollama's OpenAI-compatible endpoint; llama.cpp (`llama-server`) defaults to
/// http://localhost:8080/v1/chat/completions, LM Studio to http://localhost:1234/v1/chat/completions.
inline constexpr std::string_view kDefaultLocalUrl = "http://localhost:11434/v1/chat/completions";
inline constexpr std::chrono::seconds kDefaultRequestTimeout{120};
inline constexpr std::chrono::seconds kMaxRequestTimeout{3600};

struct LlmConfig {
    std::string api_key;  ///< Never logged. May be empty for local servers.
    std::string api_url;
    std::string model;
    ApiFormat format = ApiFormat::Anthropic;
    LlmProvider provider = LlmProvider::Anthropic;  ///< Resolved provider (never Auto).
    bool local_endpoint = false;  ///< api_url points at localhost / 127.0.0.1 / [::1].
    int max_tokens = 8192;
    int max_attempts = 5;  ///< Total HTTP attempts per completion, including the first.
    std::chrono::milliseconds initial_backoff{1000};
    std::chrono::milliseconds max_backoff{30000};
    std::chrono::seconds request_timeout = kDefaultRequestTimeout;
};

/// Caller (CLI) choices that take precedence over the environment.
struct LlmOverrides {
    LlmProvider provider = LlmProvider::Auto;    ///< --provider
    std::optional<std::chrono::seconds> timeout; ///< --timeout (1 s .. kMaxRequestTimeout)
};

/// Result of building a config from the environment.
struct LlmConfigResult {
    std::optional<LlmConfig> config;
    std::string error;
};

/// Signature of an environment lookup, injectable for tests.
using EnvLookup = std::function<std::optional<std::string>(const char* name)>;

/// Reads VULCAN_API_KEY, VULCAN_API_URL, VULCAN_MODEL and VULCAN_API_FORMAT.
///  - provider auto: URL defaults to the Anthropic Messages API; the format is
///    inferred from the URL, and a loopback URL resolves to LlmProvider::Local.
///  - provider anthropic / openai: default URL of that API, fixed wire format.
///  - provider local: URL defaults to Ollama (kDefaultLocalUrl), format inferred
///    from the URL (OpenAI-compatible unless it ends in /v1/messages).
/// VULCAN_API_KEY is required except for local servers (provider local or a
/// localhost / 127.0.0.1 / [::1] URL). VULCAN_MODEL is required for every
/// OpenAI-compatible endpoint (Anthropic has a default).
[[nodiscard]] LlmConfigResult load_llm_config(const EnvLookup& lookup, const LlmOverrides& overrides = {});
[[nodiscard]] LlmConfigResult load_llm_config_from_environment(const LlmOverrides& overrides = {});

/// One-line description for logs, e.g. "Local server (OpenAI-compatible) at
/// http://localhost:11434/v1/chat/completions, model qwen2.5-coder". Never includes the key.
[[nodiscard]] std::string describe_endpoint(const LlmConfig& config);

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

/// Human-readable message for a transport failure, with hints for local
/// servers that are not running and for requests that hit --timeout.
[[nodiscard]] std::string describe_transport_error(const LlmConfig& config, const HttpResponse& response);

/// Whether a transport failure is worth retrying. A refused connection or a
/// timeout against a local server is not: the server is down or the model is
/// simply slower than --timeout, and retrying would only multiply the wait.
[[nodiscard]] bool is_retryable_transport_error(const LlmConfig& config, const HttpResponse& response) noexcept;

/// 408, 409, 425, 429, 5xx (incl. 529 overloaded) are transient.
[[nodiscard]] bool is_retryable_status(long status) noexcept;

/// Exponential backoff with full jitter in [base/2, base], capped; honours Retry-After.
[[nodiscard]] std::chrono::milliseconds backoff_delay(const LlmConfig& config, int attempt,
                                                      std::optional<int> retry_after_seconds,
                                                      double jitter_unit);

}  // namespace llm_detail
}  // namespace vulcan
