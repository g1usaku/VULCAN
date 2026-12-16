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
#include <mutex>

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

/// Serialises "create descriptors -> mark close-on-exec -> fork" across
/// threads. Without it a fork from another worker (batch --jobs) could inherit
/// a pipe write end before FD_CLOEXEC is set, and that pipe would then never
/// report EOF until the unrelated child exits.
std::mutex& spawn_mutex() {
    static std::mutex mutex;
    return mutex;
}

bool make_cloexec_pipe(int fds[2]) {
    if (::pipe(fds) != 0) return false;
    ::fcntl(fds[0], F_SETFD, FD_CLOEXEC);
    ::fcntl(fds[1], F_SETFD, FD_CLOEXEC);
    return true;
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

ProcessResult run_process(const ProcessSpec& spec) {
    ProcessResult result;
    if (spec.argv.empty()) {
        result.error = "empty argument vector";
        return result;
    }

    // Held until fork() returns; released before the (long) read loop.
    std::unique_lock spawn_lock(spawn_mutex());

    int out_fds[2];
    if (!make_cloexec_pipe(out_fds)) {
        result.error = std::string("pipe failed: ") + std::strerror(errno);
        return result;
    }
    FileDescriptor out_read(out_fds[0]);
    FileDescriptor out_write(out_fds[1]);

    FileDescriptor err_read;
    FileDescriptor err_write;
    if (spec.separate_stderr) {
        int err_fds[2];
        if (!make_cloexec_pipe(err_fds)) {
            result.error = std::string("pipe failed: ") + std::strerror(errno);
            return result;
        }
        err_read.reset(err_fds[0]);
        err_write.reset(err_fds[1]);
    }

    // stdin: the payload file (opened before fork so failures are reported) or /dev/null.
    const std::string stdin_file = spec.stdin_path.empty() ? std::string("/dev/null") : spec.stdin_path.string();
    FileDescriptor stdin_fd(::open(stdin_file.c_str(), O_RDONLY | O_CLOEXEC));
    if (stdin_fd.get() < 0) {
        result.error = "cannot open stdin file " + stdin_file + ": " + std::strerror(errno);
        return result;
    }

    // Build argv for execv before forking (no allocation after fork).
    std::vector<char*> c_argv;
    c_argv.reserve(spec.argv.size() + 1);
    for (const auto& arg : spec.argv) c_argv.push_back(const_cast<char*>(arg.c_str()));
    c_argv.push_back(nullptr);
    const std::string dir = spec.working_dir.string();
    const int stderr_target = spec.separate_stderr ? err_write.get() : out_write.get();

    const pid_t pid = ::fork();
    if (pid != 0) spawn_lock.unlock();  // parent (or failed fork); the child execs or _exits
    if (pid < 0) {
        result.error = std::string("fork failed: ") + std::strerror(errno);
        return result;
    }
    if (pid == 0) {
        // Child: dup2 clears FD_CLOEXEC on the targets, everything else closes on exec.
        // (The copied spawn mutex is never touched here: only async-signal-safe calls follow.)
        ::setpgid(0, 0);
        ::dup2(stdin_fd.get(), STDIN_FILENO);
        ::dup2(out_write.get(), STDOUT_FILENO);
        ::dup2(stderr_target, STDERR_FILENO);
        if (!dir.empty() && ::chdir(dir.c_str()) != 0) ::_exit(126);
        ::execv(c_argv[0], c_argv.data());
        ::_exit(127);
    }

    out_write.reset();
    err_write.reset();
    stdin_fd.reset();
    result.launched = true;

    struct Stream {
        int fd;
        std::string* sink;
        bool open;
    };
    Stream streams[2] = {{out_read.get(), &result.output, true},
                         {err_read.get(), &result.error_output, err_read.get() >= 0}};

    const auto deadline = std::chrono::steady_clock::now() + spec.timeout;
    char buffer[4096];
    while (streams[0].open || streams[1].open) {
        const auto remaining = std::chrono::duration_cast<std::chrono::milliseconds>(
            deadline - std::chrono::steady_clock::now());
        if (remaining.count() <= 0) {
            result.timed_out = true;
            break;
        }
        pollfd pfds[2];
        nfds_t count = 0;
        Stream* polled[2] = {nullptr, nullptr};
        for (Stream& stream : streams) {
            if (!stream.open) continue;
            pfds[count] = pollfd{stream.fd, POLLIN, 0};
            polled[count++] = &stream;
        }
        const int ready = ::poll(pfds, count, static_cast<int>(std::min<long long>(remaining.count(), 1000)));
        if (ready < 0 && errno == EINTR) continue;
        if (ready <= 0) continue;
        for (nfds_t i = 0; i < count; ++i) {
            if (pfds[i].revents == 0) continue;
            const ssize_t n = ::read(polled[i]->fd, buffer, sizeof(buffer));
            if (n > 0) {
                std::string& sink = *polled[i]->sink;
                const auto room = spec.max_output_bytes > sink.size() ? spec.max_output_bytes - sink.size() : 0;
                sink.append(buffer, std::min(static_cast<std::size_t>(n), room));
            } else if (n == 0 || (n < 0 && errno != EINTR)) {
                polled[i]->open = false;
            }
        }
    }

    if (result.timed_out) ::kill(-pid, SIGKILL);  // kill the whole process group

    int status = 0;
    while (::waitpid(pid, &status, 0) < 0 && errno == EINTR) {
    }
    result.exit_code = result.timed_out ? -1 : decode_status(status);
    if (result.exit_code == 127 && result.output.empty() && result.error_output.empty()) {
        result.error = "failed to execute " + spec.argv[0];
    }
    return result;
}

}  // namespace vulcan
