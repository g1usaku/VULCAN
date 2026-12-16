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
#include <functional>
#include <thread>
#include <vector>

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

ProcessResult run_process(const ProcessSpec& spec) {
    ProcessResult result;
    if (spec.argv.empty()) {
        result.error = "empty argument vector";
        return result;
    }

    SECURITY_ATTRIBUTES sa{};
    sa.nLength = sizeof(sa);
    sa.bInheritHandle = TRUE;

    auto make_pipe = [&](Handle& read_end, Handle& write_end) -> bool {
        HANDLE raw_read = nullptr;
        HANDLE raw_write = nullptr;
        if (!CreatePipe(&raw_read, &raw_write, &sa, 0)) {
            result.error = "CreatePipe failed (" + std::to_string(GetLastError()) + ")";
            return false;
        }
        read_end.reset(raw_read);
        write_end.reset(raw_write);
        SetHandleInformation(read_end.get(), HANDLE_FLAG_INHERIT, 0);
        return true;
    };

    Handle out_read;
    Handle out_write;
    if (!make_pipe(out_read, out_write)) return result;
    Handle err_read;
    Handle err_write;
    if (spec.separate_stderr && !make_pipe(err_read, err_write)) return result;

    // stdin: the payload file, or NUL so the child never waits on the console.
    const std::wstring stdin_name = spec.stdin_path.empty() ? std::wstring(L"NUL") : spec.stdin_path.wstring();
    Handle stdin_handle(CreateFileW(stdin_name.c_str(), GENERIC_READ, FILE_SHARE_READ, &sa, OPEN_EXISTING,
                                    FILE_ATTRIBUTE_NORMAL, nullptr));
    if (stdin_handle.get() == INVALID_HANDLE_VALUE) {
        result.error = "cannot open stdin file (" + std::to_string(GetLastError()) + ")";
        return result;
    }

    std::string command_line;
    for (const auto& arg : spec.argv) {
        if (!command_line.empty()) command_line += ' ';
        command_line += quote_windows_argument(arg);
    }
    std::wstring wide_command = utf8_to_wide(command_line);
    const std::wstring application = utf8_to_wide(spec.argv.front());

    // Restrict inheritance to exactly the stdio handles.
    SIZE_T attr_size = 0;
    InitializeProcThreadAttributeList(nullptr, 1, 0, &attr_size);
    std::vector<unsigned char> attr_storage(attr_size);
    auto* attributes = reinterpret_cast<LPPROC_THREAD_ATTRIBUTE_LIST>(attr_storage.data());
    if (!InitializeProcThreadAttributeList(attributes, 1, 0, &attr_size)) {
        result.error = "InitializeProcThreadAttributeList failed";
        return result;
    }
    std::vector<HANDLE> inherit{stdin_handle.get(), out_write.get()};
    if (spec.separate_stderr) inherit.push_back(err_write.get());
    UpdateProcThreadAttribute(attributes, 0, PROC_THREAD_ATTRIBUTE_HANDLE_LIST, inherit.data(),
                              inherit.size() * sizeof(HANDLE), nullptr, nullptr);

    STARTUPINFOEXW si{};
    si.StartupInfo.cb = sizeof(si);
    si.StartupInfo.dwFlags = STARTF_USESTDHANDLES;
    si.StartupInfo.hStdInput = stdin_handle.get();
    si.StartupInfo.hStdOutput = out_write.get();
    si.StartupInfo.hStdError = spec.separate_stderr ? err_write.get() : out_write.get();
    si.lpAttributeList = attributes;

    PROCESS_INFORMATION pi{};
    const std::wstring dir = spec.working_dir.wstring();
    const BOOL created = CreateProcessW(application.c_str(), wide_command.data(), nullptr, nullptr, TRUE,
                                        CREATE_NO_WINDOW | EXTENDED_STARTUPINFO_PRESENT, nullptr,
                                        dir.empty() ? nullptr : dir.c_str(), &si.StartupInfo, &pi);
    DeleteProcThreadAttributeList(attributes);
    if (!created) {
        result.error = "CreateProcessW failed (" + std::to_string(GetLastError()) + ") for " + spec.argv.front();
        return result;
    }
    Handle process(pi.hProcess);
    Handle thread(pi.hThread);
    out_write.reset();  // the child owns the only write handles now
    err_write.reset();
    stdin_handle.reset();
    result.launched = true;

    auto drain = [max = spec.max_output_bytes](HANDLE source, std::string& sink) {
        char buffer[4096];
        DWORD read = 0;
        while (ReadFile(source, buffer, sizeof(buffer), &read, nullptr) && read > 0) {
            const auto room = max > sink.size() ? max - sink.size() : 0;
            sink.append(buffer, std::min<std::size_t>(read, room));
        }
    };
    std::thread out_reader(drain, out_read.get(), std::ref(result.output));
    std::thread err_reader;
    if (spec.separate_stderr) err_reader = std::thread(drain, err_read.get(), std::ref(result.error_output));

    const auto timeout_ms = static_cast<DWORD>(std::min<long long>(spec.timeout.count(), 0x7FFFFFFFLL));
    if (WaitForSingleObject(process.get(), timeout_ms) == WAIT_TIMEOUT) {
        result.timed_out = true;
        TerminateProcess(process.get(), 1);
        WaitForSingleObject(process.get(), 5000);
    }
    if (result.timed_out) {
        CancelIoEx(out_read.get(), nullptr);
        if (spec.separate_stderr) CancelIoEx(err_read.get(), nullptr);
    }
    out_reader.join();
    if (err_reader.joinable()) err_reader.join();

    DWORD exit_code = 0;
    GetExitCodeProcess(process.get(), &exit_code);
    result.exit_code = result.timed_out ? -1 : static_cast<int>(exit_code);
    return result;
}

}  // namespace vulcan
