#include "vulcan/compiler_verifier.hpp"

#include "vulcan/process.hpp"

#include <algorithm>
#include <cctype>
#include <cstdlib>
#include <fstream>
#include <random>
#include <sstream>

namespace vulcan {
namespace {

std::string to_lower(std::string text) {
    std::transform(text.begin(), text.end(), text.begin(),
                   [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
    return text;
}

std::string random_suffix() {
    std::random_device rd;
    std::mt19937_64 rng(rd());
    std::ostringstream out;
    out << std::hex << rng() << rng();
    return out.str();
}

std::optional<CompilerInfo> resolve(std::string_view name) {
    const auto path = find_executable(name);
    if (!path) return std::nullopt;
    const auto kind = classify_compiler(*path);
    if (!kind) return std::nullopt;
    return CompilerInfo{*kind, *path};
}

}  // namespace

std::optional<CompilerKind> classify_compiler(const std::filesystem::path& executable) {
    const std::string stem = to_lower(executable.stem().string());
    if (stem == "cl" || stem == "clang-cl") return CompilerKind::Msvc;
    if (stem.find("clang++") != std::string::npos) return CompilerKind::Clang;
    if (stem == "g++" || stem == "c++" || stem.ends_with("-g++") || stem.starts_with("g++-")) return CompilerKind::Gcc;
    return std::nullopt;
}

std::optional<CompilerInfo> detect_compiler() {
    if (const char* override_name = std::getenv("VULCAN_CXX"); override_name && *override_name) {  // NOLINT
        return resolve(override_name);
    }
#ifdef _WIN32
    constexpr std::string_view kCandidates[] = {"cl", "clang++", "g++"};
#else
    constexpr std::string_view kCandidates[] = {"g++", "clang++"};
#endif
    for (const std::string_view name : kCandidates) {
        if (auto info = resolve(name)) return info;
    }
    return std::nullopt;
}

TempDirectory::TempDirectory() {
    std::error_code ec;
    const std::filesystem::path base = std::filesystem::temp_directory_path(ec);
    if (ec) return;
    for (int attempt = 0; attempt < 16; ++attempt) {
        std::filesystem::path candidate = base / ("vulcan-" + random_suffix());
        // create_directory returns false if it already exists: never reuse a directory.
        if (std::filesystem::create_directory(candidate, ec) && !ec) {
            path_ = std::move(candidate);
            return;
        }
    }
}

TempDirectory::~TempDirectory() {
    if (path_.empty()) return;
    std::error_code ec;
    std::filesystem::remove_all(path_, ec);
}

CompilerVerifier::CompilerVerifier(CompilerInfo compiler, std::chrono::seconds timeout)
    : compiler_(std::move(compiler)), timeout_(timeout) {}

std::vector<std::string> CompilerVerifier::build_arguments(const CompilerInfo& compiler,
                                                           const std::filesystem::path& source,
                                                           const std::filesystem::path& object) {
    std::vector<std::string> args{compiler.executable.string()};
    if (compiler.kind == CompilerKind::Msvc) {
        args.insert(args.end(), {"/nologo", "/std:c++20", "/EHsc", "/permissive-", "/W4", "/utf-8", "/c",
                                 source.string(), "/Fo" + object.string()});
    } else {
        args.insert(args.end(), {"-std=c++20", "-Wall", "-Wextra", "-pedantic", "-fno-diagnostics-color", "-c",
                                 source.string(), "-o", object.string()});
    }
    return args;
}

std::vector<std::string> CompilerVerifier::build_link_arguments(const CompilerInfo& compiler,
                                                                const std::filesystem::path& source,
                                                                const std::filesystem::path& executable) {
    std::vector<std::string> args{compiler.executable.string()};
    if (compiler.kind == CompilerKind::Msvc) {
        args.insert(args.end(), {"/nologo", "/std:c++20", "/EHsc", "/permissive-", "/W4", "/utf-8", "/O2",
                                 source.string(), "/Fe" + executable.string()});
    } else {
        args.insert(args.end(), {"-std=c++20", "-Wall", "-Wextra", "-pedantic", "-fno-diagnostics-color", "-O2",
                                 source.string(), "-o", executable.string()});
    }
    return args;
}

namespace {

bool write_file(const std::filesystem::path& path, std::string_view content) {
    std::ofstream out(path, std::ios::binary | std::ios::trunc);
    out.write(content.data(), static_cast<std::streamsize>(content.size()));
    return static_cast<bool>(out);
}

void strip_prefix(std::string& text, const std::string& prefix) {
    if (prefix.empty()) return;
    for (std::size_t pos; (pos = text.find(prefix)) != std::string::npos;) text.replace(pos, prefix.size(), ".");
}

}  // namespace

ExecutableBuild build_executable(const CompilerInfo& compiler, std::string_view cpp_code,
                                 const std::filesystem::path& directory, std::chrono::seconds timeout) {
    ExecutableBuild build;
    build.compile.compiler = compiler.executable.filename().string();
    const std::filesystem::path source = directory / "candidate.cpp";
#ifdef _WIN32
    build.executable = directory / "candidate.exe";
#else
    build.executable = directory / "candidate";
#endif
    if (!write_file(source, cpp_code)) {
        build.compile.diagnostics = "vulcan: failed to write temporary source file";
        return build;
    }
    const ProcessResult process =
        run_process(CompilerVerifier::build_link_arguments(compiler, source, build.executable), directory, timeout);
    if (!process.launched) {
        build.compile.diagnostics = "vulcan: failed to launch compiler: " + process.error;
        return build;
    }
    build.compile.exit_code = process.exit_code;
    build.compile.timed_out = process.timed_out;
    build.compile.diagnostics = process.output;
    if (process.timed_out) build.compile.diagnostics += "\nvulcan: compiler timed out";
    std::error_code ec;
    build.compile.success =
        !process.timed_out && process.exit_code == 0 && std::filesystem::is_regular_file(build.executable, ec);
    strip_prefix(build.compile.diagnostics, directory.string());
    return build;
}

CompilerResult CompilerVerifier::verify(std::string_view cpp_code) const {
    CompilerResult result;
    result.compiler = compiler_.executable.filename().string();

    const TempDirectory temp;
    if (!temp.valid()) {
        result.diagnostics = "vulcan: could not create a temporary directory";
        return result;
    }

    const std::filesystem::path source = temp.path() / "translation_unit.cpp";
    const std::filesystem::path object =
        temp.path() / (compiler_.kind == CompilerKind::Msvc ? "translation_unit.obj" : "translation_unit.o");
    {
        std::ofstream out(source, std::ios::binary | std::ios::trunc);
        out.write(cpp_code.data(), static_cast<std::streamsize>(cpp_code.size()));
        if (!out) {
            result.diagnostics = "vulcan: failed to write temporary source file";
            return result;
        }
    }

    const ProcessResult process = run_process(build_arguments(compiler_, source, object), temp.path(), timeout_);
    if (!process.launched) {
        result.diagnostics = "vulcan: failed to launch compiler: " + process.error;
        return result;
    }

    result.exit_code = process.exit_code;
    result.timed_out = process.timed_out;
    result.diagnostics = process.output;
    if (process.timed_out) result.diagnostics += "\nvulcan: compiler timed out";
    result.success = !process.timed_out && process.exit_code == 0;

    // Make diagnostics independent of the random temp path.
    const std::string temp_prefix = temp.path().string();
    for (std::size_t pos; (pos = result.diagnostics.find(temp_prefix)) != std::string::npos;) {
        result.diagnostics.replace(pos, temp_prefix.size(), ".");
    }
    return result;
}

}  // namespace vulcan
