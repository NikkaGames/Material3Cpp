#pragma once

#include <m3/ui.hpp>

namespace m3 {

// Rows have stable, unique IDs. A completed drop reports the source and destination indices.
void SortList(const std::vector<int>& ids, const Modifier& mod,
              std::function<void(int, int)> move, const std::function<void(int)>& row,
              bool reduced = false);

} // namespace m3
