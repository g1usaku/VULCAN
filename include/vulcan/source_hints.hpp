#pragma once
// Cheap pre-scan of Python / Ruby inputs for constructs whose C++ translation
// needs extra care (floor division, negative indexing, blocks, inject, ...).
// The result feeds the prompt so the LLM is reminded of the exact pitfalls.

#include "vulcan/types.hpp"

#include <string_view>
#include <vector>

namespace vulcan {

/// Constructs found in a Python program, sorted by enum order and unique.
[[nodiscard]] std::vector<Construct> scan_python_constructs(std::string_view source);

/// Constructs found in a Ruby program, sorted by enum order and unique.
[[nodiscard]] std::vector<Construct> scan_ruby_constructs(std::string_view source);

/// Dispatches on the language; returns an empty list for Assembly / Auto.
[[nodiscard]] std::vector<Construct> scan_constructs(SourceLanguage language, std::string_view source);

}  // namespace vulcan
