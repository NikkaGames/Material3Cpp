#pragma once

#include <m3/cut_mask.hpp>
#include <m3/framing.hpp>

namespace m3 {
// The subject provider returns a cancellation action and delivers results on the UI thread.
struct CutOps {
    std::function<Action(const ImageBitmap&, CutDone)> subjects;
    bool reduced = false;
    // Toolbar artwork in pick, erase, restore and outline order.
    std::array<ImageBitmap, 4> icons;
};

void CutView(const std::shared_ptr<CutMask>& edit, const CropPose& frame, bool reopen, bool active,
             m3::Insets safe, const CutOps& ops, const m3::Action& close, const m3::Action& apply);
}
