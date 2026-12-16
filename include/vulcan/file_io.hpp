#pragma once
// Validated reading of source files and writing of generated C++ files.

#include <cstdint>
#include <filesystem>
#include <string>
#include <string_view>

namespace vulcan {

/// Largest source file VULCAN will translate.
inline constexpr std::uintmax_t kMaxInputBytes = 1024 * 1024;  // 1 MiB

/// Reads `path` into `content` after checking that it is an existing regular
/// file no larger than kMaxInputBytes. Returns an error message, or empty on success.
[[nodiscard]] std::string read_source_file(const std::filesystem::path& path, std::string& content);

/// Writes (truncates) `path`. With `create_parents`, missing parent
/// directories are created first. Returns an error message, or empty on success.
[[nodiscard]] std::string write_text_file(const std::filesystem::path& path, std::string_view content,
                                          bool create_parents = false);

}  // namespace vulcan
