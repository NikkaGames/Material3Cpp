#include <m3/palette.hpp>

#include <m3/components.hpp>

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <optional>

namespace m3 {
namespace {

constexpr std::uint32_t opaque = 0xff000000;
const auto white = Color::hex(0xffffff), black = Color::hex(0);
constexpr int cols = 12, rows = 10;
constexpr std::array<const char*, 3> fields{"ink_red", "ink_green", "ink_blue"};
constexpr auto hex_key = "ink_hex";
constexpr std::array<std::uint32_t, cols> hues{
    0x00a1d8, 0x0060fd, 0x4c1fb7, 0x982bbc, 0xb82c5d, 0xfd3e12,
    0xff6900, 0xfdab00, 0xfcc700, 0xfcfa43, 0xd9eb37, 0x76ba3f
};

int chan(std::uint32_t color, int shift) { return (color >> shift) & 255; }

std::uint32_t chan_set(std::uint32_t color, int shift, int value) {
    return (color & ~(255u << shift)) | (std::uint32_t(value) << shift);
}

std::uint32_t rgb_pack(Color color) {
    return (std::uint32_t(color.r * 255 + .5f) << 16) |
           (std::uint32_t(color.g * 255 + .5f) << 8) | std::uint32_t(color.b * 255 + .5f);
}

std::uint32_t grid_rgb(int x, int y) {
    if (!y) return opaque | (std::uint32_t(255 * (cols - 1 - x) / (cols - 1)) * 0x010101u);
    const float part = y < 6 ? float(5 - y) / 8 : float(y - 4) / 10;
    const int towards = y < 6 ? 0 : 255;
    std::uint32_t out = opaque;
    for (int shift : {16, 8, 0}) {
        const int from = chan(hues[x], shift);
        out = chan_set(out, shift, int(from * (1 - part) + towards * part));
    }
    return out;
}

const ImageBitmap& grid_art() {
    static const auto art = [] {
        constexpr int cell = 40, w = cols * cell, h = rows * cell;
        std::vector<std::uint8_t> rgba(w * h * 4);
        for (int y = 0; y < h; ++y) for (int x = 0; x < w; ++x) {
            const auto color = grid_rgb(x / cell, y / cell);
            auto* dst = rgba.data() + (y * w + x) * 4;
            dst[0] = chan(color, 16); dst[1] = chan(color, 8); dst[2] = chan(color, 0); dst[3] = 255;
        }
        return ImageBitmap(w, h, std::move(rgba));
    }();
    return art;
}

const ImageBitmap& checks(bool wide) {
    const auto make = [](int w, int h, bool half) {
        std::vector<std::uint8_t> rgba(w * h * 4, 255);
        for (int y = 0; y < h; ++y) for (int x = 0; x < w; ++x) {
            auto* dst = rgba.data() + (y * w + x) * 4;
            dst[0] = dst[1] = dst[2] = (x / 8 + y / 8) % 2 ? 175 : 29;
            if (half && x + y < w - 1) dst[3] = 0;
        }
        return ImageBitmap(w, h, std::move(rgba));
    };
    static const auto track = make(448, 16, false), chip = make(48, 48, true);
    return wide ? track : chip;
}

template<class Move>
Gestures drag_pick(Move move) {
    Gestures input;
    input.track = [move](Pointer phase, TouchAt touch) {
        if (phase == Pointer::Cancel || touch.box.w <= 0 || touch.box.h <= 0) return;
        move(touch);
    };
    return input;
}

void Grid(const Modifier& mod, std::uint32_t color, const InkTone& set) {
    int index = -1;
    for (int y = 0; y < rows; ++y) for (int x = 0; x < cols; ++x)
        if (grid_rgb(x, y) == color) index = y * cols + x;
    struct Mark { int cell = -1, old = -1; int rev = 0; };
    const auto mark = remember<Mark>("ink_grid_mark", {index, -1, 0});
    auto cur = mark.get();
    if (cur.cell != index) {
        cur = {index, cur.cell, cur.rev + 1};
        SideEffect([mark, cur] { mark.set(cur); });
    }
    const auto part = animateFloatAsState(float(cur.rev), "ink_grid_fx", tween(300, Easing::QuinticOut));
    const float show = std::clamp(part - float(cur.rev - 1), 0.f, 1.f);
    CanvasDraw(mod.key("ink_grid").gestures(drag_pick([set](TouchAt touch) {
        const auto x = std::clamp(int((touch.at.x - touch.box.x) / touch.box.w * cols), 0, cols - 1);
        const auto y = std::clamp(int((touch.at.y - touch.box.y) / touch.box.h * rows), 0, rows - 1);
        set(grid_rgb(x, y));
    })), [cur, show](Canvas& c, Rect box, float alpha) {
        c.image(box, grid_art(), ContentScale::FillBounds, {10, 10, 10, 10}, white.opacity(alpha));
        const auto ring = [&](int cell, float weight) {
            if (cell < 0 || weight <= .001f) return;
            const int x = cell % cols, y = cell / cols;
            const auto tint = Color::hex(grid_rgb(x, y));
            const float brightness = std::sqrt(.241f * tint.r * tint.r + .691f * tint.g * tint.g + .068f * tint.b * tint.b);
            const float w = box.w / cols, h = box.h / rows, inset = 1.5f * weight;
            c.roundStroke({box.x + x * w + inset, box.y + y * h + inset, w - 2 * inset, h - 2 * inset},
                {x == 0 && y == 0 ? 9.f : 0.f, x == cols - 1 && y == 0 ? 9.f : 0.f,
                 x == cols - 1 && y == rows - 1 ? 9.f : 0.f, x == 0 && y == rows - 1 ? 9.f : 0.f},
                3 * weight, (brightness > .721f ? Color::hex(0x111111) : white).opacity(alpha));
        };
        ring(cur.old, std::max(0.f, 1 - 2 * show));
        ring(cur.cell, show);
    }, {}, DrawTime::Content);
}

constexpr std::array<std::uint32_t, 7> wheel{0xff0000, 0xffff00, 0x00ff00, 0x00ffff, 0x0000ff, 0xff00ff, 0xff0000};
constexpr float lit_min = .06f, lit_max = .22f, dim_min = .78f, dim_max = .94f;

std::uint32_t spec_rgb(float x, float y) {
    const float hue = std::clamp(y, 0.f, 1.f) * 6;
    const int i = std::min(5, int(hue));
    auto color = mix(Color::hex(wheel[i]), Color::hex(wheel[i + 1]), hue - i);
    if (x < lit_max) color = mix(white, color, (x - lit_min) / (lit_max - lit_min));
    if (x > dim_min) color = mix(color, black, (x - dim_min) / (dim_max - dim_min));
    return opaque | rgb_pack(color);
}

Vec2 spec_pos(std::uint32_t color) {
    const auto c = Color::hex(color);
    const float hi = std::max({c.r, c.g, c.b}), lo = std::min({c.r, c.g, c.b});
    const float range = hi - lo;
    float hue = 0;
    if (range > 0) {
        if (hi == c.r) hue = (c.g - c.b) / range;
        else if (hi == c.g) hue = 2 + (c.b - c.r) / range;
        else hue = 4 + (c.r - c.g) / range;
    }
    if (hue < 0) hue += 6;
    return {hi < .999f ? dim_min + (dim_max - dim_min) * (1 - hi)
                      : lit_min + (lit_max - lit_min) * range, hue / 6};
}

void Spectrum(const Modifier& mod, std::uint32_t color, const InkTone& set) {
    const auto last = remember<std::optional<Vec2>>("ink_spec_at", {});
    const auto at = last.get().value_or(spec_pos(color));
    if (last.get() && spec_rgb(at.x, at.y) != (color | opaque))
        SideEffect([last] { last.set({}); });
    CanvasDraw(mod.key("ink_spectrum").gestures(drag_pick([set, last](TouchAt touch) {
        const Vec2 pos{std::clamp((touch.at.x - touch.box.x) / touch.box.w, 0.f, 1.f),
                       std::clamp((touch.at.y - touch.box.y) / touch.box.h, 0.f, 1.f)};
        last.set(pos);
        set(spec_rgb(pos.x, pos.y));
    })), [at, color](Canvas& c, Rect box, float alpha) {
        std::vector<GradientStop> hue;
        for (std::size_t i = 0; i < wheel.size(); ++i)
            hue.push_back({float(i) / 6, Color::hex(wheel[i]).opacity(alpha)});
        c.linearGradient(box, {box.x, box.y}, {box.x, box.y + box.h}, hue, 8);
        c.linearGradient(box, {box.x, box.y}, {box.x + box.w, box.y},
            {{lit_min, white.opacity(alpha)}, {lit_max, white.opacity(0)},
             {dim_min, black.opacity(0)}, {dim_max, black.opacity(alpha)}}, 8);
        const float pad = std::min({16.f, box.w * .5f, box.h * .5f});
        const Vec2 pin{box.x + std::clamp(at.x * box.w, pad, box.w - pad),
                       box.y + std::clamp(at.y * box.h, pad, box.h - pad)};
        c.shadow({pin.x - 13, pin.y - 13, 26, 26}, {13, 13, 13, 13}, 2.5f, black.opacity(.8f * alpha));
        c.rect({pin.x - 13, pin.y - 13, 26, 26}, 13, white.opacity(alpha));
        InkSwatch(c, pin, 11, color | opaque, alpha);
    }, {}, DrawTime::Content);
}

void Channel(const Modifier& mod, int shift, const State<std::uint32_t>& tone, const InkTone& set) {
    const bool transparency = shift == 24;
    const auto color = tone.get();
    CanvasDraw(mod.gestures(drag_pick([=](TouchAt touch) {
        const float t = std::clamp((touch.at.x - touch.box.x - 16) / std::max(1.f, touch.box.w - 32), 0.f, 1.f);
        set(chan_set(tone.get(), shift, int(std::lround(t * 255))));
    })), [=](Canvas& c, Rect box, float alpha) {
        const float y = box.y + box.h / 2;
        const Rect rail{box.x + 6, y - 6, std::max(0.f, box.w - 12), 12};
        if (transparency) c.image(rail, checks(true), ContentScale::FillBounds, {6, 6, 6, 6}, white.opacity(alpha));
        const auto lo = ink_color(chan_set(transparency ? color : color | opaque, shift, 0));
        const auto hi = ink_color(chan_set(color | opaque, shift, 255));
        c.linearGradient(rail, {rail.x, y}, {rail.x + rail.w, y},
            {{0, lo.opacity(alpha)}, {1, hi.opacity(alpha)}}, 6);
        const float x = box.x + 16 + std::max(0.f, box.w - 32) * chan(color, shift) / 255.f;
        c.rect({x - 13, y - 13, 26, 26}, 13, white.opacity(alpha));
        InkSwatch(c, {x, y}, 11, transparency ? color : color | opaque, alpha);
    }, {}, DrawTime::Content);
}

struct Field { int id = -1; std::string text; };

std::optional<std::uint32_t> parse_tone(std::string_view text) {
    if (!text.empty() && text.front() == '#') text.remove_prefix(1);
    if (text.size() != 3 && text.size() != 6 && text.size() != 8) return {};
    std::uint32_t color = 0;
    for (auto ch : text) {
        unsigned digit;
        if (ch >= '0' && ch <= '9') digit = ch - '0';
        else if (ch >= 'A' && ch <= 'F') digit = ch - 'A' + 10;
        else if (ch >= 'a' && ch <= 'f') digit = ch - 'a' + 10;
        else return {};
        color = text.size() == 3 ? (color << 8) | (digit * 17u) : (color << 4) | digit;
    }
    return text.size() == 8 ? color : color | opaque;
}

void InkField(const State<Field>& edit, int shift, const State<std::uint32_t>& tone, const Action& blur,
              const char* key, bool active) {
    const bool hex = shift == 32;
    const auto color = tone.get();
    char text[10];
    if (hex) std::snprintf(text, sizeof text, "%06X", unsigned(color & 0xffffff));
    else std::snprintf(text, sizeof text, "%d", chan(color, shift));
    const auto value = edit.get().id == shift ? edit.get().text : std::string(text);
    TextFieldOptions opts;
    opts.keyboard_type = hex ? KeyboardType::Text : KeyboardType::Number;
    opts.ime_action = ImeAction::Done;
    opts.on_ime_action = [edit, blur](ImeAction) { edit.set({}); if (blur) blur(); };
    opts.on_focus = [edit, shift, value] { edit.set({shift, value}); };
    opts.max_chars = hex ? 9 : 3;
    opts.font_size = 16;
    opts.line_height = 20;
    opts.weight = FontWeight::Bold;
    opts.padding_x = std::max(5.f, (72 - textSize(value, 16, FontWeight::Bold).w) / 2);
    opts.padding_y = 4;
    opts.min_height = 36;
    opts.corner = 10;
    opts.background = white.opacity(.10f);
    opts.color = opts.cursor_color = white;
    opts.outline = white.opacity(0);
    opts.enabled = active;
    BasicTextField(value, [edit, tone, shift, hex](std::string value) {
        edit.set({shift, value});
        if (hex) {
            if (const auto parsed = parse_tone(value)) tone.set(*parsed);
        } else if (!value.empty() && value.find_first_not_of("0123456789") == std::string::npos) {
            int number = 0;
            for (char digit : value) number = number * 10 + digit - '0';
            tone.set(chan_set(tone.get(), shift, std::min(255, number)));
        }
    }, Modifier{}.size(72, 36).radius(10).key(key), opts);
}

void Sliders(const State<std::uint32_t>& tone, const State<Field>& edit, const InkTone& set,
             const Action& blur, bool active) {
    constexpr std::array<const char*, 3> labels{"RED", "GREEN", "BLUE"};
    constexpr std::array<const char*, 3> ranges{"ink_red_bar", "ink_grn_bar", "ink_blu_bar"};
    const auto faint = white.opacity(.60f);
    Column(Modifier{}.fillMaxWidth(), [&] {
        for (int i = 0; i < 3; ++i) {
            const int shift = 16 - 8 * i;
            Box(Modifier{}.fillMaxWidth().height(52), [&] {
                Text(labels[i], 14, Modifier{}.padding(8, 0), faint, FontWeight::Bold);
                Row(Modifier{}.fillMaxWidth().height(36).align(Alignment::BottomStart), [&] {
                    Channel(Modifier{}.weight(1).fillMaxHeight().input(active).key(ranges[i]), shift, tone, set);
                    InkField(edit, shift, tone, blur, fields[i], active);
                }, 6, Arrangement::Start, Alignment::CenterVertically);
            });
            Spacer(Modifier{}.height(16));
        }
        Row(Modifier{}.fillMaxWidth().height(62), [&] {
            Spacer(Modifier{}.weight(1));
            Text("HEX COLOR", 16, {}, faint, FontWeight::Bold);
            InkField(edit, 32, tone, blur, hex_key, active);
        }, 8, Arrangement::Start, Alignment::CenterVertically);
    }, 0);
}

void DropIcon(Canvas& c, Rect box, float alpha) {
    const Vec2 o{box.x + box.w * .5f, box.y + box.h * .5f};
    const auto tint = white.opacity(alpha);
    const auto line = [&](float x, float y, float u, float v, float width) {
        c.line({o.x + x, o.y + y}, {o.x + u, o.y + v}, width, tint);
    };
    line(0, -5, 5, 0, 1.8f);
    line(2, -4, 6, -8, 3);
    line(6, -8, 8, -6, 3);
    line(8, -6, 4, -2, 3);
    line(1, -3, -7, 5, 1.6f);
    line(4, 0, -4, 8, 1.6f);
    line(-7, 5, -8, 8, 1.6f);
    line(-8, 8, -4, 8, 1.6f);
}

} // namespace

Color ink_color(std::uint32_t argb) { return Color::hex(argb).opacity(chan(argb, 24) / 255.f); }

bool ink_focus(const Engine& ui) {
    return ui.focused(hex_key) || std::any_of(fields.begin(), fields.end(), [&](const char* key) { return ui.focused(key); });
}

void InkSwatch(Canvas& c, Vec2 at, float radius, std::uint32_t argb, float opacity) {
    const Rect face{at.x - radius, at.y - radius, 2 * radius, 2 * radius};
    const auto color = ink_color(argb);
    if (color.a < 1) {
        c.rect(face, radius, Color::hex(argb).opacity(opacity));
        c.image(face, checks(false), ContentScale::FillBounds,
            {radius, radius, radius, radius}, white.opacity(opacity));
    }
    c.rect(face, radius, color.opacity(opacity));
}

void InkPalette(std::uint32_t initial, const InkTone& apply, const Action& blur, const Action& pipette,
                Size room, Insets safe) {
    const auto tone = remember<std::uint32_t>("ink_tone", initial);
    const auto edit = remember<Field>("ink_field", {});
    const auto tab = remember<int>("ink_pal_tab", 0);
    const auto drag = remember<std::optional<float>>("ink_tab_drag", {});
    const auto pull_y = remember<float>("ink_pal_pull", 0);
    const auto moving = remember<bool>("ink_pal_move", false);
    const auto scroll = rememberScrollState("ink_pal_scroll");
    const auto clear = [edit, blur] { if (edit.get().id != -1) { edit.set({}); if (blur) blur(); } };
    const InkTone set = [tone, clear](std::uint32_t rgb) { clear(); tone.set(rgb); };
    const Action done = [tone, apply, clear] { clear(); apply(tone.get()); };
    const Action pick = pipette ? Action([done, pipette] { done(); pipette(); }) : Action{};
    Gestures lower;
    lower.pan = [pull_y, moving](Vec2 delta) { moving.set(true); pull_y.set(std::max(0.f, delta.y)); };
    lower.pan_end = [pull_y, moving, done](bool canceled, float) {
        if (!canceled && pull_y.get() > 68) done();
        else { moving.set(false); pull_y.set(0); }
    };
    const float shift = animateFloatAsState(pull_y.get(), "ink_pal_drop", tween(moving.get() ? 0 : 180, Easing::QuinticOut));
    const float width = std::max(1.f, std::min(640.f, room.w));
    const float span = std::max(1.f, width - 28);
    const float height = std::max(266.f, span * 5 / 6 + 6);
    const float visible = std::max(1.f, std::min(height, room.h - safe.top - safe.bottom - 117));
    const auto pull = drag.get();
    const float goal = float(tab.get());
    const float page = animateFloatAsState(pull.value_or(goal), "ink_tab_slide",
        tween(pull ? 0 : 240, Easing::QuinticOut));
    const bool settled = !pull && std::abs(page - goal) < .001f;
    const auto select = [tab, clear](int which) { clear(); tab.set(which); };
    Gestures swipe;
    swipe.drag = [drag, goal, span](float delta) { drag.set(std::clamp(goal - delta / span, 0.f, 2.f)); };
    swipe.drag_end = [drag, goal, select](bool canceled) {
        const float delta = drag.get().value_or(goal) - goal;
        if (!canceled && std::abs(delta) > .23f)
            select(std::clamp(int(goal) + (delta < 0 ? -1 : 1), 0, 2));
        drag.set({});
    };
    auto scheme = Scheme::dark();
    scheme.surface = scheme.surfaceContainerHigh = Color::hex(0x252525);
    scheme.onSurface = white;
    MaterialTheme(scheme, [&] {
        ModalBottomSheet(done, Modifier{}.fillMaxWidth().widthIn(0, 640).corners(16, 16, 0, 0)
                .offset(0, shift - safe.bottom).preserveFocus()
                .background(scheme.surface).key("ink_color_sheet"), [&] {
            Column(Modifier{}.fillMaxWidth().padding(14, 0), [&] {
                Column(Modifier{}.fillMaxWidth().height(visible)
                        .verticalScroll(scroll, true).preserveFocus().clip().key("ink_color_pages"), [&] {
                    Box(Modifier{}.fillMaxWidth().height(height).clip(), [&] {
                        for (int i = 0; i < 3; ++i) {
                            if (std::abs(page - i) >= 1 && i != tab.get()) continue;
                            const bool active = i == tab.get() && settled;
                            const auto mod = Modifier{}.fillMaxWidth().height(height - 6).offset((i - page) * span, 3)
                                .input(active);
                            if (i == 0) Grid(mod, tone.get(), set);
                            else if (i == 1) Spectrum(mod, tone.get(), set);
                            else Box(Modifier{}.fillMaxWidth().height(height).offset((i - page) * span, 0).input(active),
                                [&] { Sliders(tone, edit, set, blur, active); });
                        }
                    });
                });
                Channel(Modifier{}.fillMaxWidth().height(48).key("ink_alpha"), 24, tone, set);
                Row(Modifier{}.fillMaxWidth().height(48), [&] {
                    CanvasDraw(Modifier{}.size(36, 40).radius(18).preserveFocus().clickable(pick, bool(pick)).key("ink_pipette"),
                        DropIcon, {}, DrawTime::Content);
                    const float rail = std::max(0.f, span - 88);
                    Box(Modifier{}.weight(1).height(40).gestures(swipe).key("ink_color_tabs"), [&] {
                        const float slot = rail / 3;
                        Box(Modifier{}.size(std::max(0.f, slot - 24), 3).radius(1.5f)
                                .align(Alignment::BottomStart).offset(slot * page + 12, -2)
                                .background(white).input(false), {});
                        Row(Modifier{}.fillMaxSize(), [&] {
                            constexpr std::array<const char*, 3> labels{"GRID", "SPECTRUM", "SLIDERS"};
                            constexpr std::array<const char*, 3> keys{"ink_tab_grid", "ink_tab_spec", "ink_tab_rgb"};
                            for (int i = 0; i < 3; ++i) Box(Modifier{}.weight(1).fillMaxHeight().radius(8)
                                    .preserveFocus().clickable([select, i] { select(i); }).key(keys[i]), [&] {
                                const float part = std::clamp(1 - std::abs(page - i), 0.f, 1.f);
                                Text(labels[i], 12, {}, white.opacity(.60f + .40f * part), FontWeight::Bold);
                            }, Alignment::Center);
                        }, 0);
                    });
                    Box(Modifier{}.size(36, 40).radius(18).preserveFocus().clickable(done).key("ink_tone_done"), [] {
                        Icon(IconName::Check, 22, {}, white);
                    }, Alignment::Center);
                }, 8, Arrangement::Start, Alignment::CenterVertically);
            }, 0);
        }, [lower] {
            Box(Modifier{}.fillMaxWidth().height(16).gestures(lower).preserveFocus().key("ink_color_grip"), [] {
                Box(Modifier{}.size(36, 4).radius(2).background(Color::hex(0x5b5b5b)), {});
            }, Alignment::Center);
        }, SheetMotion{tween(320, Easing::QuinticOut), tween(230, Easing::QuinticOut), 0, .22f});
    });
}

void InkLens(Canvas& c, Vec2 at, float radius, const ImageBitmap& chip, float phase) {
    if (chip.empty() || phase <= .001f || radius <= 26) return;
    radius *= .5f + .5f * phase;
    if (radius <= 16) return;
    const auto center = (chip.height() / 2 * chip.width() + chip.width() / 2) * 4;
    const auto& pixels = chip.pixels();
    const auto rim = Color::hex((std::uint32_t(pixels[center]) << 16) | (pixels[center + 1] << 8) | pixels[center + 2]);
    const auto disk = [&](float r) { return Rect{at.x - r, at.y - r, 2 * r, 2 * r}; };
    const float edge = std::max(1.f, radius - 16);
    c.image(disk(radius), chip, ContentScale::FillBounds, {radius, radius, radius, radius}, white.opacity(phase));
    c.stroke(disk(radius - 6), radius - 6, 12, rim.opacity(phase));
    c.stroke(disk(radius - 14), radius - 14, 4, white.opacity(phase));
    const float pitch = edge * 2 / chip.width();
    for (int i = 1; i < chip.width(); ++i) {
        const float offset = pitch * i - edge;
        const float limit = std::sqrt(std::max(0.f, edge * edge - offset * offset));
        c.line({at.x + offset, at.y - limit}, {at.x + offset, at.y + limit}, 1, white.opacity(.6f * phase));
        c.line({at.x - limit, at.y + offset}, {at.x + limit, at.y + offset}, 1, white.opacity(.6f * phase));
    }
    c.stroke(disk(pitch / 2), 1, 2, white.opacity(phase));
}

} // namespace m3
