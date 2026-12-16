#include "test_framework.hpp"
#include "vulcan/json.hpp"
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

class ScriptedTransport final : public IHttpTransport {
public:
    std::deque<HttpResponse> responses;
    std::vector<HttpRequest> requests;

    HttpResponse post(const HttpRequest& request) override {
        requests.push_back(request);
        if (responses.empty()) return {};
        HttpResponse r = responses.front();
        responses.pop_front();
        return r;
    }
};

HttpResponse ok(std::string body) {
    HttpResponse r;
    r.transport_ok = true;
    r.status = 200;
    r.body = std::move(body);
    return r;
}

HttpResponse status(long code, std::optional<int> retry_after = std::nullopt) {
    HttpResponse r;
    r.transport_ok = true;
    r.status = code;
    r.body = R"({"error":{"message":"boom"}})";
    r.retry_after_seconds = retry_after;
    return r;
}

LlmConfig anthropic_config() {
    LlmConfig c;
    c.api_key = "test-key";
    c.api_url = std::string(kDefaultAnthropicUrl);
    c.model = "claude-test";
    c.format = ApiFormat::Anthropic;
    return c;
}

const std::string kAnthropicReply =
    R"({"content":[{"type":"text","text":"```cpp\nint main(){}\n```"}],"stop_reason":"end_turn"})";

}  // namespace

TEST_CASE("load_llm_config requires an API key") {
    const auto r = load_llm_config(env_from({}));
    CHECK(!r.config.has_value());
    CHECK(r.error.find("VULCAN_API_KEY") != std::string::npos);
}

TEST_CASE("load_llm_config defaults to the Anthropic Messages API") {
    const auto r = load_llm_config(env_from({{"VULCAN_API_KEY", "k"}}));
    REQUIRE(r.config.has_value());
    CHECK(r.config->api_url == kDefaultAnthropicUrl);
    CHECK(r.config->format == ApiFormat::Anthropic);
    CHECK(r.config->model == kDefaultAnthropicModel);
}

TEST_CASE("load_llm_config infers OpenAI format and requires a model") {
    const auto missing = load_llm_config(
        env_from({{"VULCAN_API_KEY", "k"}, {"VULCAN_API_URL", "https://api.openai.com/v1/chat/completions"}}));
    CHECK(!missing.config.has_value());

    const auto r = load_llm_config(env_from({{"VULCAN_API_KEY", "k"},
                                             {"VULCAN_API_URL", "https://api.openai.com/v1/chat/completions"},
                                             {"VULCAN_MODEL", "gpt-x"}}));
    REQUIRE(r.config.has_value());
    CHECK(r.config->format == ApiFormat::OpenAI);
}

TEST_CASE("load_llm_config validates URL, key and format override") {
    CHECK(!load_llm_config(env_from({{"VULCAN_API_KEY", "k"}, {"VULCAN_API_URL", "http://evil.com/v1"}}))
               .config.has_value());
    CHECK(!load_llm_config(env_from({{"VULCAN_API_KEY", "k\r\nX: y"}})).config.has_value());
    CHECK(!load_llm_config(env_from({{"VULCAN_API_KEY", "k"}, {"VULCAN_API_FORMAT", "soap"}})).config.has_value());
    const auto r = load_llm_config(env_from({{"VULCAN_API_KEY", "k"},
                                             {"VULCAN_API_URL", "https://gateway.example.com/llm"},
                                             {"VULCAN_API_FORMAT", "anthropic"}}));
    REQUIRE(r.config.has_value());
    CHECK(r.config->format == ApiFormat::Anthropic);
}

TEST_CASE("infer_api_format recognises Anthropic URLs") {
    CHECK(infer_api_format("https://api.anthropic.com/v1/messages") == ApiFormat::Anthropic);
    CHECK(infer_api_format("https://proxy.local/v1/messages/") == ApiFormat::Anthropic);
    CHECK(infer_api_format("http://localhost:11434/v1/chat/completions") == ApiFormat::OpenAI);
}

TEST_CASE("Anthropic request has the right headers and a valid JSON body") {
    const auto req = llm_detail::build_http_request(anthropic_config(), {"sys \"quoted\"", "user\nline"});
    bool has_key = false, has_version = false;
    for (const auto& [name, value] : req.headers) {
        if (name == "x-api-key") has_key = value == "test-key";
        if (name == "anthropic-version") has_version = value == kAnthropicVersion;
    }
    CHECK(has_key);
    CHECK(has_version);
    const auto body = json::parse(req.body);
    REQUIRE(body.has_value());
    CHECK(body->find("model")->as_string() == "claude-test");
    CHECK(body->find("system")->as_string() == "sys \"quoted\"");
    CHECK(body->find("messages")->at(0)->find("content")->as_string() == "user\nline");
}

TEST_CASE("OpenAI request uses a bearer token and system message") {
    LlmConfig c = anthropic_config();
    c.format = ApiFormat::OpenAI;
    const auto req = llm_detail::build_http_request(c, {"sys", "usr"});
    bool bearer = false;
    for (const auto& [name, value] : req.headers) bearer |= (name == "Authorization" && value == "Bearer test-key");
    CHECK(bearer);
    const auto body = json::parse(req.body);
    REQUIRE(body.has_value());
    CHECK(body->find("messages")->at(0)->find("role")->as_string() == "system");
}

TEST_CASE("parse_response_text handles both formats") {
    std::string error;
    CHECK(llm_detail::parse_response_text(ApiFormat::Anthropic, kAnthropicReply, error) ==
          std::optional<std::string>("```cpp\nint main(){}\n```"));
    CHECK(llm_detail::parse_response_text(ApiFormat::OpenAI,
                                          R"({"choices":[{"message":{"role":"assistant","content":"hi"}}]})",
                                          error) == std::optional<std::string>("hi"));
    CHECK(!llm_detail::parse_response_text(ApiFormat::OpenAI, "{}", error).has_value());
    CHECK(!llm_detail::parse_response_text(ApiFormat::Anthropic, "not json", error).has_value());
}

TEST_CASE("backoff grows exponentially, is capped and honours Retry-After") {
    LlmConfig c = anthropic_config();
    c.initial_backoff = std::chrono::milliseconds{100};
    c.max_backoff = std::chrono::milliseconds{1000};
    CHECK(llm_detail::backoff_delay(c, 1, std::nullopt, 1.0).count() == 100);
    CHECK(llm_detail::backoff_delay(c, 3, std::nullopt, 1.0).count() == 400);
    CHECK(llm_detail::backoff_delay(c, 3, std::nullopt, 0.0).count() == 200);
    CHECK(llm_detail::backoff_delay(c, 10, std::nullopt, 1.0).count() == 1000);
    CHECK(llm_detail::backoff_delay(c, 1, 0, 1.0).count() == 0);
    CHECK(llm_detail::backoff_delay(c, 1, 60, 1.0).count() == 1000);
}

TEST_CASE("client retries transient failures then succeeds") {
    auto transport = std::make_unique<ScriptedTransport>();
    auto* t = transport.get();
    t->responses = {status(529), HttpResponse{}, status(429, 1), ok(kAnthropicReply)};
    std::vector<std::chrono::milliseconds> sleeps;
    HttpLlmClient client(anthropic_config(), std::move(transport),
                         [&](std::chrono::milliseconds d) { sleeps.push_back(d); });
    const auto r = client.complete({"s", "u"});
    CHECK(r.ok);
    CHECK(r.attempts == 4);
    CHECK(sleeps.size() == 3);
    CHECK(sleeps.back().count() == 1000);  // Retry-After: 1
}

TEST_CASE("client fails fast on non-retryable status and never leaks the key") {
    auto transport = std::make_unique<ScriptedTransport>();
    transport->responses = {status(401), ok(kAnthropicReply)};
    int sleeps = 0;
    HttpLlmClient client(anthropic_config(), std::move(transport), [&](auto) { ++sleeps; });
    const auto r = client.complete({"s", "u"});
    CHECK(!r.ok);
    CHECK(r.attempts == 1);
    CHECK(sleeps == 0);
    CHECK(r.http_status == 401);
    CHECK(r.error.find("boom") != std::string::npos);
    CHECK(r.error.find("test-key") == std::string::npos);
}

TEST_CASE("client gives up after max_attempts") {
    auto transport = std::make_unique<ScriptedTransport>();
    transport->responses = {status(500), status(500), status(500), status(500)};
    LlmConfig c = anthropic_config();
    c.max_attempts = 3;
    HttpLlmClient client(c, std::move(transport), [](auto) {});
    const auto r = client.complete({"s", "u"});
    CHECK(!r.ok);
    CHECK(r.attempts == 3);
}
