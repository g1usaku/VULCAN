#include "vulcan/prompt_builder.hpp"

#include "vulcan/language_profiles.hpp"

#include <algorithm>
#include <cctype>
#include <string>
#include <vector>

namespace vulcan {
namespace {

constexpr std::string_view kCommonRules = R"(You are VULCAN, an expert compiler engineer who rewrites programs as modern, idiomatic, compilable ISO C++20.

Output rules (strict, no exceptions):
1. Reply with exactly ONE complete C++20 translation unit inside a single ```cpp fenced code block. No explanations, no prose, nothing before or after the block.
2. The code must compile standalone with `g++ -std=c++20`, `clang++ -std=c++20` and MSVC `cl /std:c++20 /EHsc` using only the C++ standard library. No third-party libraries, no compiler extensions, no OS-specific APIs.
3. Include every standard header you use explicitly. Provide `int main()` that reproduces the observable behaviour of the original program (same standard output for the same input, same exit status).
4. Use RAII for every resource. No raw `new`/`delete`, no `malloc`/`free`, no owning raw pointers; prefer values, references and `std::unique_ptr`.
5. Use STL containers and algorithms (`std::vector`, `std::string`, `std::array`, `std::unordered_map`, `std::map`, `std::optional`, `std::variant`, `std::span`, `std::string_view`, `<algorithm>`, `<ranges>`) instead of hand-rolled data structures.
6. Use clear, explicit types (fixed-width integers from <cstdint> where width matters). Use `auto` only when the type is obvious. Apply `const`, `constexpr`, `noexcept`, `[[nodiscard]]` and `enum class` where correct.
7. Do not use `std::format` or `std::print` (not available on every toolchain); format output with <iostream>, <iomanip> and <sstream>.
8. Avoid undefined behaviour: no uninitialised variables, no signed overflow, no out-of-bounds access, no dangling references.
9. Keep comments minimal; only note non-obvious semantic differences from the original.)";

std::string_view trim(std::string_view text) {
    const auto first = text.find_first_not_of(" \t\r\n");
    if (first == std::string_view::npos) return {};
    const auto last = text.find_last_not_of(" \t\r\n");
    return text.substr(first, last - first + 1);
}

std::string to_lower(std::string_view text) {
    std::string out(text);
    std::transform(out.begin(), out.end(), out.begin(),
                   [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
    return out;
}

struct FencedBlock {
    std::string tag;
    std::string_view body;
};

std::vector<FencedBlock> find_fenced_blocks(std::string_view reply) {
    std::vector<FencedBlock> blocks;
    std::size_t pos = 0;
    while (true) {
        const auto open = reply.find("```", pos);
        if (open == std::string_view::npos) break;
        const auto line_end = reply.find('\n', open + 3);
        if (line_end == std::string_view::npos) break;
        const auto close = reply.find("```", line_end + 1);
        if (close == std::string_view::npos) break;
        blocks.push_back({to_lower(trim(reply.substr(open + 3, line_end - open - 3))),
                          reply.substr(line_end + 1, close - line_end - 1)});
        pos = close + 3;
    }
    return blocks;
}

}  // namespace

std::string build_system_prompt(SourceLanguage language, const SourceMetadata& metadata) {
    const LanguageProfile profile = select_profile(language, metadata);
    std::string prompt(kCommonRules);
    prompt.reserve(prompt.size() + profile.guidance.size() + profile.specialization.size() +
                   profile.example.source.size() + profile.example.cpp.size() + 256);
    prompt += "\n\n";
    prompt += profile.guidance;
    if (!profile.specialization.empty()) {
        prompt += "\n\n";
        prompt += profile.specialization;
    }
    if (!profile.example.source.empty() && !profile.example.cpp.empty()) {
        prompt += "\n\nWorked example (a style reference only; never copy it into your answer):\n<example_source>\n";
        prompt += profile.example.source;
        prompt += "\n</example_source>\n<example_cpp>\n";
        prompt += profile.example.cpp;
        prompt += "\n</example_cpp>";
    }
    return prompt;
}

namespace {

/// `<structural_hints>` block (or nothing) followed by the tagged source.
void append_hints_and_source(std::string& user, std::string_view tag, SourceLanguage language,
                             const SourceMetadata& metadata, std::string_view source) {
    const std::string hints = render_structural_hints(language, metadata);
    if (!hints.empty()) {
        user += "<structural_hints>\nAutomatic pre-analysis of this input (heuristic; trust the source if they disagree):\n";
        user += hints;
        user += "</structural_hints>\n\n";
    }
    user += '<';
    user += tag;
    user += " language=\"";
    user += to_cli_name(language);
    user += '"';
    if (language == SourceLanguage::Assembly && metadata.assembly.architecture != AsmArchitecture::Unknown) {
        user += " arch=\"";
        user += to_cli_name(metadata.assembly.architecture);
        user += '"';
    }
    user += ">\n";
    user += source;
    if (!source.ends_with('\n')) user += '\n';
    user += "</";
    user += tag;
    user += ">\n\n";
}

}  // namespace

Prompt build_transpile_prompt(SourceLanguage language, std::string_view source, const SourceMetadata& metadata) {
    std::string user;
    user.reserve(source.size() + 2048);
    user += "Translate the following ";
    user += describe_source(language, metadata);
    user += " program into a single complete C++20 translation unit.\n\n";
    append_hints_and_source(user, "source", language, metadata, source);
    user += "Respond with only the ```cpp code block.";
    return {build_system_prompt(language, metadata), std::move(user)};
}

Prompt build_repair_prompt(SourceLanguage language, std::string_view source, std::string_view failed_cpp,
                           std::string_view compiler_name, std::string_view diagnostics,
                           const SourceMetadata& metadata) {
    std::string system = build_system_prompt(language, metadata);
    system +=
        "\n\nYou are now repairing a previous translation that failed to compile. Fix every reported error "
        "and warning that indicates a real defect, keep the program's behaviour identical to the original "
        "source, and return the full corrected translation unit (not a diff).";

    std::string user;
    user.reserve(source.size() + failed_cpp.size() + diagnostics.size() + 2048);
    user += "The C++20 translation below of a ";
    user += describe_source(language, metadata);
    user += " program failed to compile with `";
    user += compiler_name;
    user += "`.\n\n";
    append_hints_and_source(user, "original_source", language, metadata, source);
    user += "<failed_cpp>\n";
    user += failed_cpp;
    if (!failed_cpp.ends_with('\n')) user += '\n';
    user += "</failed_cpp>\n\n<compiler_diagnostics>\n";
    user += truncate_diagnostics(diagnostics);
    user += "\n</compiler_diagnostics>\n\nReturn only the corrected ```cpp code block.";
    return {std::move(system), std::move(user)};
}

Prompt build_test_generation_prompt(SourceLanguage language, std::string_view source,
                                    const SourceMetadata& metadata) {
    std::string system =
        "You are VULCAN's test engineer. You design small, deterministic black-box tests that compare a "
        "program with its C++20 translation by feeding both the same standard input and command-line "
        "arguments and comparing standard output and exit status.\n\n"
        "Rules:\n"
        "1. Propose between 3 and 5 test cases. Cover the normal path and edge cases: empty input, "
        "boundary values (0, 1, the largest values the program handles), negative numbers, and "
        "whitespace or formatting corner cases the program actually reads.\n"
        "2. Every test must be deterministic: no reliance on time, randomness, the environment, files, "
        "the network or hash/set iteration order.\n"
        "3. Only use inputs the program can handle without hanging; keep each payload under 1 KB.\n"
        "4. If the program reads no input, still give at least one case with an empty \"stdin\".\n"
        "5. Reply with exactly one ```json fenced block and nothing else, shaped as:\n"
        "{\"test_cases\": [{\"name\": \"short label\", \"stdin\": \"text fed to stdin\", "
        "\"args\": [\"optional\", \"cli\", \"args\"], \"expected_stdout\": \"what the original "
        "prints\", \"expected_exit_code\": 0}]}\n"
        "Use JSON string escapes (\\n) for newlines. Expected values are your best prediction of the "
        "ORIGINAL program's behaviour.";

    std::string user;
    user.reserve(source.size() + 1024);
    user += "Design behavioural test cases for this ";
    user += describe_source(language, metadata);
    user += " program.\n\n";
    append_hints_and_source(user, "source", language, metadata, source);
    user += "Respond with only the ```json block.";
    return {std::move(system), std::move(user)};
}

namespace {

void append_quoted(std::string& out, std::string_view tag, std::string_view text) {
    out += "<";
    out += tag;
    out += ">\n";
    out += truncate_diagnostics(text, kMaxQuotedOutputChars);
    if (!text.empty() && !text.ends_with('\n')) out += '\n';
    out += "</";
    out += tag;
    out += ">\n";
}

}  // namespace

Prompt build_behavior_repair_prompt(SourceLanguage language, std::string_view source, std::string_view cpp_code,
                                    std::span<const TestCaseOutcome> failures, std::string_view oracle,
                                    const SourceMetadata& metadata) {
    std::string system = build_system_prompt(language, metadata);
    system +=
        "\n\nYou are now repairing a translation that compiles but behaves differently from the original "
        "program. Find the semantic discrepancy (integer division and modulo rounding, overflow, "
        "formatting of numbers and floats, whitespace and newlines, input parsing, iteration order, "
        "exit status, error handling) and fix it so the C++ program prints exactly what the original "
        "prints for every input, not only the cases shown. Return the full corrected translation unit "
        "(not a diff).";

    std::string user;
    user.reserve(source.size() + cpp_code.size() + 4096);
    user += "The C++20 translation below of a ";
    user += describe_source(language, metadata);
    user += " program compiles, but differential testing against `";
    user += oracle;
    user += "` found ";
    user += std::to_string(failures.size());
    user += " failing test case(s).\n\n";
    append_hints_and_source(user, "original_source", language, metadata, source);
    user += "<current_cpp>\n";
    user += cpp_code;
    if (!cpp_code.ends_with('\n')) user += '\n';
    user += "</current_cpp>\n\n";

    const std::size_t shown = std::min(failures.size(), kMaxRepairCases);
    for (std::size_t i = 0; i < shown; ++i) {
        const TestCaseOutcome& failure = failures[i];
        user += "<failing_test name=\"";
        user += failure.name;
        user += "\">\n";
        if (!failure.args.empty()) {
            user += "<args>";
            for (std::size_t a = 0; a < failure.args.size(); ++a) {
                if (a > 0) user += ' ';
                user += '"';
                user += failure.args[a];
                user += '"';
            }
            user += "</args>\n";
        }
        append_quoted(user, "stdin", failure.stdin_data);
        append_quoted(user, "expected_stdout", failure.expected_stdout);
        append_quoted(user, "actual_cpp_stdout", failure.actual_stdout);
        user += "<expected_exit_code>" + std::to_string(failure.expected_exit_code) + "</expected_exit_code>\n";
        user += "<actual_exit_code>" + std::to_string(failure.actual_exit_code) + "</actual_exit_code>\n";
        if (failure.timed_out) user += "<note>The C++ program timed out (possible infinite loop or blocking read).</note>\n";
        if (!failure.actual_stderr.empty()) append_quoted(user, "actual_cpp_stderr", failure.actual_stderr);
        if (!failure.detail.empty()) user += "<difference>" + failure.detail + "</difference>\n";
        user += "</failing_test>\n\n";
    }
    if (failures.size() > shown) {
        user += "(" + std::to_string(failures.size() - shown) + " more failing case(s) not shown.)\n\n";
    }
    user += "Return only the corrected ```cpp code block.";
    return {std::move(system), std::move(user)};
}

std::string truncate_diagnostics(std::string_view diagnostics, std::size_t max_chars) {
    if (diagnostics.size() <= max_chars) return std::string(diagnostics);
    constexpr std::string_view kMarker = "\n... [diagnostics truncated] ...\n";
    const std::size_t keep = max_chars > kMarker.size() ? max_chars - kMarker.size() : 0;
    const std::size_t head = keep * 2 / 3;  // the first errors matter most
    const std::size_t tail = keep - head;
    std::string out(diagnostics.substr(0, head));
    out += kMarker;
    out += diagnostics.substr(diagnostics.size() - tail);
    return out;
}

std::string extract_cpp_code(std::string_view reply) {
    const auto blocks = find_fenced_blocks(reply);
    for (const auto& block : blocks) {
        if (block.tag == "cpp" || block.tag == "c++" || block.tag == "cxx" || block.tag == "cc") {
            return std::string(trim(block.body)) + "\n";
        }
    }
    if (!blocks.empty()) return std::string(trim(blocks.front().body)) + "\n";
    const auto trimmed = trim(reply);
    return trimmed.empty() ? std::string{} : std::string(trimmed) + "\n";
}

std::string extract_json_block(std::string_view reply) {
    const auto blocks = find_fenced_blocks(reply);
    for (const auto& block : blocks) {
        if (block.tag == "json") return std::string(trim(block.body));
    }
    if (!blocks.empty()) return std::string(trim(blocks.front().body));
    const auto open = reply.find_first_of("[{");
    const auto close = reply.find_last_of("]}");
    if (open == std::string_view::npos || close == std::string_view::npos || close < open) {
        return std::string(trim(reply));
    }
    return std::string(reply.substr(open, close - open + 1));
}

}  // namespace vulcan
