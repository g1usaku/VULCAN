// Native WinHTTP-based HTTPS transport for Windows (MSVC and MinGW).
#include "vulcan/http_transport.hpp"

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <winhttp.h>

#include <memory>
#include <string>
#include <vector>

namespace vulcan {
namespace {

struct WinHttpHandleDeleter {
    void operator()(HINTERNET handle) const noexcept {
        if (handle != nullptr) WinHttpCloseHandle(handle);
    }
};
using WinHttpHandle = std::unique_ptr<void, WinHttpHandleDeleter>;

std::wstring utf8_to_wide(std::string_view text) {
    if (text.empty()) return {};
    const int length = MultiByteToWideChar(CP_UTF8, 0, text.data(), static_cast<int>(text.size()), nullptr, 0);
    if (length <= 0) return {};
    std::wstring out(static_cast<std::size_t>(length), L'\0');
    MultiByteToWideChar(CP_UTF8, 0, text.data(), static_cast<int>(text.size()), out.data(), length);
    return out;
}

std::string wide_to_utf8(std::wstring_view text) {
    if (text.empty()) return {};
    const int length =
        WideCharToMultiByte(CP_UTF8, 0, text.data(), static_cast<int>(text.size()), nullptr, 0, nullptr, nullptr);
    if (length <= 0) return {};
    std::string out(static_cast<std::size_t>(length), '\0');
    WideCharToMultiByte(CP_UTF8, 0, text.data(), static_cast<int>(text.size()), out.data(), length, nullptr,
                        nullptr);
    return out;
}

std::string last_error(std::string_view what) {
    return std::string(what) + " failed (WinHTTP error " + std::to_string(GetLastError()) + ")";
}

HttpErrorKind classify(DWORD code) {
    switch (code) {
        case ERROR_WINHTTP_CANNOT_CONNECT:
        case ERROR_WINHTTP_NAME_NOT_RESOLVED: return HttpErrorKind::Connect;
        case ERROR_WINHTTP_TIMEOUT: return HttpErrorKind::Timeout;
        default: return HttpErrorKind::Other;
    }
}

class WinHttpTransport final : public IHttpTransport {
public:
    HttpResponse post(const HttpRequest& request) override {
        HttpResponse response;
        if (!is_allowed_url(request.url)) {
            response.error = "refusing non-HTTPS or malformed URL";
            return response;
        }

        std::wstring url = utf8_to_wide(request.url);
        URL_COMPONENTS parts{};
        parts.dwStructSize = sizeof(parts);
        parts.dwHostNameLength = static_cast<DWORD>(-1);
        parts.dwUrlPathLength = static_cast<DWORD>(-1);
        parts.dwExtraInfoLength = static_cast<DWORD>(-1);
        parts.dwSchemeLength = static_cast<DWORD>(-1);
        if (!WinHttpCrackUrl(url.c_str(), static_cast<DWORD>(url.size()), 0, &parts)) {
            response.error = last_error("WinHttpCrackUrl");
            return response;
        }
        const std::wstring host(parts.lpszHostName, parts.dwHostNameLength);
        std::wstring path(parts.lpszUrlPath, parts.dwUrlPathLength);
        if (parts.lpszExtraInfo != nullptr) path.append(parts.lpszExtraInfo, parts.dwExtraInfoLength);
        if (path.empty()) path = L"/";
        const bool secure = parts.nScheme == INTERNET_SCHEME_HTTPS;

        WinHttpHandle session(WinHttpOpen(L"vulcan-cpp/0.1", WINHTTP_ACCESS_TYPE_AUTOMATIC_PROXY,
                                          WINHTTP_NO_PROXY_NAME, WINHTTP_NO_PROXY_BYPASS, 0));
        if (!session) {
            // WINHTTP_ACCESS_TYPE_AUTOMATIC_PROXY needs Windows 8.1+; fall back to the default proxy.
            session.reset(WinHttpOpen(L"vulcan-cpp/0.1", WINHTTP_ACCESS_TYPE_DEFAULT_PROXY,
                                      WINHTTP_NO_PROXY_NAME, WINHTTP_NO_PROXY_BYPASS, 0));
        }
        if (!session) {
            response.error = last_error("WinHttpOpen");
            return response;
        }

        const int timeout_ms = static_cast<int>(request.timeout.count() * 1000);
        WinHttpSetTimeouts(session.get(), timeout_ms, 30000, timeout_ms, timeout_ms);

        WinHttpHandle connection(WinHttpConnect(session.get(), host.c_str(), parts.nPort, 0));
        if (!connection) {
            response.error = last_error("WinHttpConnect");
            return response;
        }

        WinHttpHandle req(WinHttpOpenRequest(connection.get(), L"POST", path.c_str(), nullptr,
                                             WINHTTP_NO_REFERER, WINHTTP_DEFAULT_ACCEPT_TYPES,
                                             secure ? WINHTTP_FLAG_SECURE : 0));
        if (!req) {
            response.error = last_error("WinHttpOpenRequest");
            return response;
        }

        DWORD no_redirects = WINHTTP_DISABLE_REDIRECTS;
        WinHttpSetOption(req.get(), WINHTTP_OPTION_DISABLE_FEATURE, &no_redirects, sizeof(no_redirects));

        std::wstring header_block;
        for (const auto& [name, value] : request.headers) {
            if (!is_safe_header_value(name) || !is_safe_header_value(value)) {
                response.error = "refusing header containing CR/LF";
                return response;
            }
            header_block += utf8_to_wide(name) + L": " + utf8_to_wide(value) + L"\r\n";
        }

        const BOOL sent = WinHttpSendRequest(
            req.get(), header_block.empty() ? WINHTTP_NO_ADDITIONAL_HEADERS : header_block.c_str(),
            header_block.empty() ? 0 : static_cast<DWORD>(-1L),
            request.body.empty() ? WINHTTP_NO_REQUEST_DATA : const_cast<char*>(request.body.data()),
            static_cast<DWORD>(request.body.size()), static_cast<DWORD>(request.body.size()), 0);
        if (!sent) {
            const DWORD code = GetLastError();
            response.error = last_error("WinHttpSendRequest");
            response.error_kind = classify(code);
            return response;
        }
        if (!WinHttpReceiveResponse(req.get(), nullptr)) {
            const DWORD code = GetLastError();
            response.error = last_error("WinHttpReceiveResponse");
            response.error_kind = classify(code);
            return response;
        }

        DWORD status = 0;
        DWORD status_size = sizeof(status);
        if (!WinHttpQueryHeaders(req.get(), WINHTTP_QUERY_STATUS_CODE | WINHTTP_QUERY_FLAG_NUMBER,
                                 WINHTTP_HEADER_NAME_BY_INDEX, &status, &status_size, WINHTTP_NO_HEADER_INDEX)) {
            response.error = last_error("WinHttpQueryHeaders");
            return response;
        }
        response.status = static_cast<long>(status);

        wchar_t retry_after[64] = {};
        DWORD retry_size = sizeof(retry_after);
        if (WinHttpQueryHeaders(req.get(), WINHTTP_QUERY_RETRY_AFTER, WINHTTP_HEADER_NAME_BY_INDEX, retry_after,
                                &retry_size, WINHTTP_NO_HEADER_INDEX)) {
            response.retry_after_seconds = parse_retry_after(wide_to_utf8(retry_after));
        }

        std::vector<char> buffer;
        while (true) {
            DWORD available = 0;
            if (!WinHttpQueryDataAvailable(req.get(), &available)) {
                response.error = last_error("WinHttpQueryDataAvailable");
                return response;
            }
            if (available == 0) break;
            buffer.resize(available);
            DWORD read = 0;
            if (!WinHttpReadData(req.get(), buffer.data(), available, &read)) {
                response.error = last_error("WinHttpReadData");
                return response;
            }
            response.body.append(buffer.data(), read);
        }

        response.transport_ok = true;
        return response;
    }
};

}  // namespace

std::unique_ptr<IHttpTransport> make_default_transport() { return std::make_unique<WinHttpTransport>(); }

}  // namespace vulcan
