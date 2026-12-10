#pragma once

#include <m3/canvas.hpp>

#include <algorithm>
#include <array>

namespace m3 {

// Nonzero row widths precede trailing zeroes. An empty spec denotes the ordinary camera.
using ColSpec = std::array<int, 3>;
inline constexpr ColSpec col_default{2, 2, 0};
inline constexpr int col_max = 6;
inline constexpr int col_photo_h = 1920;
inline constexpr std::array<ColSpec, 10> col_specs{{
    {1, 1, 0}, {2, 0, 0}, {2, 1, 0}, {1, 2, 0}, {1, 1, 1},
    {3, 0, 0}, {2, 2, 0}, {1, 2, 2}, {2, 2, 1}, {2, 2, 2},
}};

inline int col_count(ColSpec layout) {
    return layout[0] + layout[1] + layout[2];
}

inline bool col_valid(ColSpec layout) {
    const int count = col_count(layout);
    return count >= 2 && count <= col_max && layout[0] > 0 &&
        (layout[1] > 0 || layout[2] == 0) &&
        std::all_of(layout.begin(), layout.end(), [](int cols) { return cols >= 0 && cols <= 3; });
}

inline std::array<m3::Rect, col_max> col_rects(ColSpec layout, m3::Rect box) {
    std::array<m3::Rect, col_max> cells{};
    const int rows = 1 + int(layout[1] > 0) + int(layout[2] > 0);
    const float h = box.h / rows;
    int slot = 0;
    for (int row = 0; row < rows && layout[row] > 0; ++row) {
        const float w = box.w / layout[row];
        for (int col = 0; col < layout[row]; ++col)
            cells[slot++] = {box.x + w * col, box.y + h * row, w, h};
    }
    return cells;
}

} // namespace m3
