#include "vulcan/summary.hpp"

#include <algorithm>

namespace vulcan {
namespace {

std::string clean_cell(std::string_view text, std::size_t max_width) {
    std::string out;
    out.reserve(std::min(text.size(), max_width));
    for (const char c : text) out += (c == '\n' || c == '\r' || c == '\t') ? ' ' : c;
    if (out.size() > max_width && max_width > 3) {
        out.resize(max_width - 3);
        out += "...";
    }
    return out;
}

std::string escape_visible(std::string_view text) {
    std::string out;
    for (const char c : text) {
        if (c == '\n') out += "\\n";
        else if (c == '\r') out += "\\r";
        else if (c == '\t') out += "\\t";
        else out += c;
    }
    return out.empty() ? "(empty)" : out;
}

std::string outcome_label(const TestCaseOutcome& outcome) {
    if (outcome.inconclusive) return "SKIP";
    if (outcome.timed_out) return "TIMEOUT";
    return outcome.passed ? "PASS" : "FAIL";
}

std::string compilation_cell(const TranspileResult& result) {
    const bool compiled = std::any_of(result.history.begin(), result.history.end(),
                                      [](const CompilerResult& r) { return r.success; });
    std::string cell = compiled ? "PASS" : "FAIL";
    cell += "  " + std::to_string(result.attempts) + " compile(s)";
    if (!result.history.empty() && !result.history.back().compiler.empty()) {
        cell += " with " + result.history.back().compiler;
    }
    return cell;
}

std::string behavior_cell(const DiffReport& report) {
    switch (report.status) {
        case DiffStatus::Passed:
            return "PASS  " + std::to_string(report.test_cases_passed) + "/" + std::to_string(report.test_cases_run) +
                   " test case(s) vs " + report.oracle;
        case DiffStatus::Mismatch:
            return "FAIL  " + std::to_string(report.test_cases_passed) + "/" + std::to_string(report.test_cases_run) +
                   " test case(s) vs " + report.oracle;
        case DiffStatus::SkippedRuntimeMissing:
        case DiffStatus::NotRun:
        case DiffStatus::BuildFailed:
        case DiffStatus::Error:
            break;
    }
    std::string cell = "SKIP  " + std::string(to_display_name(report.status));
    if (report.status == DiffStatus::BuildFailed || report.status == DiffStatus::Error) cell = "ERROR " + cell.substr(6);
    if (!report.mismatch_details.empty()) cell += ": " + report.mismatch_details;
    return cell;
}

}  // namespace

std::string render_table(const std::vector<std::string>& headers, const std::vector<std::vector<std::string>>& rows,
                         std::size_t max_cell_width) {
    std::vector<std::vector<std::string>> cells;
    cells.reserve(rows.size() + 1);
    cells.push_back({});
    for (const auto& h : headers) cells.back().push_back(clean_cell(h, max_cell_width));
    for (const auto& row : rows) {
        cells.push_back({});
        for (std::size_t i = 0; i < headers.size(); ++i) {
            cells.back().push_back(clean_cell(i < row.size() ? row[i] : std::string{}, max_cell_width));
        }
    }
    std::vector<std::size_t> widths(headers.size(), 0);
    for (const auto& row : cells) {
        for (std::size_t i = 0; i < row.size(); ++i) widths[i] = std::max(widths[i], row[i].size());
    }

    std::string rule = "+";
    for (const std::size_t w : widths) rule += std::string(w + 2, '-') + "+";
    rule += '\n';

    std::string out = rule;
    for (std::size_t r = 0; r < cells.size(); ++r) {
        out += '|';
        for (std::size_t i = 0; i < cells[r].size(); ++i) {
            out += ' ' + cells[r][i] + std::string(widths[i] - cells[r][i].size(), ' ') + " |";
        }
        out += '\n';
        if (r == 0) out += rule;
    }
    out += rule;
    return out;
}

std::string render_summary(const TranspileResult& result) {
    std::string language(to_display_name(result.language));
    if (result.language == SourceLanguage::Assembly &&
        result.metadata.assembly.architecture != AsmArchitecture::Unknown) {
        language = std::string(to_display_name(result.metadata.assembly.architecture)) + " " + language;
    }
    std::vector<std::vector<std::string>> stages{
        {"Language", language},
        {"Compilation", compilation_cell(result)},
        {"Behaviour", behavior_cell(result.behavior)},
        {"Repairs", std::to_string(std::max(0, result.attempts - 1 - result.behavior_repairs)) + " compiler, " +
                        std::to_string(result.behavior_repairs) + " behavioural"},
        {"Result", result.success ? "OK" : "FAILED: " + result.error},
    };
    std::string out = "VULCAN summary\n" + render_table({"Stage", "Result"}, stages, 72);

    if (!result.behavior.cases.empty()) {
        std::vector<std::vector<std::string>> rows;
        for (std::size_t i = 0; i < result.behavior.cases.size(); ++i) {
            const TestCaseOutcome& c = result.behavior.cases[i];
            const bool compared = !c.inconclusive;
            rows.push_back({std::to_string(i + 1), c.name, escape_visible(c.stdin_data),
                            compared ? std::to_string(c.expected_exit_code) + " / " +
                                           (c.timed_out ? std::string("-") : std::to_string(c.actual_exit_code))
                                     : std::string("-"),
                            outcome_label(c), c.passed ? std::string{} : c.detail});
        }
        out += "\nBehavioural test cases (oracle: " + result.behavior.oracle + ")\n";
        out += render_table({"#", "Test case", "Stdin", "Exit ref / C++", "Result", "Detail"}, rows, 40);
    }
    return out;
}

}  // namespace vulcan
