// Platform-independent process helpers.
#include "vulcan/process.hpp"

namespace vulcan {

ProcessResult run_process(const std::vector<std::string>& argv, const std::filesystem::path& working_dir,
                          std::chrono::seconds timeout, std::size_t max_output_bytes) {
    ProcessSpec spec;
    spec.argv = argv;
    spec.working_dir = working_dir;
    spec.timeout = timeout;
    spec.max_output_bytes = max_output_bytes;
    return run_process(spec);
}

std::string quote_windows_argument(std::string_view argument) {
    if (!argument.empty() && argument.find_first_of(" \t\n\v\"") == std::string_view::npos) {
        return std::string(argument);
    }
    std::string out = "\"";
    std::size_t backslashes = 0;
    for (const char c : argument) {
        if (c == '\\') {
            ++backslashes;
        } else if (c == '"') {
            out.append(backslashes * 2 + 1, '\\');  // escape preceding backslashes and the quote
            out += '"';
            backslashes = 0;
        } else {
            out.append(backslashes, '\\');
            out += c;
            backslashes = 0;
        }
    }
    out.append(backslashes * 2, '\\');  // backslashes before the closing quote must be doubled
    out += '"';
    return out;
}

}  // namespace vulcan
