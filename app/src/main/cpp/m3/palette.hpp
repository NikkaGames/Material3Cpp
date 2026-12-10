#pragma once

#include <m3/ui.hpp>

#include <array>
#include <cstdint>

namespace m3 {

inline constexpr std::array<std::uint32_t, 9> ink_tones{
    0xffff453a, 0xffff8a00, 0xffffd60a, 0xff34c759, 0xff63e6e2,
    0xff0a84ff, 0xffbf5af2, 0xff000000, 0xffffffff
};

using InkTone = std::function<void(std::uint32_t)>;

m3::Color ink_color(std::uint32_t argb);
bool ink_focus(const m3::Engine& ui);
void InkSwatch(m3::Canvas& canvas, m3::Vec2 at, float radius, std::uint32_t argb, float opacity);
void InkPalette(std::uint32_t initial, const InkTone& apply, const m3::Action& blur,
                const m3::Action& pipette, m3::Size room, m3::Insets safe);
void InkLens(m3::Canvas& canvas, m3::Vec2 at, float radius, const m3::ImageBitmap& chip, float phase);

} // namespace m3
