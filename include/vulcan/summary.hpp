#pragma once
// Plain-text summary tables of a transpilation run (compilation + behavioural tests).

#include "vulcan/types.hpp"

#include <string>
#include <string_view>
#include <vector>

namespace vulcan {

/// Renders an ASCII table; every row must have headers.size() cells. Cells
/// longer than `max_cell_width` are cut with "..." and newlines become spaces.
[[nodiscard]] std::string render_table(const std::vector<std::string>& headers,
                                       const std::vector<std::vector<std::string>>& rows,
                                       std::size_t max_cell_width = 48);

/// Stage overview (language, compilation, behaviour, repairs) followed, when
/// differential tests ran, by one row per test case.
[[nodiscard]] std::string render_summary(const TranspileResult& result);

}  // namespace vulcan
