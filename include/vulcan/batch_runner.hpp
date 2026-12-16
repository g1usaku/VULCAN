#pragma once
// Stage 4: recursive directory transpilation.
//
// scan_directory() finds supported sources (.py, .rb, .asm, .s, ...) under an
// input directory, honouring exclude patterns, and maps each one to a mirrored
// `.cpp` path under the output directory. BatchRunner then translates the files
// on a bounded pool of worker threads (--jobs), each with its own transpiler
// (and therefore its own LLM client), and collects one BatchFileResult per file.

#include "vulcan/pipeline.hpp"
#include "vulcan/types.hpp"

#include <array>
#include <chrono>
#include <cstddef>
#include <filesystem>
#include <functional>
#include <string>
#include <string_view>
#include <vector>

namespace vulcan {

// ---------------------------------------------------------------------------
// Scanning
// ---------------------------------------------------------------------------

/// Directories and files skipped unless ScanOptions::use_default_excludes is false.
inline constexpr std::array<std::string_view, 10> kDefaultExcludes = {
    ".git", ".hg", ".svn", "__pycache__", "node_modules", ".venv", "venv", ".tox", ".mypy_cache", ".pytest_cache",
};

struct ScanOptions {
    /// --exclude patterns. A pattern without '/' is matched against every path
    /// component (`build`, `venv*`, `*_test.py`); a pattern with '/' is matched
    /// against the whole relative path (`vendor/**`, `src/gen/*.py`). `*` and
    /// `?` stay within one component, `**` crosses directories.
    std::vector<std::string> excludes;
    bool use_default_excludes = true;  ///< Also apply kDefaultExcludes.
};

/// One source file selected for translation.
struct BatchFile {
    std::filesystem::path source;    ///< Path on disk (input_dir / relative).
    std::filesystem::path relative;  ///< Path relative to the input directory.
    std::filesystem::path output;    ///< Mirrored output path under the output directory.
};

struct ScanResult {
    std::vector<BatchFile> files;       ///< Sorted by relative path.
    std::vector<std::string> skipped;   ///< "path: reason" for supported files that were not selected.
    std::string error;                  ///< Fatal error (input is not a directory, ...).

    [[nodiscard]] bool ok() const noexcept { return error.empty(); }
};

/// True for extensions VULCAN translates (see detect_by_extension).
[[nodiscard]] bool is_supported_source(const std::filesystem::path& path);

/// Glob match on '/'-separated paths: `*` and `?` never match '/', `**` matches anything.
[[nodiscard]] bool glob_match(std::string_view pattern, std::string_view text);

/// Applies the ScanOptions::excludes rules to a path relative to the input directory.
[[nodiscard]] bool is_excluded(const std::filesystem::path& relative, const std::vector<std::string>& patterns);

/// `output_dir / relative` with the extension replaced by `.cpp`. With
/// `keep_extension` the original extension is kept (`a.py` -> `a.py.cpp`),
/// which scan_directory uses when two sources would map to the same file.
[[nodiscard]] std::filesystem::path mirror_output_path(const std::filesystem::path& relative,
                                                       const std::filesystem::path& output_dir,
                                                       bool keep_extension = false);

/// Recursively lists supported sources under `input_dir`. Symbolic links are
/// never followed (they could leave the tree); an `output_dir` nested inside
/// `input_dir` is skipped.
[[nodiscard]] ScanResult scan_directory(const std::filesystem::path& input_dir,
                                        const std::filesystem::path& output_dir, const ScanOptions& options = {});

// ---------------------------------------------------------------------------
// Results
// ---------------------------------------------------------------------------

enum class BatchFileStatus {
    Translated,        ///< Compiled (and, if requested, behaviourally verified); output written.
    TranslateFailed,   ///< LLM or compiler repair loop gave up.
    BehaviorMismatch,  ///< Compiled, but behaviour still differs from the original.
    InputError,        ///< Source could not be read (too large, unreadable, ...).
    OutputError,       ///< Translation succeeded but the .cpp could not be written.
    InternalError,     ///< Unexpected failure inside the worker.
};

/// "translated", "failed", "behaviour mismatch", ...
[[nodiscard]] std::string_view to_display_name(BatchFileStatus status) noexcept;
/// Stable snake_case id for machine-readable reports: "translated", "translate_failed", ...
[[nodiscard]] std::string_view to_id(BatchFileStatus status) noexcept;

struct BatchFileResult {
    std::filesystem::path source;   ///< Relative to the input directory (or as given for one file).
    std::filesystem::path output;   ///< Output .cpp path (written only when Translated).
    SourceLanguage language = SourceLanguage::Auto;
    AsmArchitecture architecture = AsmArchitecture::Unknown;
    BatchFileStatus status = BatchFileStatus::InternalError;
    int attempts = 0;               ///< Compile verifications run.
    bool compiled = false;          ///< At least one candidate compiled.
    DiffStatus behavior = DiffStatus::NotRun;
    int tests_run = 0;
    int tests_passed = 0;
    std::chrono::milliseconds elapsed{0};
    std::string error;              ///< One-line reason when status != Translated.
    std::string diagnostics;        ///< Last compiler output or behavioural mismatch details (truncated).

    [[nodiscard]] bool ok() const noexcept { return status == BatchFileStatus::Translated; }
};

struct BatchReport {
    std::filesystem::path input_dir;
    std::filesystem::path output_dir;
    int jobs = 1;
    std::string backend;                 ///< describe_endpoint() of the LLM (never contains the key).
    std::vector<BatchFileResult> files;  ///< In scan order.
    std::vector<std::string> skipped;
    std::chrono::milliseconds elapsed{0};

    [[nodiscard]] std::size_t count(BatchFileStatus status) const noexcept;
    [[nodiscard]] std::size_t succeeded() const noexcept { return count(BatchFileStatus::Translated); }
    [[nodiscard]] std::size_t failed() const noexcept { return files.size() - succeeded(); }
};

/// Upper bound for diagnostics kept per file.
inline constexpr std::size_t kMaxReportDiagnostics = 4000;

/// Builds the per-file record for a finished translation (used by the batch
/// runner and by single-file `--report`).
[[nodiscard]] BatchFileResult summarize_result(const std::filesystem::path& source,
                                               const std::filesystem::path& output, const TranspileResult& result,
                                               std::chrono::milliseconds elapsed);

// ---------------------------------------------------------------------------
// Running
// ---------------------------------------------------------------------------

/// Translates one request; `log` receives progress lines for that file.
using TranspileFn = std::function<TranspileResult(const TranspileRequest& request, const LogFn& log)>;
/// Called once per worker thread, so each worker owns its own LLM client.
using TranspilerFactory = std::function<TranspileFn()>;

inline constexpr int kMaxJobs = 64;

/// Called after each file finishes with (finished so far, total, result). Serialised by the runner.
using BatchProgressFn = std::function<void(std::size_t done, std::size_t total, const BatchFileResult& result)>;

struct BatchOptions {
    int jobs = 1;                       ///< Worker threads, clamped to [1, kMaxJobs] and to the file count.
    TranspileRequest request_template;  ///< Language, retries and Stage 3 flags; source / path are per file.
    BatchProgressFn progress;           ///< Per-file completion callback.
    LogFn log;                          ///< Pipeline messages, prefixed with the file. Serialised by the runner.
};

class BatchRunner {
public:
    BatchRunner(TranspilerFactory factory, BatchOptions options);

    /// Translates every file and writes each verified result to its output
    /// path (creating directories as needed). Results keep the order of `files`.
    [[nodiscard]] BatchReport run(const std::vector<BatchFile>& files) const;

private:
    TranspilerFactory factory_;
    BatchOptions options_;
};

}  // namespace vulcan
