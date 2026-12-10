#pragma once

#include <m3/col_spec.hpp>

#include <m3/ui.hpp>

namespace m3 {

ColSpec col_delete(ColSpec layout, int slot);

using ColFrame = std::function<m3::ImageBitmap()>;
struct ColCell {
    std::uint64_t id = 0;
    ColFrame frame;
    float volume = 0;
    bool video = false;
};
using ColCells = std::array<ColCell, col_max>;

struct ColOps {
    m3::Gestures camera;
    std::function<void(int, int)> swap;
    std::function<void(int)> retake, remove;
    std::function<void(int, float)> volume;
    std::function<void(std::uint64_t)> listen;
};

void CollageView(ColSpec layout, const ColCells& cells, const ColFrame& camera,
                 const ColOps& ops, bool enabled, m3::Insets safe);
void CollageButton(ColSpec layout, bool active, bool crossed, m3::Action action,
                   const m3::Modifier& mod = {});
void CollagePicker(bool open, ColSpec layout, std::function<void(ColSpec)> choose,
                   const m3::Modifier& mod = {});

} // namespace m3
