#pragma once

#include <m3/collage.hpp>

namespace m3 {

struct RecArt {
    ImageBitmap flip;
    std::array<ImageBitmap, 3> flash;
};

struct RecUi {
    bool open = true, busy = false, ready = false, video = false, running = false;
    bool denied = false, col_menu = false, reduced = false;
    int flash = 0, lamp = 0;
    std::string issue;
    ColSpec layout{}, preset = col_default;
    ColCells cells;
    ColOps col_ops;
    ColFrame frame;
    ImageBitmap cover;
    Action exit, closed, browse, retry, flip, lamp_act, mode, snap, record;
    Action col_toggle, col_close, col_flat, col_next;
    std::function<void(ColSpec)> col_pick;
    std::function<void(float)> zoom, zoom_to;
    std::function<void(float, float)> focus;
    std::function<void(bool)> end;
};

void RecCamera(const RecUi& rec, const RecArt& art, Insets safe);

} // namespace m3
