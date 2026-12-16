#include "vulcan/report_writer.hpp"

#include "vulcan/file_io.hpp"
#include "vulcan/json.hpp"
#include "vulcan/summary.hpp"

#include <algorithm>
#include <cctype>
#include <iomanip>
#include <sstream>

namespace vulcan {
namespace {

std::string lowercase(std::string text) {
    std::transform(text.begin(), text.end(), text.begin(),
                   [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
    return text;
}

std::string seconds_value(std::chrono::milliseconds elapsed) {
    std::ostringstream out;
    out.imbue(std::locale::classic());
    out << std::fixed << std::setprecision(3) << static_cast<double>(elapsed.count()) / 1000.0;
    return out.str();
}

std::string_view diff_id(DiffStatus status) noexcept {
    switch (status) {
        case DiffStatus::NotRun: return "not_run";
        case DiffStatus::Passed: return "passed";
        case DiffStatus::Mismatch: return "mismatch";
        case DiffStatus::SkippedRuntimeMissing: return "skipped_runtime_missing";
        case DiffStatus::BuildFailed: return "build_failed";
        case DiffStatus::Error: return "error";
    }
    return "unknown";
}

std::string compile_cell(const BatchFileResult& f) {
    if (f.attempts == 0) return "-";
    return f.compiled ? "PASS" : "FAIL";
}

std::string behavior_cell(const BatchFileResult& f) {
    switch (f.behavior) {
        case DiffStatus::Passed:
        case DiffStatus::Mismatch:
            return std::string(f.behavior == DiffStatus::Passed ? "PASS " : "FAIL ") + std::to_string(f.tests_passed) +
                   "/" + std::to_string(f.tests_run);
        case DiffStatus::NotRun: return "-";
        case DiffStatus::SkippedRuntimeMissing: return "SKIP";
        case DiffStatus::BuildFailed:
        case DiffStatus::Error: return "ERROR";
    }
    return "-";
}

std::string status_cell(const BatchFileResult& f) {
    return f.ok() ? "OK" : std::string("FAILED (") + std::string(to_display_name(f.status)) + ")";
}

std::string totals_line(const BatchReport& report) {
    std::string line = std::to_string(report.files.size()) + " file(s): " + std::to_string(report.succeeded()) +
                       " translated";
    const auto add = [&](BatchFileStatus status, std::string_view label) {
        if (const std::size_t n = report.count(status); n > 0) line += ", " + std::to_string(n) + " " + std::string(label);
    };
    add(BatchFileStatus::TranslateFailed, "failed");
    add(BatchFileStatus::BehaviorMismatch, "behaviour mismatch");
    add(BatchFileStatus::InputError, "input error");
    add(BatchFileStatus::OutputError, "output error");
    add(BatchFileStatus::InternalError, "internal error");
    line += " in " + format_duration(report.elapsed) + " (jobs: " + std::to_string(report.jobs) + ")";
    return line;
}

std::string first_lines(std::string_view text, std::size_t max_lines) {
    std::string out;
    std::size_t lines = 0;
    std::size_t start = 0;
    while (start < text.size() && lines < max_lines) {
        const std::size_t nl = text.find('\n', start);
        const std::size_t end = nl == std::string_view::npos ? text.size() : nl;
        out += "    " + std::string(text.substr(start, end - start)) + '\n';
        ++lines;
        start = end + 1;
    }
    if (start < text.size()) out += "    ...\n";
    return out;
}

/// Escapes a Markdown table cell: pipes, backslashes and line breaks.
std::string md_cell(std::string_view text) {
    std::string out;
    for (const char c : text) {
        if (c == '|') out += "\\|";
        else if (c == '\\') out += "\\\\";
        else if (c == '\n') out += "<br>";
        else if (c != '\r') out += c;
    }
    return out.empty() ? "-" : out;
}

/// A code fence longer than any backtick run in `text`.
std::string fence_for(std::string_view text) {
    std::size_t longest = 0;
    std::size_t run = 0;
    for (const char c : text) {
        run = c == '`' ? run + 1 : 0;
        longest = std::max(longest, run);
    }
    return std::string(std::max<std::size_t>(3, longest + 1), '`');
}

}  // namespace

std::optional<ReportFormat> report_format_for(const std::filesystem::path& path) {
    const std::string ext = lowercase(path.extension().string());
    if (ext == ".json") return ReportFormat::Json;
    if (ext == ".md" || ext == ".markdown") return ReportFormat::Markdown;
    return std::nullopt;
}

std::string format_duration(std::chrono::milliseconds elapsed) {
    const long long ms = std::max<long long>(0, elapsed.count());
    if (ms < 1000) return std::to_string(ms) + "ms";
    if (ms < 60'000) {
        const long long tenths = (ms + 50) / 100;
        return std::to_string(tenths / 10) + "." + std::to_string(tenths % 10) + "s";
    }
    const long long seconds = (ms + 500) / 1000;
    const long long rem = seconds % 60;
    return std::to_string(seconds / 60) + "m " + (rem < 10 ? "0" : "") + std::to_string(rem) + "s";
}

std::string language_label(const BatchFileResult& file) {
    std::string label(to_display_name(file.language));
    if (file.language == SourceLanguage::Assembly && file.architecture != AsmArchitecture::Unknown) {
        label = std::string(to_display_name(file.architecture)) + " " + label;
    }
    return label;
}

std::string render_progress_line(std::size_t done, std::size_t total, const BatchFileResult& file) {
    const std::string width = std::to_string(total);
    std::string counter = std::to_string(done);
    counter.insert(0, width.size() > counter.size() ? width.size() - counter.size() : 0, ' ');
    std::string line = "[" + counter + "/" + width + "] " + (file.ok() ? "OK     " : "FAILED ") + " " +
                       file.source.generic_string();
    if (file.ok()) line += " -> " + file.output.generic_string();
    line += " (" + language_label(file) + ", " + std::to_string(file.attempts) + " attempt(s), " +
            format_duration(file.elapsed) + ")";
    if (!file.ok()) line += ": " + std::string(to_display_name(file.status)) + (file.error.empty() ? "" : ": " + file.error);
    return line;
}

std::string render_batch_table(const BatchReport& report) {
    std::vector<std::vector<std::string>> rows;
    rows.reserve(report.files.size());
    for (std::size_t i = 0; i < report.files.size(); ++i) {
        const BatchFileResult& f = report.files[i];
        rows.push_back({std::to_string(i + 1), f.source.generic_string(), language_label(f),
                        f.ok() ? f.output.generic_string() : std::string("-"), std::to_string(f.attempts),
                        compile_cell(f), behavior_cell(f), format_duration(f.elapsed), status_cell(f)});
    }
    std::string out = "VULCAN batch report\n";
    out += render_table({"#", "Source", "Language", "Output", "Attempts", "Compile", "Behaviour", "Time", "Status"},
                        rows, 48);
    out += totals_line(report) + '\n';

    bool header = false;
    for (const BatchFileResult& f : report.files) {
        if (f.ok()) continue;
        if (!header) {
            out += "\nFailures:\n";
            header = true;
        }
        out += "  " + f.source.generic_string() + ": " + std::string(to_display_name(f.status));
        if (!f.error.empty()) out += ": " + f.error;
        out += '\n';
        if (!f.diagnostics.empty()) out += first_lines(f.diagnostics, 6);
    }
    for (const std::string& skipped : report.skipped) out += "  skipped " + skipped + '\n';
    return out;
}

std::string render_json_report(const BatchReport& report) {
    std::string out = "{\n";
    out += "  \"tool\": \"vulcan\",\n";
    out += "  \"input_dir\": " + json::quote(report.input_dir.generic_string()) + ",\n";
    out += "  \"output_dir\": " + json::quote(report.output_dir.generic_string()) + ",\n";
    out += "  \"backend\": " + json::quote(report.backend) + ",\n";
    out += "  \"jobs\": " + std::to_string(report.jobs) + ",\n";
    out += "  \"elapsed_seconds\": " + seconds_value(report.elapsed) + ",\n";
    out += "  \"totals\": {\"files\": " + std::to_string(report.files.size()) +
           ", \"translated\": " + std::to_string(report.succeeded()) +
           ", \"failed\": " + std::to_string(report.failed()) +
           ", \"behavior_mismatch\": " + std::to_string(report.count(BatchFileStatus::BehaviorMismatch)) + "},\n";
    out += "  \"files\": [";
    for (std::size_t i = 0; i < report.files.size(); ++i) {
        const BatchFileResult& f = report.files[i];
        out += i == 0 ? "\n" : ",\n";
        out += "    {\"source\": " + json::quote(f.source.generic_string());
        out += ", \"output\": " + (f.ok() ? json::quote(f.output.generic_string()) : std::string("null"));
        out += ", \"language\": " + json::quote(to_cli_name(f.language));
        out += ", \"architecture\": " + (f.language == SourceLanguage::Assembly && f.architecture != AsmArchitecture::Unknown
                                             ? json::quote(to_cli_name(f.architecture))
                                             : std::string("null"));
        out += ", \"status\": " + json::quote(to_id(f.status));
        out += ", \"attempts\": " + std::to_string(f.attempts);
        out += ", \"compile_status\": " +
               json::quote(f.attempts == 0 ? "not_run" : (f.compiled ? "passed" : "failed"));
        out += ", \"behavior_status\": " + json::quote(diff_id(f.behavior));
        out += ", \"tests_run\": " + std::to_string(f.tests_run);
        out += ", \"tests_passed\": " + std::to_string(f.tests_passed);
        out += ", \"elapsed_seconds\": " + seconds_value(f.elapsed);
        out += ", \"error\": " + (f.error.empty() ? std::string("null") : json::quote(f.error));
        out += ", \"diagnostics\": " + (f.diagnostics.empty() ? std::string("null") : json::quote(f.diagnostics));
        out += "}";
    }
    out += report.files.empty() ? "],\n" : "\n  ],\n";
    out += "  \"skipped\": [";
    for (std::size_t i = 0; i < report.skipped.size(); ++i) {
        out += (i == 0 ? "" : ", ") + json::quote(report.skipped[i]);
    }
    out += "]\n}\n";
    return out;
}

std::string render_markdown_report(const BatchReport& report) {
    std::string out = "# VULCAN transpilation report\n\n";
    if (!report.input_dir.empty()) out += "- **Input:** `" + report.input_dir.generic_string() + "`\n";
    if (!report.output_dir.empty()) out += "- **Output:** `" + report.output_dir.generic_string() + "`\n";
    if (!report.backend.empty()) out += "- **LLM backend:** " + md_cell(report.backend) + "\n";
    out += "- **Result:** " + md_cell(totals_line(report)) + "\n\n";

    out += "| # | Source | Language | Output | Attempts | Compile | Behaviour | Time | Status |\n";
    out += "|---|--------|----------|--------|---------:|---------|-----------|-----:|--------|\n";
    for (std::size_t i = 0; i < report.files.size(); ++i) {
        const BatchFileResult& f = report.files[i];
        out += "| " + std::to_string(i + 1) + " | " + md_cell(f.source.generic_string()) + " | " +
               md_cell(language_label(f)) + " | " + (f.ok() ? md_cell(f.output.generic_string()) : "-") + " | " +
               std::to_string(f.attempts) + " | " + compile_cell(f) + " | " + behavior_cell(f) + " | " +
               format_duration(f.elapsed) + " | " + md_cell(status_cell(f)) + " |\n";
    }

    bool header = false;
    for (const BatchFileResult& f : report.files) {
        if (f.ok()) continue;
        if (!header) {
            out += "\n## Failures\n";
            header = true;
        }
        out += "\n### " + md_cell(f.source.generic_string()) + "\n\n";
        out += "**" + std::string(to_display_name(f.status)) + "**";
        if (!f.error.empty()) out += ": " + md_cell(f.error);
        out += "\n";
        if (!f.diagnostics.empty()) {
            const std::string fence = fence_for(f.diagnostics);
            out += "\n" + fence + "text\n" + f.diagnostics + (f.diagnostics.ends_with('\n') ? "" : "\n") + fence + "\n";
        }
    }
    if (!report.skipped.empty()) {
        out += "\n## Skipped\n\n";
        for (const std::string& s : report.skipped) out += "- " + md_cell(s) + "\n";
    }
    return out;
}

std::string write_report(const BatchReport& report, const std::filesystem::path& path) {
    const auto format = report_format_for(path);
    if (!format) return "report path must end in .json or .md: " + path.string();
    const std::string content =
        *format == ReportFormat::Json ? render_json_report(report) : render_markdown_report(report);
    return write_text_file(path, content);
}

}  // namespace vulcan
