#pragma once

#include <m3/canvas.hpp>
#include <functional>
#include <string_view>

namespace m3 {

class GlCanvas;

struct EmoFrame {
    ImageBitmap image;
    bool tint = false;
};

// An empty frame keeps the shaped glyph's normal artwork. The callback runs
// during paint for visible emoji and receives the slot size in physical pixels.
// Return the artwork without reentering the canvas.
using EmoPaint = std::function<EmoFrame(std::string_view glyph, int pixels)>;

// Bind between frames on the canvas's GL thread. Release clears the binding.
void set_emo_paint(GlCanvas& canvas, EmoPaint paint);

} // namespace m3
