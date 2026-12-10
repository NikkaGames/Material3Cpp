#include <m3/play_bar.hpp>

#include <m3/haze.hpp>
#include <m3/components.hpp>
#include <m3/motion.hpp>
#include <algorithm>
#include <array>
#include <cmath>
#include <utility>

namespace m3 {
namespace {

constexpr int rate_min = 20, rate_max = 300, rate_one = 100, rate_step = 10;
constexpr TextOptions single{1, false, TextAlign::Start, TextOverflow::Ellipsis};

std::string rate_tag(int rate) {
    const int frac = rate % rate_one / rate_step;
    auto text = std::to_string(rate / rate_one);
    if (frac) text += "." + std::to_string(frac);
    return text + "×";
}

int next_rate(int rate) {
    if (rate <= 110) return 150;
    if (rate <= 160) return 200;
    return rate_one;
}

void RateTrack(int speed, const std::function<void(int)>& change) {
    const auto& theme = colorScheme();
    const auto drag = remember<Vec2>("rate_drag", {});
    const auto apply = [change](float rate) {
        if (change) change(std::clamp(static_cast<int>(std::lround(rate / rate_step)) * rate_step, rate_min, rate_max));
    };
    Gestures touch;
    touch.tap = [apply](TouchAt at) {
        constexpr float edge = 5;
        if (at.box.w <= 2 * edge) return;
        const float part = (at.at.x - at.box.x - edge) / (at.box.w - 2 * edge);
        apply(rate_min + (rate_max - rate_min) * part);
    };
    touch.drag_from = [drag, speed](TouchAt at) {
        if (at.box.w <= 0) return false;
        drag.set({static_cast<float>(speed), at.box.w});
        return true;
    };
    touch.pan = [drag, apply](Vec2 delta) {
        const auto start = drag.get();
        if (start.y > 0) apply(start.x + (rate_max - rate_min) * delta.x / start.y);
    };
    const auto tag = rate_tag(speed);
    const float part = static_cast<float>(speed - rate_min) / (rate_max - rate_min);
    const float font = 15 * fontScale();
    CanvasDraw(Modifier{}.fillMaxWidth().height(40).gestures(std::move(touch)).key("rate_slide"),
        [=](Canvas& canvas, Rect box, float alpha) {
            const auto weight = FontWeight::Medium;
            const auto text = canvas.textBounds(tag, font, weight);
            const Vec2 origin{box.x + 18, box.y + (box.h - text.h) / 2 - text.y};
            canvas.rect(box, 6, theme.surfaceContainerHighest.opacity(alpha * .9f));
            canvas.text(origin, tag, font, theme.onSurface.opacity(alpha), weight);
            if (part > 0) {
                canvas.clip({box.x, box.y, box.w * part, box.h});
                canvas.rect(box, 6, theme.primary.opacity(alpha));
                canvas.text(origin, tag, font, theme.onPrimary.opacity(alpha), weight);
                canvas.unclip();
            }
        });
}

void RateMenu(int speed, const VoiceBtns& buttons, const State<bool>& menu) {
    const Action close = [menu] { menu.set(false); };
    DropdownMenu(menu.get(), close, Modifier{}.width(220).radius(14).padding(0, 4)
            .align(Alignment::TopEnd).key("voice_rates"), [&] {
        const auto& theme = colorScheme();
        Box(Modifier{}.fillMaxWidth().padding(8, 4), [&] { RateTrack(speed, buttons.speed); });
        Divider();
        constexpr std::array<std::pair<int, const char*>, 6> presets{{
            {50, "Slow"}, {100, "Normal"}, {120, "Medium"},
            {150, "Fast"}, {170, "Very Fast"}, {200, "Super Fast"}
        }};
        for (const auto& preset : presets) {
            const int rate = preset.first;
            const auto selected = rate == speed;
            const auto ink = selected ? theme.primary : theme.onSurface;
            DropdownMenuItem([&] {
                Row(Modifier{}.fillMaxWidth(), [&] {
                    Text(rate_tag(rate), single, 14, Modifier{}.width(36), ink, FontWeight::Medium);
                    Text(preset.second, single, 15, Modifier{}.weight(1), ink);
                }, 5, Arrangement::Start, Alignment::CenterVertically);
            }, [=] {
                if (buttons.speed) buttons.speed(rate);
                close();
            }, Modifier{}.key("voice_rate_" + std::to_string(rate)), {}, [=] {
                if (selected) Icon(IconName::Check, 18, {}, theme.primary);
            });
        }
    }, "voice_speed", false, MenuStyle::Glass);
}

} // namespace

void PaintVoice(m3::Canvas& canvas, m3::Vec2 center, float part, m3::Color ink, float px, float scale) {
    const auto [x, y] = center;
    if (part < 1) {
        const auto color = ink.opacity(1 - part);
        const float width = 13 * scale;
        for (float dx = 0; dx < width; dx += px) {
            const float at = x - 4 * scale + dx;
            const float half = 8 * scale * (1 - dx / width);
            canvas.line({at, y - half}, {at, y + half}, px, color);
        }
    }
    if (part > 0) {
        const auto color = ink.opacity(part);
        canvas.rect({x - 5 * scale, y - 7 * scale, 3.5f * scale, 14 * scale}, scale, color);
        canvas.rect({x + 1.5f * scale, y - 7 * scale, 3.5f * scale, 14 * scale}, scale, color);
    }
}

void VoiceGlyph(bool playing, m3::Color ink) {
        const float px = 1.f / density();
    const float part = animateFloatAsState(playing ? 1.f : 0.f, "voice_icon", tween(170, FastOutSlowInEasing));
    CanvasDraw(Modifier{}.fillMaxSize().input(false), [=](Canvas& canvas, Rect box, float alpha) {
        PaintVoice(canvas, {box.x + box.w / 2, box.y + box.h / 2}, part, ink.opacity(alpha), px, 1);
    });
}

VoiceStrip VoiceHud(const VoiceLine& line, const VoiceBtns& buttons, bool joined) {
        const bool visible = !line.id.empty();
    const auto menu = remember<bool>("voice_rate", false, line.id);
    const auto part = animateFloatAsState(visible ? 1.f : 0.f, "voice_strip", tween(200, FastOutSlowInEasing));
    using Titles = std::pair<std::string, std::string>;
    const auto names = remember<Titles>("voice_author", {{}, line.author});
    const auto& prior = names.get().first;
    const auto& title = names.get().second;
    if (visible && title != line.author) SideEffect([names, part, title, author = line.author] {
        names.set({part >= 1 ? title : std::string{}, author});
    });
    if (part <= 0) return {};

    const auto roll = remember<float>("voice_roll", prior.empty() ? 1.f : 0.f, prior, title);
    if (roll.get() < 1) LaunchedEffect("voice_name:" + title, [roll](const TaskContext& tick) {
        const float fraction = std::min(1.f, static_cast<float>(tick.elapsed / .16));
        roll.set(easing::decel(fraction));
        return fraction >= 1 ? TaskStep::done() : TaskStep::nextFrame();
    });
    const float height = 36 * part;
    const auto current = visible && part < 1 ? line.author : title;
    const auto phase = roll.get();
    return {[=] {
        const auto& theme = colorScheme();
        const auto bar = Modifier{}.fillMaxWidth().height(height).clip().hitBlock().input(visible).key("voice_strip");
        const Content controls = [&] {
            Row(Modifier{}.fillMaxWidth().height(36).offset(0, height - 36).padding(3, 0), [&] {
                Box(Modifier{}.size(36, 36).radius(18).clip().clickable(buttons.play, bool(buttons.play))
                        .preserveFocus().key("voice_strip_play"), [&] {
                    if (line.loading)
                        CircularProgressIndicator(-1, Modifier{}.size(15, 15).contentColor(theme.primary));
                    else VoiceGlyph(line.playing, theme.primary);
                }, Alignment::Center);
                Box(Modifier{}.weight(1).fillMaxHeight().clip().clickable(buttons.jump, bool(buttons.jump))
                        .preserveFocus().key("voice_strip_jump"), [&] {
                    const auto label = [&](const std::string& name, float offset, float alpha, const char* key) {
                        Row(Modifier{}.fillMaxSize().offset(0, offset).alpha(alpha).key(key), [&] {
                            if (!name.empty()) Text(name, single, 14, Modifier{}.weight(1, false),
                                                   theme.onSurface, FontWeight::Bold);
                            if (!line.detail.empty()) Text(line.detail, single, 14, {}, theme.onSurfaceVariant);
                        }, 5, Arrangement::Start, Alignment::CenterVertically);
                    };
                    if (phase < 1) label(prior, -10 * phase, 1 - phase, "voice_title_prev");
                    label(current, 10 * (1 - phase), phase, "voice_title_now");
                });
                if (buttons.speed) {
                    Gestures press;
                    press.tap = [set = buttons.speed, speed = line.speed](TouchAt) { set(next_rate(speed)); };
                    press.hold = [menu, cue = buttons.hold](TouchAt) {
                        if (cue) cue();
                        menu.set(true);
                    };
                    Box(Modifier{}.size(36, 36).radius(18).clip().gestures(std::move(press))
                            .preserveFocus().key("voice_speed"), [&] {
                        const auto ink = line.speed == rate_one ? theme.onSurfaceVariant : theme.primary;
                        Box(Modifier{}.minSize(24, 18).radius(5).border(ink, 1.3f).padding(3, 0), [&] {
                            Text(rate_tag(line.speed), single, 11, {}, ink, FontWeight::Bold);
                        }, Alignment::Center);
                    }, Alignment::Center);
                }
                IconButton(IconName::Close, buttons.stop,
                    Modifier{}.size(36, 36).preserveFocus().key("voice_strip_stop"));
            }, 1, Arrangement::Start, Alignment::CenterVertically);
        };
        if (joined) Box(bar, controls);
        else HazeBar(bar, theme.surface, -1, controls);
        if (visible && buttons.speed) RateMenu(line.speed, buttons, menu);
    }, height};
}

} // namespace m3
