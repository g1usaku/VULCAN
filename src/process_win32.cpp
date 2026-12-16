// Windows process execution: CreateProcessW with escaped arguments, no cmd.exe.
#include "vulcan/process.hpp"

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>

#include <algorithm>
#include <mutex>
#include <thread>

namespace vulcan {
namespace {

class Handle {
public:
    explicit Handle(HANDLE h = nullptr) noexcept : h_(h) {}
    ~Handle() { reset(); }
    Handle(const Handle&) = delete;
    Handle& operator=(const Handle&) = delete;

    [[nodiscard]] HANDLE get() const noexcept { return h_; }
    void reset(HANDLE h = nullptr) noexcept {
        if (h_ != nullptr && h_ != INVALID_HANDLE_VALUE) CloseHandle(h_);
        h_ = h;
    }

private:
    HANDLE h_;
};

std::wstring utf8_to_wide(std::string_view text) {
    if (text.empty()) return {};
    const int length = MultiByteToWideChar(CP_UTF8, 0, text.data(), static_cast<int>(text.size()), nullptr, 0);
    if (length <= 0) return {};
    std::wstring out(static_cast<std::size_t>(length), L'\0');
    MultiByteToWideChar(CP_UTF8, 0, text.data(), static_cast<int>(text.size()), out.data(), length);
    return out;
}

}  // namespace

std::optional<std::filesystem::path> find_executable(std::string_view name) {
    if (name.empty()) return std::nullopt;
    const std::wstring wide = utf8_to_wide(name);
    if (name.find_first_of("/\\") != std::string_view::npos) {
        std::filesystem::path direct(wide);
        std::error_code ec;
        if (std::filesystem::is_regular_file(direct, ec)) return std::filesystem::absolute(direct, ec);
        return std::nullopt;
    }
    // Search PATH only (SearchPathW without a path would also search the current directory).
    DWORD needed = GetEnvironmentVariableW(L"PATH", nullptr, 0);
    if (needed == 0) return std::nullopt;
    std::wstring path_env(needed, L'\0');
    path_env.resize(GetEnvironmentVariableW(L"PATH", path_env.data(), needed));

    std::wstring_view dirs(path_env);
    const bool has_ext = std::filesystem::path(wide).has_extension();
    while (!dirs.empty()) {
        const auto sep = dirs.find(L';');
        const std::wstring_view dir = dirs.substr(0, sep);
        dirs = (sep == std::wstring_view::npos) ? std::wstring_view{} : dirs.substr(sep + 1);
        if (dir.empty()) continue;
        std::filesystem::path candidate = std::filesystem::path(std::wstring(dir)) / wide;
        if (!has_ext) candidate += L".exe";
        std::error_code ec;
        if (std::filesystem::is_regular_file(candidate, ec)) return candidate;
    }
    return std::nullopt;
}

ProcessResult run_process(const std::vector<std::string>& argv, const std::filesystem::path& working_dir,
                          std::chrono::seconds timeout, std::size_t max_output_bytes) {
    ProcessResult result;
    if (argv.empty()) {
        result.error = "empty argument vector";
        return result;
    }

    SECURITY_ATTRIBUTES sa{};
    sa.nLength = sizeof(sa);
    sa.bInheritHandle = TRUE;
    HANDLE raw_read = nullptr;
    HANDLE raw_write = nullptr;
    if (!CreatePipe(&raw_read, &raw_write, &sa, 0)) {
        result.error = "CreatePipe failed (" + std::to_string(GetLastError()) + ")";
        return result;
    }
    Handle read_end(raw_read);
    Handle write_end(raw_write);
    SetHandleInformation(read_end.get(), HANDLE_FLAG_INHERIT, 0);

    std::string command_line;
    for (const auto& arg : argv) {
        if (!command_line.empty()) command_line += ' ';
        command_line += quote_windows_argument(arg);
    }
    std::wstring wide_command = utf8_to_wide(command_line);
    const std::wstring application = utf8_to_wide(argv.front());

    // Restrict inheritance to exactly the pipe handle.
    SIZE_T attr_size = 0;
    InitializeProcThreadAttributeList(nullptr, 1, 0, &attr_size);
    std::vector<unsigned char> attr_storage(attr_size);
    auto* attributes = reinterpret_cast<LPPROC_THREAD_ATTRIBUTE_LIST>(attr_storage.data());
    if (!InitializeProcThreadAttributeList(attributes, 1, 0, &attr_size)) {
        result.error = "InitializeProcThreadAttributeList failed";
        return result;
    }
    HANDLE inherit[] = {write_end.get()};
    UpdateProcThreadAttribute(attributes, 0, PROC_THREAD_ATTRIBUTE_HANDLE_LIST, inherit, sizeof(inherit), nullptr,
                              nullptr);

    STARTUPINFOEXW si{};
    si.StartupInfo.cb = sizeof(si);
    si.StartupInfo.dwFlags = STARTF_USESTDHANDLES;
    si.StartupInfo.hStdInput = nullptr;
    si.StartupInfo.hStdOutput = write_end.get();
    si.StartupInfo.hStdError = write_end.get();
    si.lpAttributeList = attributes;

    PROCESS_INFORMATION pi{};
    const std::wstring dir = working_dir.wstring();
    const BOOL created = CreateProcessW(application.c_str(), wide_command.data(), nullptr, nullptr, TRUE,
                                        CREATE_NO_WINDOW | EXTENDED_STARTUPINFO_PRESENT, nullptr,
                                        dir.empty() ? nullptr : dir.c_str(), &si.StartupInfo, &pi);
    DeleteProcThreadAttributeList(attributes);
    if (!created) {
        result.error = "CreateProcessW failed (" + std::to_string(GetLastError()) + ") for " + argv.front();
        return result;
    }
    Handle process(pi.hProcess);
    Handle thread(pi.hThread);
    write_end.reset();  // the child owns the only write handle now
    result.launched = true;

    std::mutex output_mutex;
    std::thread reader([&] {
        char buffer[4096];
        DWORD read = 0;
        while (ReadFile(read_end.get(), buffer, sizeof(buffer), &read, nullptr) && read > 0) {
            std::lock_guard lock(output_mutex);
            const auto room = max_output_bytes > result.output.size() ? max_output_bytes - result.output.size() : 0;
            result.output.append(buffer, std::min<std::size_t>(read, room));
        }
    });

    const auto timeout_ms = static_cast<DWORD>(std::min<long long>(timeout.count() * 1000LL, 0x7FFFFFFFLL));
    if (WaitForSingleObject(process.get(), timeout_ms) == WAIT_TIMEOUT) {
        result.timed_out = true;
        TerminateProcess(process.get(), 1);
        WaitForSingleObject(process.get(), 5000);
    }
    if (result.timed_out) CancelIoEx(read_end.get(), nullptr);
    reader.join();

    DWORD exit_code = 0;
    GetExitCodeProcess(process.get(), &exit_code);
    result.exit_code = result.timed_out ? -1 : static_cast<int>(exit_code);
    return result;
}

}  // namespace vulcan
