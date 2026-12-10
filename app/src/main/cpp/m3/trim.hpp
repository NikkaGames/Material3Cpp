#pragma once

#include <m3/ui.hpp>

#include <functional>
#include <memory>
#include <vector>

namespace m3 {

inline constexpr int note_trim_min = 1000;

struct NoteRail {
    int ms = 0, first = 0, last = 0;
    std::shared_ptr<const std::vector<m3::ImageBitmap>> frames = {};
    std::function<void(bool)> drag = {};
    std::function<void(int, int, int)> change = {};
    ImageBitmap arrow;
};

// Endpoints and the preview seek use milliseconds in the untrimmed file.
void NoteTimeline(const m3::Modifier& mod, const NoteRail& rail, bool enabled = true);

} // namespace m3
