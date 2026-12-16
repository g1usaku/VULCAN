#include "vulcan/file_io.hpp"

#include <fstream>
#include <sstream>

namespace vulcan {

std::string read_source_file(const std::filesystem::path& path, std::string& content) {
    std::error_code ec;
    const auto status = std::filesystem::status(path, ec);
    if (ec || !std::filesystem::exists(status)) return "input file does not exist: " + path.string();
    if (!std::filesystem::is_regular_file(status)) return "input is not a regular file: " + path.string();
    const auto size = std::filesystem::file_size(path, ec);
    if (ec) return "cannot determine input size: " + path.string();
    if (size > kMaxInputBytes) return "input file exceeds the 1 MiB limit: " + path.string();

    std::ifstream in(path, std::ios::binary);
    if (!in) return "cannot open input file: " + path.string();
    std::ostringstream buffer;
    buffer << in.rdbuf();
    content = buffer.str();
    return {};
}

std::string write_text_file(const std::filesystem::path& path, std::string_view content, bool create_parents) {
    if (create_parents && path.has_parent_path()) {
        std::error_code ec;
        std::filesystem::create_directories(path.parent_path(), ec);
        if (ec) return "cannot create directory " + path.parent_path().string() + ": " + ec.message();
    }
    std::ofstream out(path, std::ios::binary | std::ios::trunc);
    if (!out) return "cannot open output file: " + path.string();
    out.write(content.data(), static_cast<std::streamsize>(content.size()));
    if (!out) return "failed to write output file: " + path.string();
    return {};
}

}  // namespace vulcan
