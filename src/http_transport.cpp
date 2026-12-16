// Platform-independent helpers for the HTTP transport.
#include "vulcan/http_transport.hpp"

#include <algorithm>
#include <cctype>
#include <charconv>
#include <string>

namespace vulcan {

bool is_safe_header_value(std::string_view value) noexcept {
    return value.find_first_of(std::string_view("\r\n\0", 3)) == std::string_view::npos;
}

namespace {

constexpr std::string_view kHttps = "https://";
constexpr std::string_view kHttp = "http://";

std::string lowercase(std::string_view text) {
    std::string lowered(text);
    std::transform(lowered.begin(), lowered.end(), lowered.begin(),
                   [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
    return lowered;
}

/// `rest` is everything after the scheme. True when the authority is exactly a
/// loopback host (optionally with a port) and carries no userinfo.
bool authority_is_loopback(std::string_view rest) {
    if (const auto at = rest.find('@'); at != std::string_view::npos && at < rest.find('/')) return false;
    for (std::string_view host : {"localhost", "127.0.0.1", "[::1]"}) {
        if (rest.starts_with(host)) {
            const std::string_view after = rest.substr(host.size());
            if (after.empty() || after.front() == ':' || after.front() == '/' || after.front() == '?') return true;
        }
    }
    return false;
}

}  // namespace

bool is_allowed_url(std::string_view url) {
    const std::string lowered = lowercase(url);
    if (!is_safe_header_value(lowered) || lowered.find(' ') != std::string::npos) return false;

    if (lowered.starts_with(kHttps)) return lowered.size() > kHttps.size();
    if (!lowered.starts_with(kHttp)) return false;

    // Plain HTTP only to the local machine (e.g. a local OpenAI-compatible server).
    return authority_is_loopback(std::string_view(lowered).substr(kHttp.size()));
}

bool is_loopback_url(std::string_view url) {
    const std::string lowered = lowercase(url);
    if (!is_allowed_url(lowered)) return false;
    const std::size_t scheme = lowered.starts_with(kHttps) ? kHttps.size() : kHttp.size();
    return authority_is_loopback(std::string_view(lowered).substr(scheme));
}

std::optional<int> parse_retry_after(std::string_view value) {
    const auto first = value.find_first_not_of(" \t");
    if (first == std::string_view::npos) return std::nullopt;
    value = value.substr(first);
    const auto last = value.find_last_not_of(" \t\r\n");
    value = value.substr(0, last + 1);

    int seconds = 0;
    const auto [ptr, ec] = std::from_chars(value.data(), value.data() + value.size(), seconds);
    if (ec != std::errc{} || ptr != value.data() + value.size() || seconds < 0) return std::nullopt;
    return seconds;
}

}  // namespace vulcan
