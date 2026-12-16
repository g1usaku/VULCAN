#include "vulcan/pipeline.hpp"

#include "vulcan/language_detector.hpp"
#include "vulcan/language_profiles.hpp"
#include "vulcan/prompt_builder.hpp"
#include "vulcan/test_cases.hpp"

#include <algorithm>
#include <string>
#include <vector>

namespace vulcan {
namespace {

/// Mirrors the latest DiffReport into the flat Stage 3 result fields.
void record_behavior(TranspileResult& result, DiffReport report) {
    result.diff_passed = report.passed();
    result.test_cases_run = report.test_cases_run;
    result.mismatch_details = report.mismatch_details;
    result.behavior = std::move(report);
}

void record_skip(TranspileResult& result, DiffStatus status, std::string reason) {
    DiffReport report;
    report.status = status;
    report.mismatch_details = std::move(reason);
    record_behavior(result, std::move(report));
}

std::vector<TestCaseOutcome> failing_cases(const DiffReport& report) {
    std::vector<TestCaseOutcome> failures;
    for (const auto& outcome : report.cases) {
        if (!outcome.passed && !outcome.inconclusive) failures.push_back(outcome);
    }
    return failures;
}

}  // namespace

Pipeline::Pipeline(ILlmClient& llm, const ICodeVerifier& verifier, LogFn log)
    : llm_(llm), verifier_(verifier), log_(std::move(log)) {}

Pipeline::Pipeline(ILlmClient& llm, const ICodeVerifier& verifier, const IBehaviorVerifier& behavior, LogFn log)
    : llm_(llm), verifier_(verifier), behavior_(&behavior), log_(std::move(log)) {}

void Pipeline::log(std::string_view message) const {
    if (log_) log_(message);
}

void Pipeline::prepare_test_cases(const TranspileRequest& request, SourceLanguage language,
                                  TranspileResult& result) const {
    result.test_cases = request.test_cases;
    if (result.test_cases.size() > kMaxTestCases) result.test_cases.resize(kMaxTestCases);
    if (!result.test_cases.empty()) return;
    if (!request.auto_generate_tests) {
        record_skip(result, DiffStatus::NotRun, "no test cases (use --test-inputs or --auto-tests)");
        return;
    }
    if (language == SourceLanguage::Assembly) {
        // LLM-predicted outputs are not a trustworthy oracle and there is no assembly runtime.
        record_skip(result, DiffStatus::SkippedRuntimeMissing,
                    "assembly has no standalone test harness; supply expected_stdout for every case in --test-inputs");
        return;
    }
    log("asking the LLM for behavioural test cases");
    const LlmResponse reply = llm_.complete(build_test_generation_prompt(language, request.source, result.metadata));
    if (!reply.ok) {
        record_skip(result, DiffStatus::Error, "test-case generation failed: " + reply.error);
        return;
    }
    TestCaseLoadResult generated = parse_generated_test_cases(reply.text);
    if (!generated.ok()) {
        record_skip(result, DiffStatus::Error, generated.error);
        return;
    }
    log("generated " + std::to_string(generated.cases.size()) + " test case(s)");
    result.test_cases = std::move(generated.cases);
}

TranspileResult Pipeline::run(const TranspileRequest& request) const {
    TranspileResult result;

    // 1. Language detection.
    SourceLanguage language = request.language;
    if (language == SourceLanguage::Auto) {
        language = detect_language(request.input_path, request.source);
        if (language == SourceLanguage::Auto) {
            result.error = "could not detect the source language; pass --lang python|ruby|asm";
            return result;
        }
        log("detected language: " + std::string(to_display_name(language)));
    }
    result.language = language;

    if (request.source.find_first_not_of(" \t\r\n") == std::string::npos) {
        result.error = "input source is empty";
        return result;
    }

    // 1b. Structural pre-processing: architecture / ABI for assembly, construct hints otherwise.
    result.metadata = analyze_source(language, request.source, request.metadata);
    const SourceMetadata& meta = result.metadata;
    if (language == SourceLanguage::Assembly) {
        const AsmMetadata& a = meta.assembly;
        log("assembly profile: " + std::string(to_display_name(a.architecture)) + ", " +
            std::string(to_display_name(a.syntax)) + ", " + std::string(to_display_name(a.os)) + ", " +
            std::string(to_display_name(a.calling_convention)) + ", " + std::to_string(a.functions.size()) +
            " function(s)");
    } else if (!meta.constructs.empty()) {
        std::string ids;
        for (const Construct c : meta.constructs) {
            if (!ids.empty()) ids += ", ";
            ids += to_id(c);
        }
        log("structural hints: " + ids);
    }

    // 2-3. Initial translation.
    log("requesting " + describe_source(language, meta) + " -> C++20 translation");
    LlmResponse reply = llm_.complete(build_transpile_prompt(language, request.source, meta));
    if (!reply.ok) {
        result.error = "LLM request failed: " + reply.error;
        return result;
    }
    result.cpp_code = extract_cpp_code(reply.text);

    const bool check_behavior = request.verify_behavior && behavior_ != nullptr;
    if (request.verify_behavior && behavior_ == nullptr) {
        log("behavioural verification requested but no behavioural verifier is configured; skipping");
    }

    // 4-5. Verify, then repair with compiler feedback; 6-7. differential testing and semantic repair.
    const int max_retries = std::max(0, request.max_retries);
    const int max_behavior_retries = std::max(0, request.max_behavior_retries);
    int compile_repairs = 0;  // for the current candidate lineage; reset after a behavioural repair
    bool tests_prepared = false;
    bool link_failure = false;  // the last failing candidate compiled but did not link

    while (true) {
        if (result.cpp_code.empty()) {
            result.error = "LLM returned no code";
            return result;
        }

        log("compiling attempt " + std::to_string(result.attempts + 1));
        CompilerResult compiled = verifier_.verify(result.cpp_code);
        ++result.attempts;
        const bool ok = compiled.success;
        std::string compiler_name = compiled.compiler;
        std::string diagnostics = compiled.diagnostics;
        result.history.push_back(std::move(compiled));
        link_failure = false;

        if (ok) {
            log("compilation succeeded");
            if (!check_behavior) {
                result.success = true;
                return result;
            }
            if (!tests_prepared) {
                prepare_test_cases(request, language, result);
                tests_prepared = true;
            }
            if (result.test_cases.empty()) {
                log("behavioural verification skipped: " + result.mismatch_details);
                result.success = true;
                return result;
            }

            log("running " + std::to_string(result.test_cases.size()) + " behavioural test case(s)");
            DiffReport report = behavior_->verify({language, request.source, result.cpp_code, result.test_cases});
            ++result.behavior_runs;
            const DiffStatus status = report.status;
            const std::string build_diagnostics = report.build_diagnostics;
            const std::vector<TestCaseOutcome> failures = failing_cases(report);
            const std::string oracle = report.oracle;
            record_behavior(result, std::move(report));

            if (status == DiffStatus::Passed) {
                log("behaviour matches the reference on " + std::to_string(result.test_cases_run) + " test case(s)");
                result.success = true;
                return result;
            }
            if (status == DiffStatus::Mismatch) {
                if (result.behavior_repairs >= max_behavior_retries) {
                    result.error = "behaviour still differs from the reference after " +
                                   std::to_string(result.behavior_repairs) + " behavioural repair round(s)";
                    return result;
                }
                ++result.behavior_repairs;
                log("behavioural mismatch; asking the LLM to repair (round " +
                    std::to_string(result.behavior_repairs) + ")");
                reply = llm_.complete(
                    build_behavior_repair_prompt(language, request.source, result.cpp_code, failures, oracle, meta));
                if (!reply.ok) {
                    result.error = "LLM behavioural repair request failed: " + reply.error;
                    return result;
                }
                result.cpp_code = extract_cpp_code(reply.text);
                compile_repairs = 0;
                continue;
            }
            if (status != DiffStatus::BuildFailed) {  // NotRun, SkippedRuntimeMissing, Error
                log("behavioural verification " + std::string(to_display_name(status)) + ": " +
                    result.mismatch_details);
                result.success = true;
                return result;
            }
            // BuildFailed: compiles but does not link (e.g. no main). Repair like a compile error.
            log("the translation compiles but does not link");
            diagnostics = build_diagnostics;
            link_failure = true;
        }

        if (compile_repairs >= max_retries) break;
        ++compile_repairs;
        log("compilation failed; asking the LLM to repair (round " + std::to_string(compile_repairs) + ")");
        reply = llm_.complete(
            build_repair_prompt(language, request.source, result.cpp_code, compiler_name, diagnostics, meta));
        if (!reply.ok) {
            result.error = "LLM repair request failed: " + reply.error;
            return result;
        }
        result.cpp_code = extract_cpp_code(reply.text);
    }

    result.error = link_failure
                       ? "generated code compiles but still fails to link into an executable"
                       : "generated code still fails to compile after " + std::to_string(result.attempts) +
                             " attempt(s)";
    return result;
}

}  // namespace vulcan
