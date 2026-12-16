// Stage 4: terminal, JSON and Markdown report rendering.
#include "test_framework.hpp"
#include "vulcan/compiler_verifier.hpp"
#include "vulcan/json.hpp"
#include "vulcan/report_writer.hpp"

#include <fstream>

using namespace vulcan;
using std::chrono::milliseconds;

namespace {

BatchReport sample_report() {
    BatchReport report;
    report.input_dir = "legacy";
    report.output_dir = "cpp";
    report.jobs = 4;
    report.backend = "Local server (OpenAI-compatible) at http://localhost:11434/v1/chat/completions, model qwen";
    report.elapsed = milliseconds{63'400};

    BatchFileResult ok;
    ok.source = "pkg/stats.py";
    ok.output = "cpp/pkg/stats.cpp";
    ok.language = SourceLanguage::Python;
    ok.status = BatchFileStatus::Translated;
    ok.attempts = 2;
    ok.compiled = true;
    ok.behavior = DiffStatus::Passed;
    ok.tests_run = 4;
    ok.tests_passed = 4;
    ok.elapsed = milliseconds{4'100};

    BatchFileResult asm_file;
    asm_file.source = "kernels/dot.s";
    asm_file.output = "cpp/kernels/dot.cpp";
    asm_file.language = SourceLanguage::Assembly;
    asm_file.architecture = AsmArchitecture::AArch64;
    asm_file.status = BatchFileStatus::TranslateFailed;
    asm_file.attempts = 4;
    asm_file.error = "still does not compile | after 3 rounds";
    asm_file.diagnostics = "dot.cpp:3:1: error: \"x\" undeclared\n```\nline2";
    asm_file.elapsed = milliseconds{850};

    BatchFileResult mismatch;
    mismatch.source = "tools/fmt.rb";
    mismatch.output = "cpp/tools/fmt.cpp";
    mismatch.language = SourceLanguage::Ruby;
    mismatch.status = BatchFileStatus::BehaviorMismatch;
    mismatch.attempts = 3;
    mismatch.compiled = true;
    mismatch.behavior = DiffStatus::Mismatch;
    mismatch.tests_run = 3;
    mismatch.tests_passed = 1;
    mismatch.error = "behaviour differs";
    mismatch.elapsed = milliseconds{125'000};

    report.files = {ok, asm_file, mismatch};
    report.skipped = {"link.py: symbolic link not followed"};
    return report;
}

}  // namespace

TEST_CASE("report_format_for picks the format from the extension") {
    CHECK(report_format_for("r.json") == ReportFormat::Json);
    CHECK(report_format_for("dir/R.JSON") == ReportFormat::Json);
    CHECK(report_format_for("r.md") == ReportFormat::Markdown);
    CHECK(report_format_for("r.markdown") == ReportFormat::Markdown);
    CHECK(!report_format_for("r.txt").has_value());
    CHECK(!report_format_for("report").has_value());
}

TEST_CASE("format_duration is compact") {
    CHECK(format_duration(milliseconds{850}) == "850ms");
    CHECK(format_duration(milliseconds{4'100}) == "4.1s");
    CHECK(format_duration(milliseconds{59'960}) == "60.0s");
    CHECK(format_duration(milliseconds{63'400}) == "1m 03s");
    CHECK(format_duration(milliseconds{-5}) == "0ms");
}

TEST_CASE("render_progress_line shows outcome, paths and timing") {
    const BatchReport report = sample_report();
    CHECK(render_progress_line(1, 12, report.files[0]) ==
          "[ 1/12] OK      pkg/stats.py -> cpp/pkg/stats.cpp (Python, 2 attempt(s), 4.1s)");
    const std::string failed = render_progress_line(2, 3, report.files[1]);
    CHECK(failed.starts_with("[2/3] FAILED  kernels/dot.s (AArch64 (ARM64) Assembly, 4 attempt(s), 850ms): failed: "));
}

TEST_CASE("render_batch_table lists every file, totals and failure diagnostics") {
    const std::string text = render_batch_table(sample_report());
    CHECK(text.find("| # | Source") != std::string::npos);
    CHECK(text.find("| pkg/stats.py ") != std::string::npos);
    CHECK(text.find("| cpp/pkg/stats.cpp ") != std::string::npos);
    CHECK(text.find("| PASS 4/4 ") != std::string::npos);
    CHECK(text.find("| FAIL 1/3 ") != std::string::npos);
    CHECK(text.find("| AArch64 (ARM64) Assembly ") != std::string::npos);
    CHECK(text.find("FAILED (behaviour mismatch)") != std::string::npos);
    CHECK(text.find("3 file(s): 1 translated, 1 failed, 1 behaviour mismatch in 1m 03s (jobs: 4)") !=
          std::string::npos);
    CHECK(text.find("Failures:\n  kernels/dot.s: failed: still does not compile") != std::string::npos);
    CHECK(text.find("    dot.cpp:3:1: error") != std::string::npos);
    CHECK(text.find("skipped link.py") != std::string::npos);
}

TEST_CASE("render_json_report is valid JSON with per-file metrics") {
    const std::string text = render_json_report(sample_report());
    const auto doc = json::parse(text);
    REQUIRE(doc.has_value());
    CHECK(doc->find("input_dir")->as_string() == "legacy");
    CHECK(doc->find("jobs")->as_number() == 4);
    CHECK(doc->find("elapsed_seconds")->as_number() == 63.4);
    const json::Value* totals = doc->find("totals");
    REQUIRE(totals != nullptr);
    CHECK(totals->find("files")->as_number() == 3);
    CHECK(totals->find("translated")->as_number() == 1);
    CHECK(totals->find("failed")->as_number() == 2);
    CHECK(totals->find("behavior_mismatch")->as_number() == 1);

    const json::Value* files = doc->find("files");
    REQUIRE(files != nullptr && files->items().size() == 3);
    const json::Value& ok = files->items()[0];
    CHECK(ok.find("source")->as_string() == "pkg/stats.py");
    CHECK(ok.find("output")->as_string() == "cpp/pkg/stats.cpp");
    CHECK(ok.find("language")->as_string() == "python");
    CHECK(ok.find("architecture")->is_null());
    CHECK(ok.find("status")->as_string() == "translated");
    CHECK(ok.find("attempts")->as_number() == 2);
    CHECK(ok.find("compile_status")->as_string() == "passed");
    CHECK(ok.find("behavior_status")->as_string() == "passed");
    CHECK(ok.find("tests_passed")->as_number() == 4);
    CHECK(ok.find("elapsed_seconds")->as_number() == 4.1);
    CHECK(ok.find("error")->is_null());

    const json::Value& failed = files->items()[1];
    CHECK(failed.find("output")->is_null());
    CHECK(failed.find("architecture")->as_string() == "arm64");
    CHECK(failed.find("status")->as_string() == "translate_failed");
    CHECK(failed.find("compile_status")->as_string() == "failed");
    CHECK(failed.find("diagnostics")->as_string() == "dot.cpp:3:1: error: \"x\" undeclared\n```\nline2");
    CHECK(files->items()[2].find("behavior_status")->as_string() == "mismatch");
    CHECK(doc->find("skipped")->items().size() == 1);
}

TEST_CASE("render_json_report handles an empty batch") {
    BatchReport empty;
    const auto doc = json::parse(render_json_report(empty));
    REQUIRE(doc.has_value());
    CHECK(doc->find("files")->items().empty());
}

TEST_CASE("render_markdown_report escapes cells and fences diagnostics safely") {
    const std::string md = render_markdown_report(sample_report());
    CHECK(md.starts_with("# VULCAN transpilation report\n"));
    CHECK(md.find("- **Input:** `legacy`") != std::string::npos);
    CHECK(md.find("| # | Source | Language | Output | Attempts | Compile | Behaviour | Time | Status |") !=
          std::string::npos);
    CHECK(md.find("| 1 | pkg/stats.py | Python | cpp/pkg/stats.cpp | 2 | PASS | PASS 4/4 | 4.1s | OK |") !=
          std::string::npos);
    CHECK(md.find("| 2 | kernels/dot.s | AArch64 (ARM64) Assembly | - | 4 | FAIL | - | 850ms | FAILED (failed) |") !=
          std::string::npos);
    CHECK(md.find("## Failures") != std::string::npos);
    CHECK(md.find("still does not compile \\| after 3 rounds") != std::string::npos);
    // The diagnostics contain ``` so the fence must be longer.
    CHECK(md.find("````text\ndot.cpp:3:1") != std::string::npos);
    CHECK(md.find("line2\n````\n") != std::string::npos);
    CHECK(md.find("## Skipped") != std::string::npos);
}

TEST_CASE("write_report writes JSON and Markdown and rejects other extensions") {
    TempDirectory dir;
    REQUIRE(dir.valid());
    const BatchReport report = sample_report();
    CHECK(write_report(report, dir.path() / "r.json").empty());
    CHECK(write_report(report, dir.path() / "r.md").empty());
    CHECK(write_report(report, dir.path() / "r.txt").find(".json or .md") != std::string::npos);

    std::ifstream in(dir.path() / "r.json");
    const std::string body{std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>()};
    CHECK(json::parse(body).has_value());
}
