#pragma once
// Stage 3: behavioural (differential) verification. Runs the original program
// under its reference runtime (python3 / ruby) and the compiled C++20 binary
// on the same test inputs, then compares normalised stdout and exit codes.

#include "vulcan/compiler_verifier.hpp"
#include "vulcan/types.hpp"

#include <chrono>
#include <filesystem>
#include <functional>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace vulcan {

/// Inputs to one behavioural check.
struct BehaviorCheck {
    SourceLanguage language = SourceLanguage::Auto;
    std::string_view source;    ///< Original program text.
    std::string_view cpp_code;  ///< Candidate translation (already known to compile).
    std::span<const BehaviorTestCase> cases;
};

/// Interface used by the pipeline; tests provide fakes.
class IBehaviorVerifier {
public:
    virtual ~IBehaviorVerifier() = default;
    [[nodiscard]] virtual DiffReport verify(const BehaviorCheck& check) const = 0;
};

struct DiffOptions {
    std::chrono::milliseconds run_timeout{10000};  ///< Per program run (reference and C++ each).
    std::chrono::seconds build_timeout{120};       ///< Compile + link of the candidate.
    std::size_t max_output_bytes = 1 << 20;        ///< Per stream; the rest is discarded.
};

/// Looks up an executable by name; defaults to find_executable(). Injectable for tests.
using ExecutableLocator = std::function<std::optional<std::filesystem::path>(std::string_view name)>;

/// A resolved reference interpreter.
struct ReferenceRuntime {
    std::string name;                  ///< e.g. "python3"
    std::vector<std::string> argv;     ///< Interpreter + flags; the script path is appended.
    std::string script_name;           ///< File name the source is written to, e.g. "reference.py".
};

/// Interpreter names tried for a language, in order. VULCAN_PYTHON / VULCAN_RUBY
/// (name or path) are tried first when set. Empty for Assembly / Auto.
[[nodiscard]] std::vector<std::string> reference_interpreter_candidates(SourceLanguage language);

/// Line-ending and whitespace normalisation applied before comparison:
/// CRLF/CR -> LF, trailing spaces/tabs removed from each line, trailing blank lines removed.
[[nodiscard]] std::string normalize_output(std::string_view text);

/// Describes where two normalised outputs first differ ("" when equal).
[[nodiscard]] std::string describe_difference(std::string_view expected, std::string_view actual);

class DiffVerifier final : public IBehaviorVerifier {
public:
    explicit DiffVerifier(CompilerInfo compiler, DiffOptions options = {}, ExecutableLocator locate = {});

    /// Builds the candidate, runs every case against the reference runtime (or,
    /// without one, against trusted expected outputs) and compares the results.
    /// Never throws; missing interpreters yield DiffStatus::SkippedRuntimeMissing.
    [[nodiscard]] DiffReport verify(const BehaviorCheck& check) const override;

    /// Resolves the reference interpreter for `language`, if installed.
    [[nodiscard]] std::optional<ReferenceRuntime> find_reference_runtime(SourceLanguage language) const;

    /// Runs `candidate_argv` (+ case args) on each case and compares it with
    /// `reference_argv` (+ case args), or with the cases' trusted expectations
    /// when `reference_argv` is empty. Each run happens in `work_dir`.
    [[nodiscard]] DiffReport compare_programs(const std::vector<std::string>& reference_argv,
                                              const std::vector<std::string>& candidate_argv,
                                              std::span<const BehaviorTestCase> cases,
                                              const std::filesystem::path& work_dir) const;

private:
    CompilerInfo compiler_;
    DiffOptions options_;
    ExecutableLocator locate_;
};

}  // namespace vulcan
