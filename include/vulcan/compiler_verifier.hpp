#pragma once
// Compiles generated C++20 in an isolated temp directory and reports diagnostics.

#include "vulcan/types.hpp"

#include <chrono>
#include <filesystem>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace vulcan {

enum class CompilerKind { Gcc, Clang, Msvc };

struct CompilerInfo {
    CompilerKind kind = CompilerKind::Gcc;
    std::filesystem::path executable;  ///< Absolute path resolved from PATH.
};

/// Classifies a compiler by its file name: cl/clang-cl -> Msvc, *clang++* -> Clang,
/// g++/c++/*-g++ -> Gcc. Returns nullopt for anything unrecognised.
[[nodiscard]] std::optional<CompilerKind> classify_compiler(const std::filesystem::path& executable);

/// Detects a compiler. VULCAN_CXX (name or path) wins when set; otherwise searches
/// PATH for cl, clang++, g++ on Windows and g++, clang++ elsewhere.
[[nodiscard]] std::optional<CompilerInfo> detect_compiler();

/// Interface used by the pipeline; tests provide fakes.
class ICodeVerifier {
public:
    virtual ~ICodeVerifier() = default;
    [[nodiscard]] virtual CompilerResult verify(std::string_view cpp_code) const = 0;
};

/// RAII unique temp directory under std::filesystem::temp_directory_path().
class TempDirectory {
public:
    TempDirectory();
    ~TempDirectory();
    TempDirectory(const TempDirectory&) = delete;
    TempDirectory& operator=(const TempDirectory&) = delete;

    [[nodiscard]] const std::filesystem::path& path() const noexcept { return path_; }
    [[nodiscard]] bool valid() const noexcept { return !path_.empty(); }

private:
    std::filesystem::path path_;
};

class CompilerVerifier final : public ICodeVerifier {
public:
    explicit CompilerVerifier(CompilerInfo compiler, std::chrono::seconds timeout = std::chrono::seconds{120});

    /// Writes the code to a fresh temp dir, compiles it (compile-only, C++20,
    /// warnings on) and removes all temp files afterwards.
    [[nodiscard]] CompilerResult verify(std::string_view cpp_code) const override;

    /// Argument vector (argv[0] = compiler path). Exposed for tests.
    [[nodiscard]] static std::vector<std::string> build_arguments(const CompilerInfo& compiler,
                                                                  const std::filesystem::path& source,
                                                                  const std::filesystem::path& object);

    /// Argument vector that compiles *and links* `source` into `executable`.
    [[nodiscard]] static std::vector<std::string> build_link_arguments(const CompilerInfo& compiler,
                                                                       const std::filesystem::path& source,
                                                                       const std::filesystem::path& executable);

    [[nodiscard]] const CompilerInfo& compiler() const noexcept { return compiler_; }

private:
    CompilerInfo compiler_;
    std::chrono::seconds timeout_;
};

/// A runnable binary produced by build_executable().
struct ExecutableBuild {
    CompilerResult compile;               ///< success == true when `executable` exists.
    std::filesystem::path executable;
};

/// Writes `cpp_code` into `directory` (an existing, caller-owned temp dir) and
/// compiles and links it into an executable there. Shell-free.
[[nodiscard]] ExecutableBuild build_executable(const CompilerInfo& compiler, std::string_view cpp_code,
                                               const std::filesystem::path& directory,
                                               std::chrono::seconds timeout);

}  // namespace vulcan
