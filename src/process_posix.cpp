// POSIX process execution: fork + execv, no shell involved.
#include "vulcan/process.hpp"

#include <fcntl.h>
#include <poll.h>
#include <signal.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <unistd.h>

#include <algorithm>
#include <cerrno>
#include <cstdlib>
#include <cstring>

namespace vulcan {
namespace {

class FileDescriptor {
public:
    explicit FileDescriptor(int fd = -1) noexcept : fd_(fd) {}
    ~FileDescriptor() { reset(); }
    FileDescriptor(const FileDescriptor&) = delete;
    FileDescriptor& operator=(const FileDescriptor&) = delete;

    [[nodiscard]] int get() const noexcept { return fd_; }
    void reset(int fd = -1) noexcept {
        if (fd_ >= 0) ::close(fd_);
        fd_ = fd;
    }

private:
    int fd_;
};

bool is_executable_file(const std::filesystem::path& path) {
    struct stat info {};
    return ::stat(path.c_str(), &info) == 0 && S_ISREG(info.st_mode) && ::access(path.c_str(), X_OK) == 0;
}

int decode_status(int status) {
    if (WIFEXITED(status)) return WEXITSTATUS(status);
    if (WIFSIGNALED(status)) return 128 + WTERMSIG(status);
    return -1;
}

}  // namespace

std::optional<std::filesystem::path> find_executable(std::string_view name) {
    if (name.empty()) return std::nullopt;
    if (name.find('/') != std::string_view::npos) {
        const std::filesystem::path direct(name);
        if (is_executable_file(direct)) return std::filesystem::absolute(direct);
        return std::nullopt;
    }
    const char* path_env = std::getenv("PATH");  // NOLINT(concurrency-mt-unsafe)
    if (path_env == nullptr) return std::nullopt;
    std::string_view dirs(path_env);
    while (!dirs.empty()) {
        const auto sep = dirs.find(':');
        const std::string_view dir = dirs.substr(0, sep);
        dirs = (sep == std::string_view::npos) ? std::string_view{} : dirs.substr(sep + 1);
        if (dir.empty()) continue;  // never search the current directory implicitly
        const std::filesystem::path candidate = std::filesystem::path(dir) / name;
        if (is_executable_file(candidate)) return candidate;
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

    int fds[2];
    if (::pipe(fds) != 0) {
        result.error = std::string("pipe failed: ") + std::strerror(errno);
        return result;
    }
    FileDescriptor read_end(fds[0]);
    FileDescriptor write_end(fds[1]);
    ::fcntl(read_end.get(), F_SETFD, FD_CLOEXEC);

    // Build argv for execv before forking (no allocation after fork).
    std::vector<char*> c_argv;
    c_argv.reserve(argv.size() + 1);
    for (const auto& arg : argv) c_argv.push_back(const_cast<char*>(arg.c_str()));
    c_argv.push_back(nullptr);
    const std::string dir = working_dir.string();

    const pid_t pid = ::fork();
    if (pid < 0) {
        result.error = std::string("fork failed: ") + std::strerror(errno);
        return result;
    }
    if (pid == 0) {
        // Child: redirect stdout/stderr into the pipe, stdin from /dev/null.
        ::setpgid(0, 0);
        const int devnull = ::open("/dev/null", O_RDONLY);
        if (devnull >= 0) ::dup2(devnull, STDIN_FILENO);
        ::dup2(write_end.get(), STDOUT_FILENO);
        ::dup2(write_end.get(), STDERR_FILENO);
        if (!dir.empty() && ::chdir(dir.c_str()) != 0) ::_exit(126);
        ::execv(c_argv[0], c_argv.data());
        ::_exit(127);
    }

    write_end.reset();
    result.launched = true;

    const auto deadline = std::chrono::steady_clock::now() + timeout;
    char buffer[4096];
    bool open = true;
    while (open) {
        const auto remaining = std::chrono::duration_cast<std::chrono::milliseconds>(
            deadline - std::chrono::steady_clock::now());
        if (remaining.count() <= 0) {
            result.timed_out = true;
            break;
        }
        pollfd pfd{read_end.get(), POLLIN, 0};
        const int ready = ::poll(&pfd, 1, static_cast<int>(std::min<long long>(remaining.count(), 1000)));
        if (ready < 0 && errno == EINTR) continue;
        if (ready <= 0) continue;
        const ssize_t n = ::read(read_end.get(), buffer, sizeof(buffer));
        if (n > 0) {
            const auto room = max_output_bytes > result.output.size() ? max_output_bytes - result.output.size() : 0;
            result.output.append(buffer, std::min(static_cast<std::size_t>(n), room));
        } else if (n == 0 || (n < 0 && errno != EINTR)) {
            open = false;
        }
    }

    if (result.timed_out) ::kill(-pid, SIGKILL);  // kill the whole process group

    int status = 0;
    while (::waitpid(pid, &status, 0) < 0 && errno == EINTR) {
    }
    result.exit_code = result.timed_out ? -1 : decode_status(status);
    if (result.exit_code == 127 && result.output.empty()) result.error = "failed to execute " + argv[0];
    return result;
}

}  // namespace vulcan
