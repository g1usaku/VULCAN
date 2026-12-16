#pragma once
// Shell-free child-process execution with captured output and a timeout.
// POSIX: fork + execv (src/process_posix.cpp). Windows: CreateProcessW (src/process_win32.cpp).

#include <chrono>
#include <filesystem>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace vulcan {

struct ProcessResult {
    bool launched = false;   ///< false when the executable could not be started
    int exit_code = -1;
    bool timed_out = false;  ///< the child was killed after the timeout
    std::string output;      ///< combined stdout + stderr
    std::string error;       ///< launch error description
};

/// Runs `argv[0]` (an absolute executable path) with the remaining arguments
/// passed verbatim — never through a shell — inside `working_dir`.
/// Output beyond `max_output_bytes` is discarded.
[[nodiscard]] ProcessResult run_process(const std::vector<std::string>& argv,
                                        const std::filesystem::path& working_dir,
                                        std::chrono::seconds timeout,
                                        std::size_t max_output_bytes = 1 << 20);

/// Searches PATH for an executable (adds .exe on Windows). Names containing
/// path separators are checked directly instead of searched.
[[nodiscard]] std::optional<std::filesystem::path> find_executable(std::string_view name);

/// Windows command-line quoting following the CommandLineToArgvW rules.
/// Exposed on every platform so it can be unit-tested.
[[nodiscard]] std::string quote_windows_argument(std::string_view argument);

}  // namespace vulcan
