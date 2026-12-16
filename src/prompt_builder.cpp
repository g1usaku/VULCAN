#include "vulcan/prompt_builder.hpp"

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

constexpr std::string_view kPythonGuidance = R"(Python -> C++20 guidance:
- Infer one concrete static type per variable from how it is used; use `std::variant` only for genuinely heterogeneous values.
- `int` -> `std::int64_t` (note it if values could exceed 64 bits); `float` -> `double`; `str` -> `std::string`; `bool` -> `bool`; `None` -> `std::optional` / `std::nullopt`.
- `list` -> `std::vector`; `tuple` -> `std::tuple`/`std::pair` or a small struct; `set` -> `std::set`/`std::unordered_set`; `dict` -> `std::unordered_map`, but preserve insertion order whenever iteration order is observable (e.g. a `std::vector` of keys alongside the map).
- Preserve Python semantics exactly: floor division `//` and `%` round toward negative infinity, `print` separates arguments with a space and ends with a newline, `range` bounds, slicing, string `split`/`join`, sorting stability (`std::stable_sort`).
- Classes -> classes or structs with constructors; `__str__`/`__repr__` -> `operator<<`; exceptions -> C++ exceptions derived from `std::exception`; `with` blocks -> RAII scopes; generators -> functions returning `std::vector` or small iterator classes; comprehensions -> loops or ranges.
- `if __name__ == "__main__":` body becomes `main()`.)";

constexpr std::string_view kRubyGuidance = R"(Ruby -> C++20 guidance:
- Infer concrete static types from usage; `Integer` -> `std::int64_t`, `Float` -> `double`, `String` -> `std::string`, `Symbol` -> `enum class` or `std::string_view` constants, `nil` -> `std::optional`.
- `Array` -> `std::vector`; `Hash` -> `std::unordered_map`, preserving insertion order whenever iteration order is observable; `Range` -> explicit loops or `std::views::iota`.
- Blocks, procs and lambdas -> C++ lambdas; `each`/`map`/`select`/`reject`/`reduce`/`each_with_index` -> range-based for loops, `<algorithm>` or `<ranges>`.
- Preserve Ruby output semantics: `puts` prints each array element on its own line and appends a newline; `print` adds none; `p` prints `inspect` form; string interpolation `#{}` -> stream insertion; integer division rounds toward negative infinity.
- Classes -> classes with constructors (`initialize`); `attr_reader`/`attr_accessor` -> const getters/setters; `to_s` -> `operator<<`; modules -> namespaces; mixins -> composition or templates; `raise`/`rescue` -> exceptions derived from `std::exception`.
- Top-level script statements become the body of `main()`.)";

constexpr std::string_view kAssemblyGuidance = R"(x86-64 Assembly -> C++20 guidance (lifting):
- Accept NASM/Intel or GAS/AT&T syntax. Recover functions from labels and `call`/`ret`, and structured control flow (if/else, while, for, switch) from compares and conditional jumps; never emit `goto` unless the control flow is irreducible.
- Recover parameters and return values from the calling convention (System V: rdi, rsi, rdx, rcx, r8, r9 -> rax; Win64: rcx, rdx, r8, r9 -> rax).
- Derive types from operand sizes and instructions: byte/word/dword/qword -> `std::uint8_t`/`std::uint16_t`/`std::uint32_t`/`std::uint64_t`; signed vs unsigned from `jg`/`jl`/`sar`/`imul`/`idiv` vs `ja`/`jb`/`shr`/`mul`/`div`. Use unsigned types where wraparound is relied upon.
- `.data`/`.rodata`/`section .data` -> `constexpr std::array` or `std::string_view` constants; `.bss` -> zero-initialised `std::array`.
- Linux `syscall` write(1, ...) -> `std::cout`; exit/exit_group -> return the exit status from `main()`; libc calls (`printf`, `puts`) -> stream output with identical text.
- Produce readable code: do not emulate registers, flags or the stack unless the program's behaviour depends on them.)";

std::string_view guidance_for(SourceLanguage language) {
    switch (language) {
        case SourceLanguage::Python: return kPythonGuidance;
        case SourceLanguage::Ruby: return kRubyGuidance;
        case SourceLanguage::Assembly: return kAssemblyGuidance;
        case SourceLanguage::Auto: break;
    }
    return {};
}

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

std::string build_system_prompt(SourceLanguage language) {
    std::string prompt(kCommonRules);
    prompt += "\n\n";
    prompt += guidance_for(language);
    return prompt;
}

Prompt build_transpile_prompt(SourceLanguage language, std::string_view source) {
    const std::string_view name = to_display_name(language);
    std::string user;
    user.reserve(source.size() + 256);
    user += "Translate the following ";
    user += name;
    user += " program into a single complete C++20 translation unit.\n\n<source language=\"";
    user += to_cli_name(language);
    user += "\">\n";
    user += source;
    if (!source.ends_with('\n')) user += '\n';
    user += "</source>\n\nRespond with only the ```cpp code block.";
    return {build_system_prompt(language), std::move(user)};
}

Prompt build_repair_prompt(SourceLanguage language, std::string_view source, std::string_view failed_cpp,
                           std::string_view compiler_name, std::string_view diagnostics) {
    std::string system = build_system_prompt(language);
    system +=
        "\n\nYou are now repairing a previous translation that failed to compile. Fix every reported error "
        "and warning that indicates a real defect, keep the program's behaviour identical to the original "
        "source, and return the full corrected translation unit (not a diff).";

    std::string user;
    user.reserve(source.size() + failed_cpp.size() + diagnostics.size() + 512);
    user += "The C++20 translation below failed to compile with `";
    user += compiler_name;
    user += "`.\n\n<original_source language=\"";
    user += to_cli_name(language);
    user += "\">\n";
    user += source;
    if (!source.ends_with('\n')) user += '\n';
    user += "</original_source>\n\n<failed_cpp>\n";
    user += failed_cpp;
    if (!failed_cpp.ends_with('\n')) user += '\n';
    user += "</failed_cpp>\n\n<compiler_diagnostics>\n";
    user += truncate_diagnostics(diagnostics);
    user += "\n</compiler_diagnostics>\n\nReturn only the corrected ```cpp code block.";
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

}  // namespace vulcan
