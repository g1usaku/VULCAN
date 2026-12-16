#pragma once
// Behavioural test cases for Stage 3: loading them from a JSON file, a
// directory of payload files or inline JSON (--test-inputs), and parsing the
// cases an LLM generated (--auto-tests).

#include "vulcan/types.hpp"

#include <cstddef>
#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

namespace vulcan {

inline constexpr std::size_t kMaxTestCases = 64;            ///< Per run, from any source.
inline constexpr std::size_t kMaxGeneratedTestCases = 8;    ///< Extra LLM-proposed cases are dropped.
inline constexpr std::uintmax_t kMaxTestFileBytes = 1024 * 1024;  ///< Per JSON / payload file.

struct TestCaseLoadResult {
    std::vector<BehaviorTestCase> cases;
    std::string error;  ///< Empty on success.

    [[nodiscard]] bool ok() const noexcept { return error.empty(); }
};

/// Parses test cases from JSON. Accepted shapes: an array, or an object with a
/// "test_cases" (or "tests") array. Each element is either a string (the stdin
/// payload) or an object with optional keys:
///   "name", "stdin" | "input", "args" (array of strings),
///   "expected_stdout" | "expected_output", "expected_exit_code" | "exit_code".
/// `trusted` marks whether expected outputs may serve as an oracle.
[[nodiscard]] TestCaseLoadResult parse_test_cases_json(std::string_view json_text, bool trusted = true);

/// Loads --test-inputs: an existing directory (`<name>.in` stdin payloads with
/// optional `<name>.args` one argument per line, `<name>.out` expected stdout
/// and `<name>.exit` expected exit code; symlinks are rejected), an existing
/// JSON file, or inline JSON text starting with '[' or '{'.
[[nodiscard]] TestCaseLoadResult load_test_cases(std::string_view spec);

/// Parses the reply to build_test_generation_prompt(): a ```json block (or bare
/// JSON). Generated expectations are marked untrusted; at most
/// kMaxGeneratedTestCases cases are kept.
[[nodiscard]] TestCaseLoadResult parse_generated_test_cases(std::string_view llm_reply);

}  // namespace vulcan
