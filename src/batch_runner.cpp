// Stage 4: bounded worker pool that translates a list of files.
#include "vulcan/batch_runner.hpp"

#include "vulcan/file_io.hpp"
#include "vulcan/language_detector.hpp"

#include <algorithm>
#include <atomic>
#include <exception>
#include <mutex>
#include <system_error>
#include <thread>

namespace vulcan {
namespace {

using Clock = std::chrono::steady_clock;

std::string truncate_diagnostics(std::string text) {
    if (text.size() <= kMaxReportDiagnostics) return text;
    text.resize(kMaxReportDiagnostics);
    text += "\n... (truncated)";
    return text;
}

}  // namespace

std::string_view to_display_name(BatchFileStatus status) noexcept {
    switch (status) {
        case BatchFileStatus::Translated: return "translated";
        case BatchFileStatus::TranslateFailed: return "failed";
        case BatchFileStatus::BehaviorMismatch: return "behaviour mismatch";
        case BatchFileStatus::InputError: return "input error";
        case BatchFileStatus::OutputError: return "output error";
        case BatchFileStatus::InternalError: return "internal error";
    }
    return "unknown";
}

std::string_view to_id(BatchFileStatus status) noexcept {
    switch (status) {
        case BatchFileStatus::Translated: return "translated";
        case BatchFileStatus::TranslateFailed: return "translate_failed";
        case BatchFileStatus::BehaviorMismatch: return "behavior_mismatch";
        case BatchFileStatus::InputError: return "input_error";
        case BatchFileStatus::OutputError: return "output_error";
        case BatchFileStatus::InternalError: return "internal_error";
    }
    return "unknown";
}

std::size_t BatchReport::count(BatchFileStatus status) const noexcept {
    return static_cast<std::size_t>(
        std::count_if(files.begin(), files.end(), [status](const BatchFileResult& f) { return f.status == status; }));
}

BatchFileResult summarize_result(const std::filesystem::path& source, const std::filesystem::path& output,
                                 const TranspileResult& result, std::chrono::milliseconds elapsed) {
    BatchFileResult r;
    r.source = source;
    r.output = output;
    r.language = result.language != SourceLanguage::Auto ? result.language : detect_by_extension(source);
    if (r.language == SourceLanguage::Assembly) r.architecture = result.metadata.assembly.architecture;
    r.attempts = result.attempts;
    r.compiled = std::any_of(result.history.begin(), result.history.end(),
                             [](const CompilerResult& c) { return c.success; });
    r.behavior = result.behavior.status;
    r.tests_run = result.behavior.test_cases_run;
    r.tests_passed = result.behavior.test_cases_passed;
    r.elapsed = elapsed;

    if (result.success) {
        r.status = BatchFileStatus::Translated;
    } else if (result.behavior.status == DiffStatus::Mismatch) {
        r.status = BatchFileStatus::BehaviorMismatch;
        r.error = result.error;
        r.diagnostics = truncate_diagnostics(result.behavior.mismatch_details);
    } else {
        r.status = BatchFileStatus::TranslateFailed;
        r.error = result.error;
        if (!result.history.empty() && !result.history.back().success) {
            r.diagnostics = truncate_diagnostics(result.history.back().diagnostics);
        }
    }
    return r;
}

BatchRunner::BatchRunner(TranspilerFactory factory, BatchOptions options)
    : factory_(std::move(factory)), options_(std::move(options)) {}

BatchReport BatchRunner::run(const std::vector<BatchFile>& files) const {
    BatchReport report;
    report.files.resize(files.size());
    const auto started = Clock::now();
    const std::size_t total = files.size();
    const int jobs = static_cast<int>(
        std::min<std::size_t>(static_cast<std::size_t>(std::clamp(options_.jobs, 1, kMaxJobs)), std::max<std::size_t>(total, 1)));
    report.jobs = jobs;

    std::mutex console;  // serialises progress and log callbacks
    std::atomic<std::size_t> next{0};
    std::atomic<std::size_t> finished{0};

    auto process = [&](const BatchFile& file, const TranspileFn& transpile) -> BatchFileResult {
        const auto file_start = Clock::now();
        BatchFileResult r;
        r.source = file.relative;
        r.output = file.output;
        r.language = detect_by_extension(file.source);
        try {
            std::string source;
            if (std::string error = read_source_file(file.source, source); !error.empty()) {
                r.status = BatchFileStatus::InputError;
                r.error = std::move(error);
            } else if (!transpile) {
                r.status = BatchFileStatus::InternalError;
                r.error = "worker could not create a transpiler";
            } else {
                TranspileRequest request = options_.request_template;
                request.input_path = file.source;
                request.source = std::move(source);
                const std::string prefix = file.relative.generic_string() + ": ";
                const LogFn log = [&](std::string_view message) {
                    if (!options_.log) return;
                    const std::lock_guard lock(console);
                    options_.log(prefix + std::string(message));
                };
                const TranspileResult result = transpile(request, log);
                r = summarize_result(file.relative, file.output, result, {});
                if (r.ok()) {
                    if (std::string write_error = write_text_file(file.output, result.cpp_code, true); !write_error.empty()) {
                        r.status = BatchFileStatus::OutputError;
                        r.error = std::move(write_error);
                    }
                }
            }
        } catch (const std::exception& e) {
            r.status = BatchFileStatus::InternalError;
            r.error = std::string("unexpected error: ") + e.what();
        } catch (...) {
            r.status = BatchFileStatus::InternalError;
            r.error = "unexpected error";
        }
        r.elapsed = std::chrono::duration_cast<std::chrono::milliseconds>(Clock::now() - file_start);
        return r;
    };

    auto worker = [&]() noexcept {
        TranspileFn transpile;
        try {
            if (factory_) transpile = factory_();
        } catch (...) {
            transpile = nullptr;
        }
        for (std::size_t i = next.fetch_add(1); i < total; i = next.fetch_add(1)) {
            report.files[i] = process(files[i], transpile);  // each slot is written by exactly one worker
            const std::size_t done = finished.fetch_add(1) + 1;
            if (options_.progress) {
                const std::lock_guard lock(console);
                try {
                    options_.progress(done, total, report.files[i]);
                } catch (...) {
                    // A failing progress sink must not take the worker down.
                }
            }
        }
    };

    std::vector<std::thread> threads;
    threads.reserve(static_cast<std::size_t>(jobs > 1 ? jobs - 1 : 0));
    for (int t = 1; t < jobs; ++t) {
        try {
            threads.emplace_back(worker);
        } catch (const std::system_error&) {
            break;  // fewer threads than requested; the remaining workers still drain the queue
        }
    }
    worker();  // the calling thread is a worker too
    for (std::thread& thread : threads) thread.join();

    report.elapsed = std::chrono::duration_cast<std::chrono::milliseconds>(Clock::now() - started);
    return report;
}

}  // namespace vulcan
