// Stage 4: directory scanning, exclude patterns and output-path mirroring.
#include "vulcan/batch_runner.hpp"

#include "vulcan/language_detector.hpp"

#include <algorithm>
#include <cctype>
#include <map>

namespace vulcan {
namespace {

namespace fs = std::filesystem;

std::string normalize_pattern(std::string_view raw) {
    std::string pattern(raw);
    std::replace(pattern.begin(), pattern.end(), '\\', '/');
    while (pattern.starts_with("./")) pattern.erase(0, 2);
    while (pattern.size() > 1 && pattern.ends_with('/')) pattern.pop_back();
    return pattern;
}

std::vector<std::string> split_components(const std::string& path) {
    std::vector<std::string> parts;
    std::size_t start = 0;
    while (start <= path.size()) {
        const std::size_t slash = path.find('/', start);
        const std::size_t end = slash == std::string::npos ? path.size() : slash;
        if (end > start) parts.emplace_back(path.substr(start, end - start));
        if (slash == std::string::npos) break;
        start = slash + 1;
    }
    return parts;
}

std::string lowercase(std::string text) {
    std::transform(text.begin(), text.end(), text.begin(),
                   [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
    return text;
}

fs::path canonical_or_absolute(const fs::path& path) {
    std::error_code ec;
    fs::path result = fs::weakly_canonical(path, ec);
    if (ec) result = fs::absolute(path, ec);
    return result.lexically_normal();
}

}  // namespace

bool is_supported_source(const fs::path& path) { return detect_by_extension(path) != SourceLanguage::Auto; }

bool glob_match(std::string_view pattern, std::string_view text) {
    while (!pattern.empty()) {
        if (pattern.starts_with("**")) {
            std::string_view rest = pattern.substr(2);
            // "**/" may also match zero directories.
            if (rest.starts_with('/') && glob_match(rest.substr(1), text)) return true;
            for (std::size_t i = 0; i <= text.size(); ++i) {
                if (glob_match(rest, text.substr(i))) return true;
            }
            return false;
        }
        if (pattern.front() == '*') {
            const std::string_view rest = pattern.substr(1);
            for (std::size_t i = 0; i <= text.size(); ++i) {
                if (glob_match(rest, text.substr(i))) return true;
                if (i < text.size() && text[i] == '/') break;
            }
            return false;
        }
        if (text.empty()) return false;
        if (pattern.front() == '?') {
            if (text.front() == '/') return false;
        } else if (pattern.front() != text.front()) {
            return false;
        }
        pattern.remove_prefix(1);
        text.remove_prefix(1);
    }
    return text.empty();
}

bool is_excluded(const fs::path& relative, const std::vector<std::string>& patterns) {
    const std::string rel = relative.generic_string();
    const std::vector<std::string> parts = split_components(rel);
    for (const std::string& raw : patterns) {
        const std::string pattern = normalize_pattern(raw);
        if (pattern.empty() || pattern == "/") continue;
        if (pattern.find('/') == std::string::npos) {
            for (const std::string& part : parts) {
                if (glob_match(pattern, part)) return true;
            }
            continue;
        }
        // Path pattern: match the whole path or any leading directory of it.
        std::string prefix;
        for (const std::string& part : parts) {
            prefix += prefix.empty() ? part : "/" + part;
            if (glob_match(pattern, prefix)) return true;
        }
    }
    return false;
}

fs::path mirror_output_path(const fs::path& relative, const fs::path& output_dir, bool keep_extension) {
    fs::path mirrored = output_dir / relative;
    if (keep_extension) {
        mirrored += ".cpp";
    } else {
        mirrored.replace_extension(".cpp");
    }
    return mirrored.lexically_normal();
}

ScanResult scan_directory(const fs::path& input_dir, const fs::path& output_dir, const ScanOptions& options) {
    ScanResult result;
    std::error_code ec;
    if (!fs::is_directory(input_dir, ec)) {
        result.error = "input directory does not exist or is not a directory: " + input_dir.string();
        return result;
    }

    std::vector<std::string> patterns = options.excludes;
    if (options.use_default_excludes) {
        for (const std::string_view name : kDefaultExcludes) patterns.emplace_back(name);
    }
    const fs::path output_root = canonical_or_absolute(output_dir);

    fs::recursive_directory_iterator it(input_dir, fs::directory_options::skip_permission_denied, ec);
    if (ec) {
        result.error = "cannot read input directory " + input_dir.string() + ": " + ec.message();
        return result;
    }
    for (const fs::recursive_directory_iterator end; it != end; it.increment(ec)) {
        if (ec) break;
        const fs::directory_entry& entry = *it;
        const fs::path relative = entry.path().lexically_relative(input_dir);

        std::error_code status_ec;
        if (entry.is_symlink(status_ec)) {
            // Never followed: a link could point outside the tree or form a loop.
            if (is_supported_source(entry.path()) && !is_excluded(relative, patterns)) {
                result.skipped.push_back(relative.generic_string() + ": symbolic link not followed");
            }
            continue;
        }
        if (entry.is_directory(status_ec)) {
            if (is_excluded(relative, patterns) || canonical_or_absolute(entry.path()) == output_root) {
                it.disable_recursion_pending();
            }
            continue;
        }
        if (!entry.is_regular_file(status_ec) || !is_supported_source(entry.path())) continue;
        if (is_excluded(relative, patterns)) continue;
        result.files.push_back({entry.path(), relative, mirror_output_path(relative, output_dir)});
    }
    if (ec) result.skipped.push_back(input_dir.string() + ": directory walk stopped early: " + ec.message());

    std::sort(result.files.begin(), result.files.end(), [](const BatchFile& a, const BatchFile& b) {
        return a.relative.generic_string() < b.relative.generic_string();
    });

    // Two sources mapping to one .cpp (a.py + a.rb, or case-only differences on
    // case-insensitive file systems) keep their extension: a.py.cpp, a.rb.cpp.
    std::map<std::string, std::vector<std::size_t>> by_output;
    for (std::size_t i = 0; i < result.files.size(); ++i) {
        by_output[lowercase(result.files[i].output.generic_string())].push_back(i);
    }
    for (const auto& [key, indices] : by_output) {
        if (indices.size() < 2) continue;
        for (const std::size_t i : indices) {
            result.files[i].output = mirror_output_path(result.files[i].relative, output_dir, true);
        }
    }
    return result;
}

}  // namespace vulcan
