#pragma once

#include <m3/theme.hpp>

namespace m3 {

inline bool panel_dim(const Scheme& theme) {
    return theme.surface.r + theme.surface.g + theme.surface.b < 1.5f;
}

inline BlurSpec panel_blur(Color fill, bool dim, float radius, float corner, float light = .56f) {
    const auto neutral = Color::hex(dim ? 0x101114 : 0xffffff);
    auto tint = mix(fill, neutral, dim ? .42f : .32f);
    tint.a = fill.a * (dim ? .56f : light);
    BlurSpec spec{radius, .25f, tint, 0, -1, 0, corner};
    if (fill.a > 0) spec.tone = dim ? BlurTone::Dark : BlurTone::Light;
    return spec;
}

inline Color panel_rim(const Scheme& theme) {
    return theme.onSurface.opacity(panel_dim(theme) ? .13f : .16f);
}

} // namespace m3
