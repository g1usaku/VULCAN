// libcurl-based HTTPS transport for Linux and macOS.
#include "vulcan/http_transport.hpp"

#include <curl/curl.h>

#include <memory>
#include <mutex>
#include <string>

namespace vulcan {
namespace {

void ensure_global_init() {
    static std::once_flag flag;
    std::call_once(flag, [] { curl_global_init(CURL_GLOBAL_DEFAULT); });
}

struct CurlEasyDeleter {
    void operator()(CURL* handle) const noexcept { curl_easy_cleanup(handle); }
};
struct CurlSlistDeleter {
    void operator()(curl_slist* list) const noexcept { curl_slist_free_all(list); }
};

using CurlEasy = std::unique_ptr<CURL, CurlEasyDeleter>;
using CurlSlist = std::unique_ptr<curl_slist, CurlSlistDeleter>;

std::size_t write_body(char* data, std::size_t size, std::size_t nmemb, void* userdata) {
    auto* body = static_cast<std::string*>(userdata);
    body->append(data, size * nmemb);
    return size * nmemb;
}

std::size_t read_header(char* data, std::size_t size, std::size_t nitems, void* userdata) {
    auto* response = static_cast<HttpResponse*>(userdata);
    const std::string_view line(data, size * nitems);
    constexpr std::string_view kName = "retry-after:";
    if (line.size() > kName.size()) {
        bool match = true;
        for (std::size_t i = 0; i < kName.size(); ++i) {
            const char c = static_cast<char>(line[i] | 0x20);  // ASCII lowercase
            if (c != kName[i]) {
                match = false;
                break;
            }
        }
        if (match) response->retry_after_seconds = parse_retry_after(line.substr(kName.size()));
    }
    return size * nitems;
}

class CurlTransport final : public IHttpTransport {
public:
    CurlTransport() { ensure_global_init(); }

    HttpResponse post(const HttpRequest& request) override {
        HttpResponse response;
        if (!is_allowed_url(request.url)) {
            response.error = "refusing non-HTTPS or malformed URL";
            response.error_kind = HttpErrorKind::Other;
            return response;
        }

        CurlEasy curl(curl_easy_init());
        if (!curl) {
            response.error = "curl_easy_init failed";
            return response;
        }

        CurlSlist headers;
        for (const auto& [name, value] : request.headers) {
            if (!is_safe_header_value(name) || !is_safe_header_value(value)) {
                response.error = "refusing header containing CR/LF";
                return response;
            }
            const std::string line = name + ": " + value;
            curl_slist* appended = curl_slist_append(headers.get(), line.c_str());
            if (appended == nullptr) {
                response.error = "curl_slist_append failed";
                return response;
            }
            (void)headers.release();
            headers.reset(appended);
        }

        CURL* h = curl.get();
        curl_easy_setopt(h, CURLOPT_URL, request.url.c_str());
#if LIBCURL_VERSION_NUM >= 0x075500  // 7.85.0
        curl_easy_setopt(h, CURLOPT_PROTOCOLS_STR, "http,https");
#else
        curl_easy_setopt(h, CURLOPT_PROTOCOLS, static_cast<long>(CURLPROTO_HTTP | CURLPROTO_HTTPS));
#endif
        curl_easy_setopt(h, CURLOPT_FOLLOWLOCATION, 0L);
        curl_easy_setopt(h, CURLOPT_NOSIGNAL, 1L);
        curl_easy_setopt(h, CURLOPT_SSL_VERIFYPEER, 1L);
        curl_easy_setopt(h, CURLOPT_SSL_VERIFYHOST, 2L);
        curl_easy_setopt(h, CURLOPT_HTTPHEADER, headers.get());
        curl_easy_setopt(h, CURLOPT_POSTFIELDS, request.body.c_str());
        curl_easy_setopt(h, CURLOPT_POSTFIELDSIZE_LARGE, static_cast<curl_off_t>(request.body.size()));
        curl_easy_setopt(h, CURLOPT_CONNECTTIMEOUT, 30L);
        curl_easy_setopt(h, CURLOPT_TIMEOUT, static_cast<long>(request.timeout.count()));
        curl_easy_setopt(h, CURLOPT_WRITEFUNCTION, &write_body);
        curl_easy_setopt(h, CURLOPT_WRITEDATA, &response.body);
        curl_easy_setopt(h, CURLOPT_HEADERFUNCTION, &read_header);
        curl_easy_setopt(h, CURLOPT_HEADERDATA, &response);
        curl_easy_setopt(h, CURLOPT_USERAGENT, "vulcan-cpp/0.1");

        const CURLcode rc = curl_easy_perform(h);
        if (rc != CURLE_OK) {
            response.error = curl_easy_strerror(rc);
            switch (rc) {
                case CURLE_COULDNT_RESOLVE_HOST:
                case CURLE_COULDNT_CONNECT: response.error_kind = HttpErrorKind::Connect; break;
                case CURLE_OPERATION_TIMEDOUT: response.error_kind = HttpErrorKind::Timeout; break;
                default: response.error_kind = HttpErrorKind::Other; break;
            }
            return response;
        }
        curl_easy_getinfo(h, CURLINFO_RESPONSE_CODE, &response.status);
        response.transport_ok = true;
        return response;
    }
};

}  // namespace

std::unique_ptr<IHttpTransport> make_default_transport() { return std::make_unique<CurlTransport>(); }

}  // namespace vulcan
