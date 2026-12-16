#include "vulcan/pipeline.hpp"

#include "vulcan/language_detector.hpp"
#include "vulcan/language_profiles.hpp"
#include "vulcan/prompt_builder.hpp"

#include <algorithm>
#include <string>

namespace vulcan {

Pipeline::Pipeline(ILlmClient& llm, const ICodeVerifier& verifier, LogFn log)
    : llm_(llm), verifier_(verifier), log_(std::move(log)) {}

void Pipeline::log(std::string_view message) const {
    if (log_) log_(message);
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

    // 4-5. Verify, then repair with compiler feedback.
    const int max_retries = std::max(0, request.max_retries);
    for (int round = 0; round <= max_retries; ++round) {
        if (result.cpp_code.empty()) {
            result.error = "LLM returned no code";
            return result;
        }

        log("compiling attempt " + std::to_string(round + 1) + " of " + std::to_string(max_retries + 1));
        CompilerResult compiled = verifier_.verify(result.cpp_code);
        ++result.attempts;
        const bool ok = compiled.success;
        const std::string compiler_name = compiled.compiler;
        const std::string diagnostics = compiled.diagnostics;
        result.history.push_back(std::move(compiled));

        if (ok) {
            log("compilation succeeded");
            result.success = true;
            return result;
        }
        if (round == max_retries) break;

        log("compilation failed; asking the LLM to repair (round " + std::to_string(round + 1) + ")");
        reply = llm_.complete(
            build_repair_prompt(language, request.source, result.cpp_code, compiler_name, diagnostics, meta));
        if (!reply.ok) {
            result.error = "LLM repair request failed: " + reply.error;
            return result;
        }
        result.cpp_code = extract_cpp_code(reply.text);
    }

    result.error = "generated code still fails to compile after " + std::to_string(result.attempts) + " attempt(s)";
    return result;
}

}  // namespace vulcan
