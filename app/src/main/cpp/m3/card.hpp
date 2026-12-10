#pragma once

#include <m3/ui.hpp>

#include <cmath>

namespace m3 {

inline constexpr float card_gap = 12.f;
inline constexpr float card_pad = 18.f;
inline constexpr float card_rad = 18.f;

inline float luma(m3::Color color) {
    const auto linear = [](float value) {
        return value <= .04045f ? value / 12.92f : std::pow((value + .055f) / 1.055f, 2.4f);
    };
    return .2126f * linear(color.r) + .7152f * linear(color.g) + .0722f * linear(color.b);
}

inline m3::Color card_fill(bool raised = false) {
    const auto& ink = m3::colorScheme();
    const float tone = luma(ink.background) < .5f ? .11f : .05f;
    return m3::mix(ink.background, ink.onSurface, tone + (raised ? .03f : 0.f));
}

inline m3::Modifier card_face(bool first = true, bool last = true) {
    auto mod = m3::Modifier{}.fillMaxWidth().radius(card_rad).clip().background(card_fill());
    if (first && last) return mod;
    const float top = first ? card_rad : 0;
    const float bot = last ? card_rad : 0;
    return mod.corners(top, top, bot, bot);
}

inline m3::TextFieldOptions form_field() {
    const auto& ink = m3::colorScheme();
    m3::TextFieldOptions field;
    field.min_height = 44;
    field.corner = 12;
    field.padding_x = 12;
    field.padding_y = 9;
    field.background = card_fill(true);
    field.outline = ink.outline.opacity(.26f);
    return field;
}

} // namespace m3
