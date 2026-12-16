#pragma once
// Platform HTTP(S) transport abstraction.
// Windows: WinHTTP (src/http_transport_winhttp.cpp). POSIX: libcurl (src/http_transport_curl.cpp).

#include <chrono>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace vulcan {

struct HttpRequest {
    std::string url;
    std::vector<std::pair<std::string, std::string>> headers;
    std::string body;
    std::chrono::seconds timeout{120};
};

/// Classification of a transport-level failure (HttpResponse::transport_ok == false).
enum class HttpErrorKind {
    None,     ///< No transport failure.
    Connect,  ///< DNS resolution failed or the connection was refused (server not running).
    Timeout,  ///< The request exceeded HttpRequest::timeout.
    Other,    ///< TLS, protocol or any other transport failure.
};

struct HttpResponse {
    bool transport_ok = false;              ///< false: DNS/TLS/connection/timeout failure
    HttpErrorKind error_kind = HttpErrorKind::None;  ///< Set when transport_ok is false
    long status = 0;                        ///< HTTP status code when transport_ok
    std::string body;
    std::string error;                      ///< Transport error description
    std::optional<int> retry_after_seconds; ///< Parsed Retry-After header (delta-seconds form)
};

class IHttpTransport {
public:
    virtual ~IHttpTransport() = default;
    [[nodiscard]] virtual HttpResponse post(const HttpRequest& request) = 0;
};

/// Creates the native transport for the current platform.
[[nodiscard]] std::unique_ptr<IHttpTransport> make_default_transport();

/// True when the value contains no CR/LF/NUL characters (prevents header injection).
[[nodiscard]] bool is_safe_header_value(std::string_view value) noexcept;

/// Allows https:// URLs, and http:// only for localhost / 127.0.0.1 / [::1].
[[nodiscard]] bool is_allowed_url(std::string_view url);

/// True for http(s) URLs whose host is localhost, 127.0.0.1 or [::1], i.e. a
/// local inference server (llama.cpp, Ollama, LM Studio) on this machine.
[[nodiscard]] bool is_loopback_url(std::string_view url);

/// Parses the delta-seconds form of a Retry-After header value.
[[nodiscard]] std::optional<int> parse_retry_after(std::string_view value);

}  // namespace vulcan
