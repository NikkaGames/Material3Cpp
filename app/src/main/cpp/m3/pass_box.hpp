#pragma once

#include <m3/pass_field.hpp>

namespace m3 {

inline void PassBox(const State<std::string>& value, const char* id, TextFieldOptions options) {
    options.keyboard_type = KeyboardType::Password;
    const auto show = remember<bool>(std::string(id) + "_reveal", false, options.label);
    const bool enabled = options.enabled;
    const bool visible = show.get() && enabled;
    if (auto send = options.on_ime_action)
        options.on_ime_action = [show, send](ImeAction action) { show.set(false); send(action); };
    const auto tint = colorScheme().onSurfaceVariant.opacity(enabled ? 1.f : .38f);
    const std::string tag = std::string(id) + "_eye";
    Box(Modifier{}.fillMaxWidth().widthIn(0, 440), [&] {
        pass_input(value.get(), [value](std::string text) { value.set(std::move(text)); },
                   Modifier{}.fillMaxWidth().key(id), options, visible, 38);
        Box(Modifier{}.align(Alignment::CenterEnd).size(44, 44).offset(-4, 4)
                .radius(22).clip().preserveFocus().clickable([show] { show.set(!show.get()); }, enabled).key(tag), [&] {
            CanvasDraw(Modifier{}.size(24, 24).input(false), [visible, tint](Canvas& canvas, Rect box, float alpha) {
                constexpr std::array<Vec2, 9> edge{{
                    {2.5f, 0}, {4.5f, 2.6f}, {6.8f, 4.3f}, {9.4f, 5.4f}, {12, 5.7f},
                    {14.6f, 5.4f}, {17.2f, 4.3f}, {19.5f, 2.6f}, {21.5f, 0}
                }};
                const auto ink = tint.opacity(alpha);
                for (float side : {1.f, -1.f})
                    for (std::size_t i = 1; i < edge.size(); ++i) {
                        const auto point = [&](Vec2 at) { return Vec2{box.x + at.x, box.y + 12 + side * at.y}; };
                        canvas.line(point(edge[i - 1]), point(edge[i]), 1.65f, ink);
                    }
                canvas.rect({box.x + 9, box.y + 9, 6, 6}, 3, ink);
                if (visible) canvas.line({box.x + 3.8f, box.y + 3.8f}, {box.x + 20.2f, box.y + 20.2f}, 1.8f, ink);
            }, {}, DrawTime::Content);
        }, Alignment::Center);
    });
}

} // namespace m3
