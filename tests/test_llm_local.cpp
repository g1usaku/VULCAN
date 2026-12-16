// Stage 4: provider selection, local inference servers and request timeouts.
#include "test_framework.hpp"
#include "vulcan/http_transport.hpp"
#include "vulcan/llm_client.hpp"

#include <deque>
#include <map>

using namespace vulcan;

namespace {

EnvLookup env_from(std::map<std::string, std::string> vars) {
    return [vars = std::move(vars)](const char* name) -> std::optional<std::string> {
        if (auto it = vars.find(name); it != vars.end()) return it->second;
        return std::nullopt;
    };
}

LlmOverrides provider(LlmProvider p) {
    LlmOverrides o;
    o.provider = p;
    return o;
}

class CountingTransport final : public IHttpTransport {
public:
    HttpResponse reply;
    int calls = 0;
    HttpResponse post(const HttpRequest&) override {
        ++calls;
        return reply;
    }
};

HttpResponse transport_failure(HttpErrorKind kind, std::string message) {
    HttpResponse r;
    r.transport_ok = false;
    r.error_kind = kind;
    r.error = std::move(message);
    return r;
}

LlmConfig local_config() {
    const auto r = load_llm_config(env_from({{"VULCAN_MODEL", "qwen2.5-coder:7b"}}), provider(LlmProvider::Local));
    return r.config.value_or(LlmConfig{});
}

}  // namespace

TEST_CASE("is_loopback_url recognises local servers only") {
    CHECK(is_loopback_url("http://localhost:11434/v1/chat/completions"));
    CHECK(is_loopback_url("http://127.0.0.1:8080/v1/chat/completions"));
    CHECK(is_loopback_url("HTTP://LOCALHOST:1234/v1/chat/completions"));
    CHECK(is_loopback_url("http://[::1]:8080/v1"));
    CHECK(is_loopback_url("https://localhost/v1/chat/completions"));
    CHECK(!is_loopback_url("https://api.openai.com/v1/chat/completions"));
    CHECK(!is_loopback_url("http://localhost.evil.com/v1"));
    CHECK(!is_loopback_url("https://localhost.evil.com/v1"));
    CHECK(!is_loopback_url("http://localhost@evil.com/"));
    CHECK(!is_loopback_url("https://user@127.0.0.1.evil.com/"));
    CHECK(!is_loopback_url("ftp://localhost/"));
}

TEST_CASE("parse_llm_provider accepts names and server aliases") {
    CHECK(parse_llm_provider("auto") == LlmProvider::Auto);
    CHECK(parse_llm_provider("Anthropic") == LlmProvider::Anthropic);
    CHECK(parse_llm_provider("openai") == LlmProvider::OpenAI);
    CHECK(parse_llm_provider("local") == LlmProvider::Local);
    CHECK(parse_llm_provider("ollama") == LlmProvider::Local);
    CHECK(parse_llm_provider("llama.cpp") == LlmProvider::Local);
    CHECK(parse_llm_provider("LMStudio") == LlmProvider::Local);
    CHECK(!parse_llm_provider("gemini").has_value());
    for (const auto p : {LlmProvider::Auto, LlmProvider::Anthropic, LlmProvider::OpenAI, LlmProvider::Local}) {
        CHECK(parse_llm_provider(to_cli_name(p)) == p);
    }
}

TEST_CASE("a localhost URL needs no API key and resolves to the local provider") {
    const auto r = load_llm_config(
        env_from({{"VULCAN_API_URL", "http://localhost:11434/v1/chat/completions"}, {"VULCAN_MODEL", "llama3"}}));
    REQUIRE(r.config.has_value());
    CHECK(r.config->api_key.empty());
    CHECK(r.config->local_endpoint);
    CHECK(r.config->provider == LlmProvider::Local);
    CHECK(r.config->format == ApiFormat::OpenAI);

    const auto loopback_ip = load_llm_config(
        env_from({{"VULCAN_API_URL", "http://127.0.0.1:8080/v1/chat/completions"}, {"VULCAN_MODEL", "any"}}));
    REQUIRE(loopback_ip.config.has_value());
    CHECK(loopback_ip.config->provider == LlmProvider::Local);
}

TEST_CASE("--provider local defaults to Ollama and needs only a model") {
    const auto r = load_llm_config(env_from({{"VULCAN_MODEL", "qwen2.5-coder:7b"}}), provider(LlmProvider::Local));
    REQUIRE(r.config.has_value());
    CHECK(r.config->api_url == kDefaultLocalUrl);
    CHECK(r.config->provider == LlmProvider::Local);
    CHECK(r.config->api_key.empty());

    const auto no_model = load_llm_config(env_from({}), provider(LlmProvider::Local));
    CHECK(!no_model.config.has_value());
    CHECK(no_model.error.find("VULCAN_MODEL is required for local servers") != std::string::npos);
}

TEST_CASE("a remote endpoint still requires an API key") {
    const auto openai = load_llm_config(env_from({{"VULCAN_MODEL", "gpt-x"}}), provider(LlmProvider::OpenAI));
    CHECK(!openai.config.has_value());
    CHECK(openai.error.find("VULCAN_API_KEY is not set") != std::string::npos);

    const auto remote = load_llm_config(
        env_from({{"VULCAN_API_URL", "https://llm.example.com/v1/chat/completions"}, {"VULCAN_MODEL", "m"}}));
    CHECK(!remote.config.has_value());
}

TEST_CASE("explicit providers pick their default URL and wire format") {
    const auto openai = load_llm_config(env_from({{"VULCAN_API_KEY", "k"}, {"VULCAN_MODEL", "gpt-x"}}),
                                        provider(LlmProvider::OpenAI));
    REQUIRE(openai.config.has_value());
    CHECK(openai.config->api_url == kDefaultOpenAiUrl);
    CHECK(openai.config->format == ApiFormat::OpenAI);
    CHECK(openai.config->provider == LlmProvider::OpenAI);

    const auto anthropic = load_llm_config(env_from({{"VULCAN_API_KEY", "k"}}), provider(LlmProvider::Anthropic));
    REQUIRE(anthropic.config.has_value());
    CHECK(anthropic.config->api_url == kDefaultAnthropicUrl);
    CHECK(anthropic.config->model == kDefaultAnthropicModel);

    const auto conflict = load_llm_config(env_from({{"VULCAN_API_KEY", "k"}, {"VULCAN_API_FORMAT", "openai"}}),
                                          provider(LlmProvider::Anthropic));
    CHECK(!conflict.config.has_value());
    CHECK(conflict.error.find("conflicts with --provider") != std::string::npos);
}

TEST_CASE("an optional key is still sent and validated when set for a local server") {
    const auto r = load_llm_config(env_from({{"VULCAN_API_KEY", "lm-studio"}, {"VULCAN_MODEL", "m"}}),
                                   provider(LlmProvider::Local));
    REQUIRE(r.config.has_value());
    const auto req = llm_detail::build_http_request(*r.config, {"s", "u"});
    bool bearer = false;
    for (const auto& [name, value] : req.headers) bearer = bearer || (name == "Authorization" && value == "Bearer lm-studio");
    CHECK(bearer);

    CHECK(!load_llm_config(env_from({{"VULCAN_API_KEY", "a\nb"}, {"VULCAN_MODEL", "m"}}), provider(LlmProvider::Local))
               .config.has_value());
}

TEST_CASE("requests without a key carry no auth header") {
    const LlmConfig config = local_config();
    const auto req = llm_detail::build_http_request(config, {"s", "u"});
    for (const auto& [name, value] : req.headers) {
        CHECK(name != "Authorization");
        CHECK(name != "x-api-key");
    }
}

TEST_CASE("--timeout sets the request timeout, default is 120 s, range is checked") {
    CHECK(LlmConfig{}.request_timeout == std::chrono::seconds{120});
    LlmOverrides o = provider(LlmProvider::Local);
    o.timeout = std::chrono::seconds{600};
    const auto r = load_llm_config(env_from({{"VULCAN_MODEL", "m"}}), o);
    REQUIRE(r.config.has_value());
    CHECK(r.config->request_timeout == std::chrono::seconds{600});
    CHECK(llm_detail::build_http_request(*r.config, {"s", "u"}).timeout == std::chrono::seconds{600});

    o.timeout = std::chrono::seconds{0};
    CHECK(!load_llm_config(env_from({{"VULCAN_MODEL", "m"}}), o).config.has_value());
    o.timeout = kMaxRequestTimeout + std::chrono::seconds{1};
    CHECK(!load_llm_config(env_from({{"VULCAN_MODEL", "m"}}), o).config.has_value());
}

TEST_CASE("an unreachable local server fails fast with a clear diagnostic") {
    auto transport = std::make_unique<CountingTransport>();
    transport->reply = transport_failure(HttpErrorKind::Connect, "Couldn't connect to server");
    CountingTransport* raw = transport.get();
    int sleeps = 0;
    HttpLlmClient client(local_config(), std::move(transport), [&](std::chrono::milliseconds) { ++sleeps; });
    const auto r = client.complete({"s", "u"});
    CHECK(!r.ok);
    CHECK(raw->calls == 1);
    CHECK(sleeps == 0);
    CHECK(r.error.find("cannot reach the local LLM server at http://localhost:11434") != std::string::npos);
    CHECK(r.error.find("ollama serve") != std::string::npos);
}

TEST_CASE("a local timeout is not retried and suggests --timeout") {
    auto transport = std::make_unique<CountingTransport>();
    transport->reply = transport_failure(HttpErrorKind::Timeout, "Timeout was reached");
    CountingTransport* raw = transport.get();
    HttpLlmClient client(local_config(), std::move(transport), [](std::chrono::milliseconds) {});
    const auto r = client.complete({"s", "u"});
    CHECK(raw->calls == 1);
    CHECK(r.error.find("timed out after 120s") != std::string::npos);
    CHECK(r.error.find("--timeout") != std::string::npos);
}

TEST_CASE("remote network failures keep retrying with backoff") {
    LlmConfig config;
    config.api_key = "k";
    config.api_url = std::string(kDefaultAnthropicUrl);
    config.model = "m";
    config.max_attempts = 3;
    auto transport = std::make_unique<CountingTransport>();
    transport->reply = transport_failure(HttpErrorKind::Connect, "Could not resolve host");
    CountingTransport* raw = transport.get();
    HttpLlmClient client(config, std::move(transport), [](std::chrono::milliseconds) {});
    const auto r = client.complete({"s", "u"});
    CHECK(raw->calls == 3);
    CHECK(r.error.find("cannot connect to https://api.anthropic.com") != std::string::npos);
}

TEST_CASE("describe_endpoint never includes the key") {
    LlmConfig config = local_config();
    config.api_key = "secret-key";
    const std::string text = describe_endpoint(config);
    CHECK(text.find("Local server") != std::string::npos);
    CHECK(text.find("http://localhost:11434") != std::string::npos);
    CHECK(text.find("secret-key") == std::string::npos);
}
