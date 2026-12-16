#include "vulcan/llm_client.hpp"

#include "vulcan/json.hpp"

#include <algorithm>
#include <cctype>
#include <cstdlib>
#include <random>
#include <thread>

namespace vulcan {
namespace {

std::string to_lower(std::string_view text) {
    std::string out(text);
    std::transform(out.begin(), out.end(), out.begin(),
                   [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
    return out;
}

std::string api_error_message(std::string_view body) {
    // Both Anthropic and OpenAI return {"error": {"message": "..."}}.
    if (const auto doc = json::parse(body)) {
        if (const json::Value* err = doc->find("error")) {
            if (const json::Value* message = err->find("message"); message && message->is_string()) {
                return message->as_string();
            }
            if (err->is_string()) return err->as_string();
        }
    }
    constexpr std::size_t kMaxSnippet = 300;
    return std::string(body.substr(0, kMaxSnippet));
}

}  // namespace

ApiFormat infer_api_format(std::string_view url) {
    const std::string lowered = to_lower(url);
    if (lowered.find("anthropic.com") != std::string::npos) return ApiFormat::Anthropic;
    std::string_view path = lowered;
    if (const auto query = path.find('?'); query != std::string_view::npos) path = path.substr(0, query);
    while (path.ends_with('/')) path.remove_suffix(1);
    if (path.ends_with("/v1/messages")) return ApiFormat::Anthropic;
    return ApiFormat::OpenAI;
}

LlmConfigResult load_llm_config(const EnvLookup& lookup, const LlmOverrides& overrides) {
    LlmConfigResult result;
    LlmConfig config;
    const LlmProvider requested = overrides.provider;

    if (overrides.timeout) {
        if (overrides.timeout->count() < 1 || *overrides.timeout > kMaxRequestTimeout) {
            result.error = "request timeout must be between 1 and " + std::to_string(kMaxRequestTimeout.count()) +
                           " seconds";
            return result;
        }
        config.request_timeout = *overrides.timeout;
    }

    const auto url = lookup("VULCAN_API_URL");
    if (url && !url->empty()) {
        config.api_url = *url;
    } else {
        switch (requested) {
            case LlmProvider::OpenAI: config.api_url = std::string(kDefaultOpenAiUrl); break;
            case LlmProvider::Local: config.api_url = std::string(kDefaultLocalUrl); break;
            case LlmProvider::Auto:
            case LlmProvider::Anthropic: config.api_url = std::string(kDefaultAnthropicUrl); break;
        }
    }
    if (!is_allowed_url(config.api_url)) {
        result.error = "VULCAN_API_URL must be an https:// URL (http:// is allowed only for localhost)";
        return result;
    }
    config.local_endpoint = is_loopback_url(config.api_url);

    std::optional<ApiFormat> env_format;
    if (const auto format = lookup("VULCAN_API_FORMAT"); format && !format->empty()) {
        const std::string f = to_lower(*format);
        if (f == "anthropic") {
            env_format = ApiFormat::Anthropic;
        } else if (f == "openai") {
            env_format = ApiFormat::OpenAI;
        } else {
            result.error = "VULCAN_API_FORMAT must be 'anthropic' or 'openai'";
            return result;
        }
    }

    switch (requested) {
        case LlmProvider::Anthropic:
        case LlmProvider::OpenAI: {
            const ApiFormat fixed = requested == LlmProvider::Anthropic ? ApiFormat::Anthropic : ApiFormat::OpenAI;
            if (env_format && *env_format != fixed) {
                result.error = "VULCAN_API_FORMAT conflicts with --provider " + std::string(to_cli_name(requested));
                return result;
            }
            config.format = fixed;
            config.provider = requested;
            break;
        }
        case LlmProvider::Local:
        case LlmProvider::Auto:
            config.format = env_format.value_or(infer_api_format(config.api_url));
            if (requested == LlmProvider::Local || config.local_endpoint) {
                config.provider = LlmProvider::Local;
            } else {
                config.provider = config.format == ApiFormat::Anthropic ? LlmProvider::Anthropic : LlmProvider::OpenAI;
            }
            break;
    }

    // Local inference servers do not need a key; send one only if it is set.
    const bool key_optional = config.provider == LlmProvider::Local || config.local_endpoint;
    const auto key = lookup("VULCAN_API_KEY");
    if (key && !key->empty()) {
        if (!is_safe_header_value(*key)) {
            result.error = "VULCAN_API_KEY contains invalid characters";
            return result;
        }
        config.api_key = *key;
    } else if (!key_optional) {
        result.error =
            "VULCAN_API_KEY is not set (it is optional only for local servers: use --provider local or an "
            "http://localhost URL)";
        return result;
    }

    const auto model = lookup("VULCAN_MODEL");
    if (model && !model->empty()) {
        config.model = *model;
    } else if (config.format == ApiFormat::Anthropic && config.provider != LlmProvider::Local) {
        config.model = std::string(kDefaultAnthropicModel);
    } else if (config.provider == LlmProvider::Local) {
        result.error =
            "VULCAN_MODEL is required for local servers (e.g. the Ollama tag 'qwen2.5-coder:7b', the model "
            "loaded in LM Studio, or any name for llama.cpp's llama-server)";
        return result;
    } else {
        result.error = "VULCAN_MODEL is required for OpenAI-compatible endpoints";
        return result;
    }

    result.config = std::move(config);
    return result;
}

LlmConfigResult load_llm_config_from_environment(const LlmOverrides& overrides) {
    return load_llm_config(
        [](const char* name) -> std::optional<std::string> {
            // std::getenv is fine here: we only read, once, at startup.
            if (const char* value = std::getenv(name)) return std::string(value);  // NOLINT(concurrency-mt-unsafe)
            return std::nullopt;
        },
        overrides);
}

std::string describe_endpoint(const LlmConfig& config) {
    std::string out(to_display_name(config.provider));
    out += config.format == ApiFormat::Anthropic ? " (Anthropic Messages)" : " (OpenAI-compatible)";
    out += " at " + config.api_url + ", model " + config.model;
    out += ", timeout " + std::to_string(config.request_timeout.count()) + "s";
    if (config.api_key.empty()) out += ", no API key";
    return out;
}

namespace llm_detail {

std::string build_request_body(const LlmConfig& config, const Prompt& prompt) {
    std::string body;
    body.reserve(prompt.system.size() + prompt.user.size() + 256);
    if (config.format == ApiFormat::Anthropic) {
        body += "{\"model\":" + json::quote(config.model);
        body += ",\"max_tokens\":" + std::to_string(config.max_tokens);
        body += ",\"system\":" + json::quote(prompt.system);
        body += ",\"messages\":[{\"role\":\"user\",\"content\":" + json::quote(prompt.user) + "}]}";
    } else {
        body += "{\"model\":" + json::quote(config.model);
        body += ",\"messages\":[{\"role\":\"system\",\"content\":" + json::quote(prompt.system) + "},";
        body += "{\"role\":\"user\",\"content\":" + json::quote(prompt.user) + "}]}";
    }
    return body;
}

HttpRequest build_http_request(const LlmConfig& config, const Prompt& prompt) {
    HttpRequest request;
    request.url = config.api_url;
    request.timeout = config.request_timeout;
    request.body = build_request_body(config, prompt);
    request.headers.emplace_back("Content-Type", "application/json");
    request.headers.emplace_back("Accept", "application/json");
    if (config.format == ApiFormat::Anthropic) {
        if (!config.api_key.empty()) request.headers.emplace_back("x-api-key", config.api_key);
        request.headers.emplace_back("anthropic-version", std::string(kAnthropicVersion));
    } else if (!config.api_key.empty()) {
        request.headers.emplace_back("Authorization", "Bearer " + config.api_key);
    }
    return request;
}

std::optional<std::string> parse_response_text(ApiFormat format, std::string_view body, std::string& error) {
    const auto doc = json::parse(body);
    if (!doc || !doc->is_object()) {
        error = "response is not valid JSON";
        return std::nullopt;
    }

    if (format == ApiFormat::Anthropic) {
        const json::Value* content = doc->find("content");
        if (content == nullptr || !content->is_array()) {
            error = "Anthropic response has no 'content' array";
            return std::nullopt;
        }
        std::string text;
        for (const json::Value& block : content->items()) {
            const json::Value* type = block.find("type");
            const json::Value* value = block.find("text");
            if (type && type->is_string() && type->as_string() == "text" && value && value->is_string()) {
                text += value->as_string();
            }
        }
        if (text.empty()) {
            error = "Anthropic response contained no text blocks";
            return std::nullopt;
        }
        return text;
    }

    const json::Value* choices = doc->find("choices");
    const json::Value* first = choices ? choices->at(0) : nullptr;
    const json::Value* message = first ? first->find("message") : nullptr;
    const json::Value* content = message ? message->find("content") : nullptr;
    if (content == nullptr || !content->is_string() || content->as_string().empty()) {
        error = "OpenAI-compatible response has no choices[0].message.content";
        return std::nullopt;
    }
    return content->as_string();
}

std::string describe_transport_error(const LlmConfig& config, const HttpResponse& response) {
    const std::string detail = response.error.empty() ? std::string("unknown transport error") : response.error;
    switch (response.error_kind) {
        case HttpErrorKind::Connect:
            if (config.local_endpoint) {
                return "cannot reach the local LLM server at " + config.api_url + " (" + detail +
                       "). Start it first, e.g. 'ollama serve' (port 11434), llama.cpp 'llama-server --port 8080', "
                       "or LM Studio's local server (port 1234), and point VULCAN_API_URL at it";
            }
            return "cannot connect to " + config.api_url + " (" + detail + ")";
        case HttpErrorKind::Timeout:
            return "request timed out after " + std::to_string(config.request_timeout.count()) + "s (" + detail +
                   "); large local models may need a longer --timeout";
        case HttpErrorKind::None:
        case HttpErrorKind::Other:
            break;
    }
    return "network error: " + detail;
}

bool is_retryable_transport_error(const LlmConfig& config, const HttpResponse& response) noexcept {
    if (!config.local_endpoint) return true;
    return response.error_kind != HttpErrorKind::Connect && response.error_kind != HttpErrorKind::Timeout;
}

bool is_retryable_status(long status) noexcept {
    return status == 408 || status == 409 || status == 425 || status == 429 || (status >= 500 && status <= 599);
}

std::chrono::milliseconds backoff_delay(const LlmConfig& config, int attempt, std::optional<int> retry_after_seconds,
                                        double jitter_unit) {
    using std::chrono::milliseconds;
    if (retry_after_seconds && *retry_after_seconds >= 0) {
        const milliseconds hinted{static_cast<long long>(*retry_after_seconds) * 1000};
        return std::min(hinted, config.max_backoff);
    }
    const int exponent = std::clamp(attempt - 1, 0, 20);
    const long long base = std::min<long long>(config.initial_backoff.count() * (1LL << exponent),
                                               config.max_backoff.count());
    const double jitter = std::clamp(jitter_unit, 0.0, 1.0);
    return milliseconds{static_cast<long long>(static_cast<double>(base) * (0.5 + 0.5 * jitter))};
}

}  // namespace llm_detail

HttpLlmClient::HttpLlmClient(LlmConfig config, std::unique_ptr<IHttpTransport> transport, SleepFn sleep)
    : config_(std::move(config)), transport_(std::move(transport)), sleep_(std::move(sleep)) {
    if (!sleep_) sleep_ = [](std::chrono::milliseconds d) { std::this_thread::sleep_for(d); };
}

LlmResponse HttpLlmClient::complete(const Prompt& prompt) {
    LlmResponse result;
    if (!transport_) {
        result.error = "no HTTP transport configured";
        return result;
    }

    const HttpRequest request = llm_detail::build_http_request(config_, prompt);
    std::mt19937 rng{std::random_device{}()};
    std::uniform_real_distribution<double> unit(0.0, 1.0);

    const int max_attempts = std::max(1, config_.max_attempts);
    for (int attempt = 1; attempt <= max_attempts; ++attempt) {
        result.attempts = attempt;
        const HttpResponse response = transport_->post(request);

        bool retryable = false;
        if (!response.transport_ok) {
            result.error = llm_detail::describe_transport_error(config_, response);
            retryable = llm_detail::is_retryable_transport_error(config_, response);
        } else {
            result.http_status = response.status;
            if (response.status >= 200 && response.status < 300) {
                std::string parse_error;
                if (auto text = llm_detail::parse_response_text(config_.format, response.body, parse_error)) {
                    result.ok = true;
                    result.text = std::move(*text);
                    result.error.clear();
                    return result;
                }
                result.error = parse_error;
                return result;  // a malformed 2xx will not improve on retry
            }
            result.error = "HTTP " + std::to_string(response.status) + ": " + api_error_message(response.body);
            retryable = llm_detail::is_retryable_status(response.status);
        }

        if (!retryable || attempt == max_attempts) break;
        sleep_(llm_detail::backoff_delay(config_, attempt, response.retry_after_seconds, unit(rng)));
    }
    return result;
}

}  // namespace vulcan
