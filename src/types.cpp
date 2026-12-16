#include "vulcan/types.hpp"

#include <algorithm>
#include <cctype>

namespace vulcan {
namespace {

std::string to_lower(std::string_view text) {
    std::string lowered(text);
    std::transform(lowered.begin(), lowered.end(), lowered.begin(),
                   [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
    return lowered;
}

}  // namespace

std::string_view to_display_name(SourceLanguage language) noexcept {
    switch (language) {
        case SourceLanguage::Python: return "Python";
        case SourceLanguage::Ruby: return "Ruby";
        case SourceLanguage::Assembly: return "Assembly";
        case SourceLanguage::Auto: return "Auto";
    }
    return "Unknown";
}

std::string_view to_display_name(DiffStatus status) noexcept {
    switch (status) {
        case DiffStatus::NotRun: return "not run";
        case DiffStatus::Passed: return "passed";
        case DiffStatus::Mismatch: return "mismatch";
        case DiffStatus::SkippedRuntimeMissing: return "skipped (runtime missing)";
        case DiffStatus::BuildFailed: return "build failed";
        case DiffStatus::Error: return "error";
    }
    return "unknown";
}

std::string_view to_cli_name(SourceLanguage language) noexcept {
    switch (language) {
        case SourceLanguage::Python: return "python";
        case SourceLanguage::Ruby: return "ruby";
        case SourceLanguage::Assembly: return "asm";
        case SourceLanguage::Auto: return "auto";
    }
    return "unknown";
}

std::string_view to_cli_name(LlmProvider provider) noexcept {
    switch (provider) {
        case LlmProvider::Auto: return "auto";
        case LlmProvider::Anthropic: return "anthropic";
        case LlmProvider::OpenAI: return "openai";
        case LlmProvider::Local: return "local";
    }
    return "unknown";
}

std::string_view to_display_name(LlmProvider provider) noexcept {
    switch (provider) {
        case LlmProvider::Auto: return "Auto";
        case LlmProvider::Anthropic: return "Anthropic";
        case LlmProvider::OpenAI: return "OpenAI";
        case LlmProvider::Local: return "Local server";
    }
    return "Unknown";
}

std::optional<LlmProvider> parse_llm_provider(std::string_view text) {
    const std::string lowered = to_lower(text);
    if (lowered == "auto") return LlmProvider::Auto;
    if (lowered == "anthropic" || lowered == "claude") return LlmProvider::Anthropic;
    if (lowered == "openai") return LlmProvider::OpenAI;
    if (lowered == "local" || lowered == "ollama" || lowered == "llama.cpp" || lowered == "llamacpp" ||
        lowered == "lmstudio" || lowered == "lm-studio") {
        return LlmProvider::Local;
    }
    return std::nullopt;
}

std::optional<SourceLanguage> parse_language(std::string_view text) {
    const std::string lowered = to_lower(text);
    if (lowered == "auto") return SourceLanguage::Auto;
    if (lowered == "python" || lowered == "py") return SourceLanguage::Python;
    if (lowered == "ruby" || lowered == "rb") return SourceLanguage::Ruby;
    if (lowered == "asm" || lowered == "assembly") return SourceLanguage::Assembly;
    if (const auto arch = parse_asm_architecture(lowered); arch && *arch != AsmArchitecture::Unknown) {
        return SourceLanguage::Assembly;
    }
    return std::nullopt;
}

std::string_view to_id(Construct construct) noexcept {
    switch (construct) {
        case Construct::FloorDivision: return "floor_division";
        case Construct::Modulo: return "modulo";
        case Construct::NegativeIndexing: return "negative_indexing";
        case Construct::Slicing: return "slicing";
        case Construct::Comprehension: return "comprehension";
        case Construct::Generator: return "generator";
        case Construct::Dictionary: return "dictionary";
        case Construct::Set: return "set";
        case Construct::StringOps: return "string_ops";
        case Construct::Sorting: return "sorting";
        case Construct::Exceptions: return "exceptions";
        case Construct::Classes: return "classes";
        case Construct::LargeIntegers: return "large_integers";
        case Construct::Lambdas: return "lambdas";
        case Construct::Blocks: return "blocks";
        case Construct::EachIterator: return "each_iterator";
        case Construct::MapSelect: return "map_select";
        case Construct::InjectReduce: return "inject_reduce";
        case Construct::Symbols: return "symbols";
        case Construct::Ranges: return "ranges";
        case Construct::Accessors: return "accessors";
        case Construct::Mixins: return "mixins";
        case Construct::NilHandling: return "nil_handling";
    }
    return "unknown";
}

std::string_view to_display_name(AsmArchitecture arch) noexcept {
    switch (arch) {
        case AsmArchitecture::X86_64: return "x86-64";
        case AsmArchitecture::AArch64: return "AArch64 (ARM64)";
        case AsmArchitecture::Arm32: return "ARM32 (A32/Thumb)";
        case AsmArchitecture::Unknown: break;
    }
    return "unknown architecture";
}

std::string_view to_display_name(AsmSyntax syntax) noexcept {
    switch (syntax) {
        case AsmSyntax::Intel: return "Intel (NASM/MASM)";
        case AsmSyntax::Att: return "AT&T (GAS)";
        case AsmSyntax::ArmGnu: return "GNU ARM unified";
        case AsmSyntax::Unknown: break;
    }
    return "unknown syntax";
}

std::string_view to_display_name(TargetOs os) noexcept {
    switch (os) {
        case TargetOs::Linux: return "Linux";
        case TargetOs::MacOS: return "macOS";
        case TargetOs::Windows: return "Windows";
        case TargetOs::Unknown: break;
    }
    return "unknown OS";
}

std::string_view to_display_name(CallingConvention convention) noexcept {
    switch (convention) {
        case CallingConvention::SysV: return "System V AMD64";
        case CallingConvention::Win64: return "Microsoft x64";
        case CallingConvention::Aapcs64: return "AAPCS64";
        case CallingConvention::Aapcs32: return "AAPCS (32-bit)";
        case CallingConvention::Unknown: break;
    }
    return "unknown calling convention";
}

std::string_view to_cli_name(AsmArchitecture arch) noexcept {
    switch (arch) {
        case AsmArchitecture::X86_64: return "x86-64";
        case AsmArchitecture::AArch64: return "arm64";
        case AsmArchitecture::Arm32: return "arm32";
        case AsmArchitecture::Unknown: break;
    }
    return "auto";
}

std::optional<AsmArchitecture> parse_asm_architecture(std::string_view text) {
    const std::string lowered = to_lower(text);
    if (lowered == "auto") return AsmArchitecture::Unknown;
    if (lowered == "x86-64" || lowered == "x86_64" || lowered == "amd64" || lowered == "x64") {
        return AsmArchitecture::X86_64;
    }
    if (lowered == "arm64" || lowered == "aarch64") return AsmArchitecture::AArch64;
    if (lowered == "arm" || lowered == "arm32" || lowered == "armv7" || lowered == "aarch32" ||
        lowered == "thumb") {
        return AsmArchitecture::Arm32;
    }
    return std::nullopt;
}

}  // namespace vulcan
