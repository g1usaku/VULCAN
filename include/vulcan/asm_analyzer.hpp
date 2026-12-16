#pragma once
// Structural pre-scan of assembly inputs: architecture (x86-64 / AArch64 /
// ARM32), assembler syntax, target OS, calling convention, functions and
// notable instruction classes. Pure text heuristics; never executes anything.

#include "vulcan/types.hpp"

#include <string_view>

namespace vulcan {

/// Per-architecture evidence collected by the scanner; useful for tests and diagnostics.
struct ArchitectureScores {
    int x86_64 = 0;
    int aarch64 = 0;
    int arm32 = 0;
};

/// Scores registers, mnemonics and directives that are specific to each architecture.
[[nodiscard]] ArchitectureScores score_architectures(std::string_view source);

/// Best-scoring architecture, or Unknown when there is no evidence or a tie.
[[nodiscard]] AsmArchitecture detect_asm_architecture(std::string_view source);

/// Default calling convention for an architecture / OS pair
/// (x86-64: Win64 on Windows, System V otherwise; ARM: AAPCS64 / AAPCS).
[[nodiscard]] CallingConvention default_calling_convention(AsmArchitecture arch, TargetOs os) noexcept;

/// Full structural analysis of an assembly listing.
[[nodiscard]] AsmMetadata analyze_assembly(std::string_view source);

}  // namespace vulcan
