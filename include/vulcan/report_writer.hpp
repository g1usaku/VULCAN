#pragma once
// Stage 4: structured transpilation reports (terminal table, JSON, Markdown).

#include "vulcan/batch_runner.hpp"

#include <chrono>
#include <cstddef>
#include <filesystem>
#include <optional>
#include <string>

namespace vulcan {

enum class ReportFormat { Json, Markdown };

/// `.json` -> Json, `.md` / `.markdown` -> Markdown (case-insensitive), else nullopt.
[[nodiscard]] std::optional<ReportFormat> report_format_for(const std::filesystem::path& path);

/// "850ms", "4.1s", "2m 03s".
[[nodiscard]] std::string format_duration(std::chrono::milliseconds elapsed);

/// Language cell, e.g. "Python" or "AArch64 Assembly".
[[nodiscard]] std::string language_label(const BatchFileResult& file);

/// One progress line for the console, e.g.
/// "[ 3/12] OK      src/a.py -> out/a.cpp (Python, 2 attempt(s), 4.1s)".
[[nodiscard]] std::string render_progress_line(std::size_t done, std::size_t total, const BatchFileResult& file);

/// Terminal summary: one table row per file, a totals line and, for failed
/// files, the error plus the first lines of their diagnostics.
[[nodiscard]] std::string render_batch_table(const BatchReport& report);

/// Machine-readable report (schema documented in README.md).
[[nodiscard]] std::string render_json_report(const BatchReport& report);

/// Markdown report: totals, a per-file table and a failure section.
[[nodiscard]] std::string render_markdown_report(const BatchReport& report);

/// Renders in the format implied by the extension and writes the file.
/// Returns an error message, or empty on success.
[[nodiscard]] std::string write_report(const BatchReport& report, const std::filesystem::path& path);

}  // namespace vulcan
