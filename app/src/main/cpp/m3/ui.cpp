#include <m3/ui.hpp>
#include <m3/arc_prog.hpp>
#include <m3/components.hpp>
#include <m3/draw_tween.hpp>
#include <m3/lazy.hpp>
#include <m3/motion.hpp>
#include <m3/panel_tint.hpp>
#include <m3/pass_field.hpp>
#include <m3/text_mark.hpp>
#include <m3/text_utf.hpp>

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cmath>
#include <cstdlib>
#include <deque>
#include <limits>
#include <stdexcept>
#include <string_view>
#include <type_traits>
#include <unordered_map>
#include <unordered_set>
#include <vector>

#ifdef __ANDROID__
#include <android/log.h>
#include <cstdint>
#include <cstring>
#include <dlfcn.h>
#include <unwind.h>
#endif

#include <cstdio>

namespace m3 {

// Profiling hook: names each animation key and state write that asks for
// another composition, and each composition. Hosts install it while timing.
static std::function<void(const std::string&)> motion_note;
void traceMotion(std::function<void(const std::string&)> note) { motion_note = std::move(note); }

namespace detail {
struct Life;
struct LazyItem;
struct ScrollData {
    float value = 0, maximum = 0;
    float view_h = 0;
    std::string focus_id;
    std::optional<float> request;
    std::weak_ptr<Signal> signal;
    StateObservers value_observers, maximum_observers, scrolled_observers;
    bool observe_value = false, observe_maximum = false, observe_scrolled = false;
};
struct LazyData {
    struct Seek {
        Spring fx{0, 1500, 1};
        std::size_t index = 0, loops = 0;
        float offset = 0;
        double base = 0, used = 0, tick = -1, target = 0;
        bool wanted = false, running = false, found = false, forward = true, to_start = false;
        Action done;
    } seek;
    std::vector<std::string> keys;
    std::weak_ptr<const void> key_src;
    std::vector<float> sizes, tree;
    std::vector<std::size_t> grid_lines, grid_cols, grid_spans, line_starts;
    std::vector<std::size_t> grid_full_rows;
    std::vector<float> line_sizes, line_tree;
    std::unordered_map<std::string, float> measured;
    std::unordered_map<std::string, std::shared_ptr<LazyItem>> items;
    std::weak_ptr<Signal> signal;
    StateObservers index_observers, offset_observers, backward_observers, forward_observers;
    StateObservers scrolling_observers, layout_observers, first_watch, last_watch;
    // Coarse layout readers, and when they last caught up while scrolling.
    StateObservers calm_watch;
    double calm_at = 0;
    double position = 0;
    float maximum = 0, viewport = 0, average = 56, spacing = 0, alignment = 0;
    double measured_total = 0;
    std::size_t measured_count = 0;
    std::size_t first = 0;
    float first_offset = 0, gap = 0, pad_start = 0, pad_end = 0;
    float ink_start = 0, ink_end = 0;
    std::size_t mounted_first = 0, mounted_last = 0;
    std::size_t grid_cols_count = 0;
    std::size_t total_items = 0;
    float grid_cell = 0, grid_hgap = 0, grid_left = 0, grid_right = 0;
    float grid_min = 0, grid_width = -1;
    std::size_t request_index = 0;
    float request_offset = 0;
    bool observe_index = false, observe_offset = false, positional_keys = true;
    bool grid = false, grid_custom_span = false;
    bool request = false, want_end = false, horizontal = false, reverse = false, apply_position = false;
    bool scrolling = false, prefetch = true;
    bool stop_move = false;
    bool pin_start = false;
    bool warm_on_scroll = false, did_scroll = false;
    bool can_backward = false, can_forward = false;
    LazyLayoutInfo layout_info;
};
}

namespace {
float clamp(float value, float lo, float hi) {
    return std::max(lo, std::min(value, hi));
}
void valid(float value, const char* name) {
    if (!std::isfinite(value) || value < 0) throw std::invalid_argument(name);
}
Rect intersect(Rect a, Rect b) {
    float x = std::max(a.x, b.x), y = std::max(a.y, b.y);
    return {x, y, std::max(0.f, std::min(a.x + a.w, b.x + b.w) - x),
            std::max(0.f, std::min(a.y + a.h, b.y + b.h) - y)};
}
Rect unite(Rect a, Rect b) {
    if (a.w <= 0 || a.h <= 0) return b;
    if (b.w <= 0 || b.h <= 0) return a;
    float left = std::min(a.x, b.x), top = std::min(a.y, b.y);
    return {left, top, std::max(a.x + a.w, b.x + b.w) - left,
            std::max(a.y + a.h, b.y + b.h) - top};
}
Color rgb(unsigned value) { return Color::hex(value); }
}

Scheme Scheme::light() {
    return {rgb(0x6750A4), rgb(0xFFFFFF), rgb(0xEADDFF), rgb(0x21005D),
            rgb(0x625B71), rgb(0xE8DEF8), rgb(0x1D192B),
            rgb(0xFFFBFE), rgb(0xF3EDF7), rgb(0xE7E0EC),
            rgb(0x1C1B1F), rgb(0x49454F), rgb(0x79747E), rgb(0xB3261E), rgb(0xFFFFFF),
            rgb(0xFFFFFF), rgb(0x7D5260), rgb(0xFFFFFF), rgb(0xFFD8E4), rgb(0x31111D),
            rgb(0xF9DEDC), rgb(0x410E0B), rgb(0xCAC4D0), rgb(0x313033), rgb(0xF4EFF4),
            rgb(0x6750A4), rgb(0xFFFFFF), rgb(0xF7F2FA), rgb(0xEDE6F0), rgb(0xE6E0E9),
            rgb(0xFFFBFE), rgb(0x1C1B1F), rgb(0xDED8E1), rgb(0xFFFBFE), rgb(0x000000), rgb(0xD0BCFF)};
}
Scheme Scheme::dark() {
    return {rgb(0xD0BCFF), rgb(0x381E72), rgb(0x4F378B), rgb(0xEADDFF),
            rgb(0xCCC2DC), rgb(0x4A4458), rgb(0xE8DEF8),
            rgb(0x141218), rgb(0x211F26), rgb(0x49454F),
            rgb(0xE6E0E9), rgb(0xCAC4D0), rgb(0x938F99), rgb(0xF2B8B5), rgb(0x601410),
            rgb(0x332D41), rgb(0xEFB8C8), rgb(0x492532), rgb(0x633B48), rgb(0xFFD8E4),
            rgb(0x8C1D18), rgb(0xF9DEDC), rgb(0x48464F), rgb(0xE6E0E9), rgb(0x313033),
            rgb(0xD0BCFF), rgb(0x0F0D13), rgb(0x1A181E), rgb(0x2B2930), rgb(0x36343B),
            rgb(0x141218), rgb(0xE6E0E9), rgb(0x141218), rgb(0x36343B), rgb(0x000000), rgb(0x6750A4)};
}
Brush Brush::linearGradient(std::vector<GradientStop> stops, Vec2 start, Vec2 end) {
    if (!std::isfinite(start.x) || !std::isfinite(start.y) ||
        !std::isfinite(end.x) || !std::isfinite(end.y) ||
        stops.size() < 2 || stops.size() > 8)
        throw std::invalid_argument("invalid linear gradient");
    for (std::size_t i = 0; i < stops.size(); ++i) {
        const auto& stop = stops[i];
        const auto& color = stop.color;
        if (!std::isfinite(stop.position) || stop.position < 0 || stop.position > 1 ||
            (i && stop.position < stops[i - 1].position) ||
            !std::isfinite(color.r) || !std::isfinite(color.g) ||
            !std::isfinite(color.b) || !std::isfinite(color.a))
            throw std::invalid_argument("invalid linear gradient stop");
    }
    return {std::move(stops), start, end};
}
Brush Brush::radialGradient(std::vector<GradientStop> stops, Vec2 center, float radius) {
    if (!std::isfinite(radius) || radius <= 0)
        throw std::invalid_argument("invalid radial gradient radius");
    auto brush = linearGradient(std::move(stops), center, center);
    brush.radial = true;
    brush.radius = radius;
    return brush;
}
Brush Brush::verticalGradient(Color from, Color to) {
    return linearGradient({{0, from}, {1, to}}, {0.5f, 0}, {0.5f, 1});
}
Brush Brush::horizontalGradient(Color from, Color to) {
    return linearGradient({{0, from}, {1, to}}, {0, 0.5f}, {1, 0.5f});
}
Modifier Modifier::padding(float all) const& { return padding(all, all); }
Modifier Modifier::padding(float all) && { return std::move(*this).padding(all, all); }
Modifier Modifier::padding(float horizontal, float vertical) const& {
    return Modifier(*this).padding(horizontal, vertical);
}
Modifier Modifier::padding(float horizontal, float vertical) && {
    valid(horizontal, "padding"); valid(vertical, "padding");
    auto& copy = *this; copy.pad_x = horizontal; copy.pad_y = vertical; copy.pad_set = true; return std::move(copy);
}
Modifier Modifier::width(float value) const& {
    return Modifier(*this).width(value);
}
Modifier Modifier::width(float value) && {
    valid(value, "width"); auto& copy = *this; copy.req_w = value; return std::move(copy);
}
Modifier Modifier::height(float value) const& {
    return Modifier(*this).height(value);
}
Modifier Modifier::height(float value) && {
    valid(value, "height"); auto& copy = *this; copy.req_h = value; return std::move(copy);
}
Modifier Modifier::aspectRatio(float ratio, bool matchHeightFirst) const& {
    return Modifier(*this).aspectRatio(ratio, matchHeightFirst);
}
Modifier Modifier::aspectRatio(float ratio, bool matchHeightFirst) && {
    if (!std::isfinite(ratio) || ratio <= 0)
        throw std::invalid_argument("aspect ratio must be positive");
    auto& copy = *this;
    copy.aspect_ratio = ratio;
    copy.aspect_height_first = matchHeightFirst;
    return std::move(copy);
}
Modifier Modifier::visualHeight(float value) const& {
    return Modifier(*this).visualHeight(value);
}
Modifier Modifier::visualHeight(float value) && {
    valid(value, "visual height"); auto& copy = *this; copy.visual_h = value; return std::move(copy);
}
Modifier Modifier::visualSize(float width, float height) const& {
    return Modifier(*this).visualSize(width, height);
}
Modifier Modifier::visualSize(float width, float height) && {
    valid(width, "visual width"); auto copy = std::move(*this).visualHeight(height); copy.visual_w = width; return copy;
}
Modifier Modifier::visualOffset(float x, float y) const& {
    return Modifier(*this).visualOffset(x, y);
}
Modifier Modifier::visualOffset(float x, float y) && {
    if (!std::isfinite(x) || !std::isfinite(y)) throw std::invalid_argument("visual offset");
    auto& copy = *this; copy.visual_x = x; copy.visual_y = y; return std::move(copy);
}
Modifier Modifier::minSize(float width, float height) const& {
    return Modifier(*this).minSize(width, height);
}
Modifier Modifier::minSize(float width, float height) && {
    valid(width, "minimum width"); valid(height, "minimum height");
    auto& copy = *this; copy.min_w = width; copy.min_h = height; return std::move(copy);
}
Modifier Modifier::widthIn(float minimum, float maximum) const& {
    return Modifier(*this).widthIn(minimum, maximum);
}
Modifier Modifier::widthIn(float minimum, float maximum) && {
    valid(minimum, "minimum width"); valid(maximum, "maximum width");
    if (maximum < minimum) throw std::invalid_argument("maximum width is less than minimum width");
    auto& copy = *this; copy.min_w = minimum; copy.max_w = maximum; return std::move(copy);
}
Modifier Modifier::heightIn(float minimum, float maximum) const& {
    return Modifier(*this).heightIn(minimum, maximum);
}
Modifier Modifier::heightIn(float minimum, float maximum) && {
    valid(minimum, "minimum height"); valid(maximum, "maximum height");
    if (maximum < minimum) throw std::invalid_argument("maximum height is less than minimum height");
    auto& copy = *this; copy.min_h = minimum; copy.max_h = maximum; return std::move(copy);
}
Modifier Modifier::size(float width, float height) const& { return this->width(width).height(height); }
Modifier Modifier::size(float width, float height) && { return std::move(*this).width(width).height(height); }
Modifier Modifier::fillMaxWidth() const& { return fillMaxWidth(1); }
Modifier Modifier::fillMaxWidth() && { return std::move(*this).fillMaxWidth(1); }
Modifier Modifier::fillMaxWidth(float fraction) const& {
    return Modifier(*this).fillMaxWidth(fraction);
}
Modifier Modifier::fillMaxWidth(float fraction) && {
    if (!std::isfinite(fraction) || fraction < 0 || fraction > 1)
        throw std::invalid_argument("width fraction must be within [0,1]");
    auto& copy = *this; copy.fill_w = true; copy.fill_w_fraction = fraction; return std::move(copy);
}
Modifier Modifier::fillMaxHeight() const& { return fillMaxHeight(1); }
Modifier Modifier::fillMaxHeight() && { return std::move(*this).fillMaxHeight(1); }
Modifier Modifier::fillMaxHeight(float fraction) const& {
    return Modifier(*this).fillMaxHeight(fraction);
}
Modifier Modifier::fillMaxHeight(float fraction) && {
    if (!std::isfinite(fraction) || fraction < 0 || fraction > 1)
        throw std::invalid_argument("height fraction must be within [0,1]");
    auto& copy = *this; copy.fill_h = true; copy.fill_h_fraction = fraction; return std::move(copy);
}
Modifier Modifier::fillMaxSize() const& { return fillMaxWidth().fillMaxHeight(); }
Modifier Modifier::fillMaxSize() && { return std::move(*this).fillMaxWidth().fillMaxHeight(); }
Modifier Modifier::weight(float value, bool fill) const& {
    return Modifier(*this).weight(value, fill);
}
Modifier Modifier::weight(float value, bool fill) && {
    valid(value, "weight");
    auto& copy = *this;
    copy.flex = value;
    copy.flex_fill = fill;
    return std::move(copy);
}
Modifier Modifier::scrollable() const& {
    return Modifier(*this).scrollable();
}
Modifier Modifier::scrollable() && { auto& copy = *this; copy.scroll = true; return std::move(copy); }
Modifier Modifier::verticalScroll(const ScrollState& state, bool reveal_focus) const& {
    return Modifier(*this).verticalScroll(std::move(state), reveal_focus);
}
Modifier Modifier::verticalScroll(const ScrollState& state, bool reveal_focus) && {
    if (!state.data) throw std::invalid_argument("empty scroll state");
    auto copy = std::move(*this).scrollable();
    copy.scroll_horizontal = false;
    copy.scroll_data = state.data;
    copy.reveal_focus = reveal_focus;
    return copy;
}
Modifier Modifier::horizontalScroll(const ScrollState& state) const& {
    return Modifier(*this).horizontalScroll(std::move(state));
}
Modifier Modifier::horizontalScroll(const ScrollState& state) && {
    if (!state.data) throw std::invalid_argument("empty scroll state");
    auto copy = std::move(*this).scrollable(); copy.scroll_horizontal = true; copy.scroll_data = state.data; return copy;
}
Modifier Modifier::key(std::string value) const& {
    return Modifier(*this).key(std::move(value));
}
Modifier Modifier::key(std::string value) && {
    if (value.empty()) throw std::invalid_argument("empty node key");
    auto& copy = *this; copy.tag = std::move(value); return std::move(copy);
}
Modifier Modifier::background(Color value) const& {
    return Modifier(*this).background(value);
}
Modifier Modifier::background(Color value) && {
    auto& copy = *this; copy.fill = value; copy.brush.reset(); return std::move(copy);
}
Modifier Modifier::background(Brush value) const& {
    return Modifier(*this).background(std::move(value));
}
Modifier Modifier::background(Brush value) && {
    auto& copy = *this; copy.fill = {0, 0, 0, -1};
    copy.brush = std::move(value);
    return std::move(copy);
}
Modifier Modifier::contentColor(Color value) const& {
    return Modifier(*this).contentColor(value);
}
Modifier Modifier::contentColor(Color value) && { auto& copy = *this; copy.ink = value; return std::move(copy); }
Modifier Modifier::border(Color color, float width) const& {
    return Modifier(*this).border(color, width);
}
Modifier Modifier::border(Color color, float width) && {
    valid(width, "border width"); auto& copy = *this; copy.stroke = color; copy.stroke_width = width;
    copy.stroke_brush.reset(); return std::move(copy);
}
Modifier Modifier::border(Brush brush, float width) const& {
    return Modifier(*this).border(std::move(brush), width);
}
Modifier Modifier::border(Brush brush, float width) && {
    valid(width, "border width");
    if (brush.radial) throw std::invalid_argument("border requires a linear gradient");
    auto& copy = *this; copy.stroke_brush = std::move(brush); copy.stroke_width = width;
    return std::move(copy);
}
Modifier Modifier::radius(float value) const& {
    return Modifier(*this).radius(value);
}
Modifier Modifier::radius(float value) && {
    valid(value, "radius"); auto& copy = *this; copy.corner = value; copy.radii.fill(-1); return std::move(copy);
}
Modifier Modifier::corners(float top_left, float top_right, float bottom_right, float bottom_left) const& {
    return Modifier(*this).corners(top_left, top_right, bottom_right, bottom_left);
}
Modifier Modifier::corners(float top_left, float top_right, float bottom_right, float bottom_left) && {
    valid(top_left, "top left radius"); valid(top_right, "top right radius");
    valid(bottom_right, "bottom right radius"); valid(bottom_left, "bottom left radius");
    auto& copy = *this; copy.radii = {{top_left, top_right, bottom_right, bottom_left}}; return std::move(copy);
}
Modifier Modifier::elevation(float value) const& {
    return Modifier(*this).elevation(value);
}
Modifier Modifier::elevation(float value) && {
    valid(value, "elevation"); auto& copy = *this; copy.elev = value; return std::move(copy);
}
Modifier Modifier::clickable(Action click, bool enabled) const& {
    return Modifier(*this).clickable(std::move(click), enabled);
}
Modifier Modifier::clickable(Action click, bool enabled) && {
    auto& copy = *this; copy.click = std::move(click); copy.click_on = enabled; return std::move(copy);
}
Modifier Modifier::gestures(Gestures events) const& {
    return Modifier(*this).gestures(std::move(events));
}
Modifier Modifier::gestures(Gestures events) && {
    auto& copy = *this; copy.gesture = std::move(events); return std::move(copy);
}
Modifier Modifier::nestedScroll(std::function<float(float)> pre,
                                std::function<float(float)> post, Action stop) const& {
    return Modifier(*this).nestedScroll(std::move(pre), std::move(post), std::move(stop));
}
Modifier Modifier::nestedScroll(std::function<float(float)> pre,
                                std::function<float(float)> post, Action stop) && {
    auto& copy = *this;
    copy.pre_scroll = std::move(pre); copy.post_scroll = std::move(post);
    copy.scroll_stop = std::move(stop);
    return std::move(copy);
}
Modifier Modifier::scrollChain(bool enabled) const& {
    return Modifier(*this).scrollChain(enabled);
}
Modifier Modifier::scrollChain(bool enabled) && {
    auto& copy = *this; copy.scroll_chain = enabled; return std::move(copy);
}
Modifier Modifier::preserveFocus() const& {
    return Modifier(*this).preserveFocus();
}
Modifier Modifier::preserveFocus() && {
    auto& copy = *this; copy.preserve_focus = true; return std::move(copy);
}
Modifier Modifier::alpha(float value) const& {
    return Modifier(*this).alpha(value);
}
Modifier Modifier::alpha(float value) && {
    valid(value, "alpha"); auto& copy = *this; copy.opacity = std::min(1.f, value); return std::move(copy);
}
Modifier Modifier::scale(float value) const& {
    return Modifier(*this).scale(value);
}
Modifier Modifier::scale(float value) && {
    if (!std::isfinite(value) || value <= 0) throw std::invalid_argument("scale");
    auto& copy = *this; copy.magnify = value; return std::move(copy);
}
Modifier Modifier::drawFrom(Rect source, float remaining) const& {
    return Modifier(*this).drawFrom(std::move(source), remaining);
}
Modifier Modifier::drawFrom(Rect source, float remaining) && {
    if (!std::isfinite(source.x) || !std::isfinite(source.y) || !std::isfinite(source.w) ||
        !std::isfinite(source.h) || source.w <= 0 || source.h <= 0 || !std::isfinite(remaining) ||
        remaining < 0 || remaining > 1)
        throw std::invalid_argument("paint placement");
    auto& copy = *this;
    copy.from_box = source;
    copy.from_part = remaining;
    return std::move(copy);
}
Modifier Modifier::offset(float x, float y) const& {
    return Modifier(*this).offset(x, y);
}
Modifier Modifier::offset(float x, float y) && {
    if (!std::isfinite(x) || !std::isfinite(y)) throw std::invalid_argument("offset");
    auto& copy = *this; copy.shift_x = x; copy.shift_y = y; return std::move(copy);
}
Modifier Modifier::clip() const& {
    return Modifier(*this).clip();
}
Modifier Modifier::clip() && { auto& copy = *this; copy.clipped = true; return std::move(copy); }
Modifier Modifier::input(bool allowed) const& {
    return Modifier(*this).input(allowed);
}
Modifier Modifier::input(bool allowed) && { auto& copy = *this; copy.input_on = allowed; return std::move(copy); }
Modifier Modifier::hitBlock() const& {
    return Modifier(*this).hitBlock();
}
Modifier Modifier::hitBlock() && { auto& copy = *this; copy.hit_block = true; return std::move(copy); }
Modifier Modifier::align(Alignment value) const& {
    return Modifier(*this).align(value);
}
Modifier Modifier::align(Alignment value) && {
    auto& copy = *this; copy.child_alignment = value; copy.align_set = true; return std::move(copy);
}
Modifier Modifier::center() const& {
    return Modifier(*this).center();
}
Modifier Modifier::center() && { auto& copy = *this; copy.centered = true; return std::move(copy); }

class PaintCanvas final : public Canvas {
public:
    explicit PaintCanvas(Canvas& canvas) : target(canvas) {}
    void setDensity(float density) override { target.setDensity(density); }
    Size measure(const std::string& text, float size, FontWeight weight) const override {
        return target.measure(text, size, weight);
    }
    Rect textBounds(const std::string& text, float size, FontWeight weight) const override {
        return target.textBounds(text, size, weight);
    }
    Size measureFace(const std::string& text, float size, FontWeight weight,
                     FontFamily family, TextDir dir = TextDir::Auto) const override {
        return target.measureFace(text, size, weight, family, dir);
    }
    Rect boundsFace(const std::string& text, float size, FontWeight weight,
                    FontFamily family, TextDir dir = TextDir::Auto) const override {
        return target.boundsFace(text, size, weight, family, dir);
    }
    TextDir textDir(std::string_view text) const override { return target.textDir(text); }
    TextMap textMap(const std::string& text, float size, FontWeight weight,
                    FontFamily family, TextDir dir) const override {
        return target.textMap(text, size, weight, family, dir);
    }
    FontLine shapeRun(const std::string& text, float size, FontWeight weight, FontFamily family,
                      TextDir dir, const std::vector<FontSpan>& spans) const override {
        return target.shapeRun(text, size, weight, family, dir, spans);
    }
    void begin(int width, int height, float density, Color clear) override {
        target.begin(width, height, density, clear);
    }
    void end() override { target.end(); }
    void push(float sx, float sy, float cx, float cy, float dx, float dy) {
        stack.push_back(transform);
        const float local_x = cx * (1 - sx) + dx;
        const float local_y = cy * (1 - sy) + dy;
        transform = {transform.sx * sx, transform.sy * sy,
                     transform.tx + transform.sx * local_x,
                     transform.ty + transform.sy * local_y};
    }
    void pop() {
        if (stack.empty()) throw std::logic_error("paint transform stack underflow");
        transform = stack.back(); stack.pop_back();
    }
    void rect(Rect box, float radius, Color color) override {
        target.rect(map(box), radius * scale(), color);
    }
    void stroke(Rect box, float radius, float width, Color color) override {
        target.stroke(map(box), radius * scale(), width * scale(), color);
    }
    void text(Vec2 origin, const std::string& value, float size, Color color,
              FontWeight weight) override {
        target.text(map(origin), value, size * scale(), color, weight);
    }
    void textFace(Vec2 origin, const std::string& value, float size, Color color,
                  FontWeight weight, FontFamily family, TextDir dir = TextDir::Auto) override {
        target.textFace(map(origin), value, size * scale(), color, weight, family, dir);
    }
    void text_scaled(Vec2 origin, const std::string& value, float size, float factor, Color color,
                     FontWeight weight, FontFamily family, TextDir dir) override {
        target.text_scaled(map(origin), value, size, factor * scale(), color, weight, family, dir);
    }
    void textSpan(Vec2 origin, const std::string& value, float size, float factor, Color color,
                  FontWeight weight, FontFamily family, TextDir dir, const std::vector<FontSpan>& spans) override {
        target.textSpan(map(origin), value, size, factor * scale(), color, weight, family, dir, spans);
    }
    void icon(Rect box, IconName name, Color color) override { target.icon(map(box), name, color); }
    void image(Rect box, const ImageBitmap& bitmap, ContentScale content_scale,
               const std::array<float, 4>& radii, Color tint) override {
        auto scaled = radii;
        for (auto& radius : scaled) radius *= scale();
        target.image(map(box), bitmap, content_scale, scaled, tint);
    }
    void imageRotateY(Rect box, const ImageBitmap& bitmap, float pivot_x,
                      float radians, float camera_distance, float alpha) override {
        target.imageRotateY(map(box), bitmap, map(Vec2{pivot_x, box.y}).x,
                            radians, camera_distance * transform.sx, alpha);
    }
    void imageTurn(Rect box, const ImageBitmap& bitmap, float angle, float alpha, float mirror) override {
        target.imageTurn(map(box), bitmap, angle, alpha, mirror);
    }
    void imageSpot(Rect box, const ImageBitmap& bitmap, Rect source, float angle,
                   float radius, float mag, float alpha) override {
        target.imageSpot(map(box), bitmap, map(source), angle, radius * scale(), mag, alpha);
    }
    void image_fx(Rect box, const ImageBitmap& bitmap, ContentScale content_scale,
                  const std::array<float, 4>& radii, Color tint, ImageFx fx) override {
        auto scaled = radii;
        const float factor = scale();
        for (auto& radius : scaled) radius *= factor;
        if (fx.radius >= 0) {
            fx.center = map(fx.center);
            fx.radius *= factor;
        }
        target.image_fx(map(box), bitmap, content_scale, scaled, tint, fx);
    }
    void baseLayer(Rect box, const std::shared_ptr<const PaintId>& id, const std::function<void()>& paint) override {
        if (transform.sx == 1 && transform.sy == 1 && transform.tx == 0 && transform.ty == 0)
            target.baseLayer(box, id, paint);
        else paint();
    }
    ImageBitmap snapshot(Rect source) override { return target.snapshot(map(source)); }
    ImageBitmap readPixels(Rect source) override { return target.readPixels(map(source)); }
    Rect clip_box(Rect box) const override {
        const auto clipped = target.clip_box(map(box));
        return {(clipped.x - transform.tx) / transform.sx, (clipped.y - transform.ty) / transform.sy,
                clipped.w / transform.sx, clipped.h / transform.sy};
    }
    ImageBitmap stage(const std::function<void()>& draw) override { return target.stage(draw); }
    ImageBitmap sprite(Size size, const std::function<void(Canvas&)>& draw) override {
        return target.sprite(size, draw);
    }
    ImageBitmap spritePixels(Size size, const std::function<void(Canvas&)>& draw) override {
        return target.spritePixels(size, draw);
    }
    void roundInk(Rect box, const std::array<float, 4>& corners, float px, const Content& draw) {
        if (*std::max_element(corners.begin(), corners.end()) <= 0) { draw(); return; }
        const Rect area = map(box);
        const float x = std::round(area.x * px) / px, y = std::round(area.y * px) / px;
        const Size size{std::round((area.x + area.w) * px) / px - x,
                        std::round((area.y + area.h) * px) / px - y};
        if (size.w <= 0 || size.h <= 0) return;
        const auto tile = target.sprite(size, [&](Canvas&) {
            push(1, 1, 0, 0, -x / transform.sx, -y / transform.sy);
            try { draw(); }
            catch (...) { pop(); throw; }
            pop();
        });
        if (tile.empty()) draw();
        else target.image({x, y, size.w, size.h}, tile, ContentScale::FillBounds, scaled(corners), {1, 1, 1, 1});
    }
    bool fadeChildren(Rect box, EdgeMask mask, const std::function<void()>& draw) {
        mask.span *= scale();
        return target.fadeLayer(map(box), mask, [&](Vec2 origin) {
            push(1, 1, 0, 0, -origin.x / transform.sx, -origin.y / transform.sy);
            try { draw(); }
            catch (...) { pop(); throw; }
            pop();
        });
    }
    bool turnKids(Rect box, TurnPose pose, float px, const std::function<void()>& draw) {
        const Rect area = map(box);
        const float x = (std::floor(area.x * px) - 1) / px;
        const float y = (std::floor(area.y * px) - 1) / px;
        const Size size{(std::ceil((area.x + area.w) * px) + 1) / px - x,
                        (std::ceil((area.y + area.h) * px) + 1) / px - y};
        const auto tile = target.sprite(size, [&](Canvas&) {
            push(1, 1, 0, 0, -x / transform.sx, -y / transform.sy);
            try { draw(); }
            catch (...) { pop(); throw; }
            pop();
        });
        if (tile.empty()) return false;
        const auto pivot = map(Vec2{box.x + box.w * .5f + pose.pivot.x, box.y + box.h * .5f + pose.pivot.y});
        const float w = tile.width() / px, h = tile.height() / px;
        const float dx = x + w * .5f - pivot.x + transform.sx * pose.offset.x;
        const float dy = y + h * .5f - pivot.y + transform.sy * pose.offset.y;
        const float c = std::cos(pose.radians), s = std::sin(pose.radians);
        target.imageTurn({pivot.x + c * dx - s * dy - w * .5f, pivot.y + s * dx + c * dy - h * .5f, w, h},
                         tile, pose.radians, 1, 0);
        return true;
    }
    bool scatKids(Rect box, float seconds, float px, ImageBitmap& tile, Rect& source,
                  const std::function<void()>& draw) {
        if (tile.empty() || !tile.gpu_tex() || !tile.gpu_tex()->name()) {
            const Rect area = map(box);
            const float x = std::floor(area.x * px) / px;
            const float y = std::floor(area.y * px) / px;
            const Size size{std::ceil((area.x + area.w) * px) / px - x,
                            std::ceil((area.y + area.h) * px) / px - y};
            tile = target.sprite(size, [&](Canvas&) {
                push(1, 1, 0, 0, -x / transform.sx, -y / transform.sy);
                try { draw(); }
                catch (...) { pop(); throw; }
                pop();
            });
            if (tile.empty()) return false;
            source = {x, y, tile.width() / px, tile.height() / px};
        }
        return target.scatter(source, tile, seconds, 1);
    }
    ImageBitmap blur(const ImageBitmap& source, Rect sample_px, float radius_px,
                     float input_scale, Color tint, float noise,
                     const ImageBitmap& noise_texture, Rect view) override {
        return target.blur(source, sample_px, radius_px, input_scale, tint, noise, noise_texture, view);
    }
    bool drawBlur(Rect dest, const ImageBitmap& source, Rect sample, const BlurSpec& spec,
                  const ImageBitmap& tile, Rect view, float alpha) override {
        return target.drawBlur(map(dest), source, sample, spec, tile, view, alpha);
    }
    bool blurMask(Rect dest, const ImageBitmap& source, const ImageBitmap& mask, float alpha) override {
        return target.blurMask(map(dest), source, mask, alpha);
    }
    bool backdrop(Rect bounds, Rect sample, const BlurSpec& spec, const ImageBitmap& tile,
                  float alpha) override {
        auto scaled = spec;
        const float factor = scale();
        scaled.radius *= factor;
        scaled.feather *= transform.sy;
        scaled.corner *= factor;
        for (auto& radius : scaled.corners) if (radius >= 0) radius *= factor;
        return target.backdrop(map(bounds), map(sample), scaled, tile, alpha);
    }
    void linearGradient(Rect box, Vec2 start, Vec2 end,
                        const std::vector<GradientStop>& stops, float radius) override {
        target.linearGradient(map(box), map(start), map(end), stops, radius * scale());
    }
    void linearGradientStroke(Rect box, Vec2 start, Vec2 end,
                              const std::vector<GradientStop>& stops,
                              float radius, float width) override {
        target.linearGradientStroke(map(box), map(start), map(end), stops,
                                    radius * scale(), width * scale());
    }
    void radialGradient(Rect box, Vec2 center, float radius,
                        const std::vector<GradientStop>& stops) override {
        target.radialGradient(map(box), map(center), radius * scale(), stops);
    }
    void line(Vec2 from, Vec2 to, float width, Color color) override {
        target.line(map(from), map(to), width * scale(), color);
    }
    bool fillFan(Vec2 center, const Vec2* rim, std::size_t count, Color color) override {
        fan.resize(count);
        for (std::size_t i = 0; i < count; ++i) fan[i] = map(rim[i]);
        return target.fillFan(map(center), fan.data(), count, color);
    }
    void clip(Rect box) override { target.clip(map(box)); }
    void unclip() override { target.unclip(); }
    void ripple(Rect box, float corner, Vec2 origin, float radius, Color color) override {
        target.ripple(map(box), corner * scale(), map(origin), radius * scale(), color);
    }
    void arc(Rect box, float start, float sweep, float width, Color color) override {
        target.arc(map(box), start, sweep, width * scale(), color);
    }
    void dashRing(Rect box, float width, float dash, Color color) override {
        target.dashRing(map(box), width * scale(), dash * scale(), color);
    }
    void annular(Rect box, float start, float sweep, float width, float grad,
                 Color inside, Color outside) override {
        target.annular(map(box), start, sweep, width * scale(), grad * scale(), inside, outside);
    }
    void roundRect(Rect box, const std::array<float, 4>& radii, Color color) override {
        target.roundRect(map(box), scaled(radii), color);
    }
    void roundStroke(Rect box, const std::array<float, 4>& radii, float width, Color color) override {
        target.roundStroke(map(box), scaled(radii), width * scale(), color);
    }
    void roundRipple(Rect box, const std::array<float, 4>& radii, Vec2 origin,
                     float radius, Color color) override {
        target.roundRipple(map(box), scaled(radii), map(origin), radius * scale(), color);
    }
    void shadow(Rect box, const std::array<float, 4>& radii, float elevation, Color color) override {
        target.shadow(map(box), scaled(radii), elevation * scale(), color);
    }
private:
    struct Transform { float sx = 1, sy = 1, tx = 0, ty = 0; };
    Vec2 map(Vec2 point) const {
        return {point.x * transform.sx + transform.tx, point.y * transform.sy + transform.ty};
    }
    Rect map(Rect box) const {
        const Vec2 top = map(Vec2{box.x, box.y});
        return {top.x, top.y, box.w * transform.sx, box.h * transform.sy};
    }
    float scale() const { return std::sqrt(std::abs(transform.sx * transform.sy)); }
    std::array<float, 4> scaled(std::array<float, 4> radii) const {
        for (auto& radius : radii) radius *= scale();
        return radii;
    }
    Canvas& target;
    Transform transform;
    std::vector<Transform> stack;
    std::vector<Vec2> fan;
};

namespace {
struct PaintPos {
    float sx = 1, sy = 1, x = 0, y = 0;
    explicit operator bool() const { return sx != 1 || sy != 1 || x != 0 || y != 0; }
    Rect map(Rect box) const { return {box.x * sx + x, box.y * sy + y, box.w * sx, box.h * sy}; }
    Rect local(Rect box) const { return {(box.x - x) / sx, (box.y - y) / sy, box.w / sx, box.h / sy}; }
};

struct CanScope {
    PaintCanvas& canvas;
    bool scaled;
    CanScope(PaintCanvas& canvas, PaintPos pos) : canvas(canvas), scaled(bool(pos)) {
        if (scaled) canvas.push(pos.sx, pos.sy, 0, 0, pos.x, pos.y);
    }
    ~CanScope() { if (scaled) canvas.pop(); }
};

struct VisibilityValue {
    float from = 1, goal = 1, value = 1, duration = 0;
    double started = 0;
    Easing easing = Easing::Standard;
};
struct VisibilityMotion {
    std::array<VisibilityValue, 4> channel;
    bool initialized = false, target = false;
};
struct TextFade {
    float from = 0, value = 0;
    bool shown = false;
    double started = 0;

    bool step(bool show, double now, bool snap, bool decor = false) {
        auto sample = [&] {
            float part = clamp(static_cast<float>((now - started) / (shown || decor ? .15 : .10)), 0, 1);
            float curve = decor ? easing::standard(part) : shown ? easing::decel(part) : easing::accel(part);
            return from + ((shown ? 1.f : 0.f) - from) * curve;
        };
        value = sample();
        if (shown != show) {
            from = value;
            shown = show;
            started = now;
        }
        if (snap) from = value = show ? 1.f : 0.f;
        return value != (shown ? 1.f : 0.f);
    }
};
constexpr const char* edit_labels[] = {"Copy", "Cut", "Paste", "Select all", ""};
constexpr auto edit_items = std::size(edit_labels);
struct TextTools {
    Rect menu;
    std::array<float, edit_items> widths{};
    std::array<bool, edit_items> items{};
    std::string mark_label;
    bool below = false, motion = true, dim = false;
    TextFade bar_fx;
    Rect shown;
    float shown_s = 1;
    Rect wave_box;
    Vec2 wave_at;
    double wave_in = -1, wave_out = -1;
    std::array<Vec2, 3> grips{};
    std::array<int, 3> grip_side{{-1, 1, 0}};
    std::array<TextFade, 3> grip_fx{};
    Color ink, fill, shade, label;
};
enum class Kind { Column, Row, Box, Surface, Card, Visibility, Text, Image, TextField, Spacer, Divider, Button, Switch,
                  Checkbox, Radio, Slider, LinearProgress, CircularProgress, Badge, BadgedBox,
                  Icon, IconBtn, NavItem, Overlay, TabRow, Tab, List, NavRow,
                  LazyColumn, LazyRow, LazyGrid, EdgeList };
enum class LayerPlace { Center, Anchor, Bottom, Snack, Full };
struct MovingLayer {
    std::function<detail::LayerPlacement(double)> sample;
    detail::LayerPlacement placement;
    bool window;
    ImageBitmap frame;
    std::optional<Color> status;
    void invalidate() {
        frame = {};
        status.reset();
    }
};
struct Node {
    Node() = default;
    Node(Kind kind, std::string id, const Modifier& mod, std::size_t palette)
        : kind(kind), id(std::move(id)), mod(mod), palette(palette) {}

    Kind kind = Kind::Box;
    std::size_t ordinal = 0;
    std::string id, text;
    Modifier mod;
    Rect box;
    Rect paint_box;
    Size want;
    Size text_box;
    float wrap_w = -1, wrap_h = -1;
    std::vector<Node> children;
    std::vector<std::string> lines;
    std::vector<float> leading, line_widths;
    std::vector<TextDir> line_dirs;
    std::vector<TextMap> line_maps;
    std::vector<Rect> glyphs;
    std::vector<std::size_t> line_starts;
    struct FieldRow {
        float top, height, font, inset;
        std::size_t block;
        float pad = 0;
    };
    struct FieldGroup {
        std::size_t first = 0, count = 0, shown = 0, cut = 0;
        bool rtl = false;
    };
    std::vector<FieldRow> field_rows;
    std::vector<FieldGroup> field_groups;
    Action click, layer_back;
    std::function<void(bool)> toggle;
    std::function<void(float)> change;
    std::function<void(std::string)> text_change;
    TextFieldOptions text_options;
    TextOptions text_display;
    ImageBitmap bitmap;
    std::function<void(Canvas&, Rect, float)> draw;
    std::function<void(TextInk)> ink_sample;
    std::shared_ptr<const TextMark> text_mark;
    Size intrinsic;
    ContentScale content_scale = ContentScale::Fit;
    Color image_tint = {1, 1, 1, 1};
    ButtonKind button = ButtonKind::Filled;
    ButtonColors button_colors;
    Arrangement arrangement = Arrangement::Start;
    Alignment alignment = Alignment::TopStart;
    FontWeight weight = FontWeight::Normal;
    FontFamily family = FontFamily::Default;
    IconName icon = IconName::Home;
    Color ink = {0, 0, 0, -1};
    float text_shift_x = 0, text_shift_y = 0;
    float field_tail = 0;
    float font = 16, text_h = 24, gap = 0, value = 0, low = 0, high = 1, extent = 0;
    float visibility_height = 1, visibility_alpha = 1, visibility_slide = 0;
    float visibility_scale = 1, visibility_extent = 0;
    float ink_top = 0, ink_bot = 0;
    float page_position = 0;
    EdgeMask edge_mask;
    TurnAnim turn;
    std::function<float(double)> scatter;
    std::shared_ptr<detail::LazyData> lazy;
    std::shared_ptr<MovingLayer> moving_layer;
    std::shared_ptr<detail::Cell<VisibilityMotion>> vis;
    std::size_t lazy_index = 0;
    double timeout = -1;
    bool checked = false, enabled = true;
    bool pass_show = false;
    bool exiting = false, shared_mark = false, menu_top = false;
    bool glass = false, split = false, passive = false, clip_ink = false;
    std::optional<SheetMotion> sheet_fx;
    Rect menu_seed, menu_hit;
    Insets menu_safe;
    std::optional<Vec2> menu_at;
    float menu_dy = 0;
    bool app_bar = false, status_on = false, explicit_alignment = false;
    bool visibility_content = true, vis_bottom = false, edge_body = false, under_end = false;
    bool full_item = false;
    bool draw_static = false;
    LayerPlace place = LayerPlace::Center;
    std::string anchor;
    std::size_t palette = 0;
};
std::array<float, 4> clip_rads(const Modifier& mod, Rect box) {
    auto radii = mod.radii;
    const float limit = std::min(box.w, box.h) * .5f;
    for (float& radius : radii) radius = clamp(radius < 0 ? mod.corner : radius, 0, limit);
    return radii;
}
bool in_panel(Rect box, const std::array<float, 4>& radii, Vec2 at) {
    if (!box.contains(at)) return false;
    const float x = at.x - box.x, y = at.y - box.y;
    const bool right = x > box.w * .5f, bottom = y > box.h * .5f;
    const float rad = radii[bottom ? (right ? 2 : 3) : (right ? 1 : 0)];
    const float dx = std::max(0.f, rad - (right ? box.w - x : x));
    const float dy = std::max(0.f, rad - (bottom ? box.h - y : y));
    return dx * dx + dy * dy <= rad * rad;
}
Node* part(Node& node, const char* tag) {
    for (auto& child : node.children) if (child.mod.tag == tag) return &child;
    return nullptr;
}
bool wrapped(const Node& node) {
    if (node.kind == Kind::Text && node.lines.size() > 1) return true;
    for (const auto& child : node.children) if (wrapped(child)) return true;
    return false;
}
bool touch(const Node& node) {
    if (node.kind == Kind::Button || node.kind == Kind::IconBtn || node.kind == Kind::Switch ||
        node.kind == Kind::Checkbox || node.kind == Kind::Radio || node.kind == Kind::TextField) return true;
    for (const auto& child : node.children) if (touch(child)) return true;
    return false;
}
using NodeMap = std::unordered_map<std::string_view, Node*>;
void index_text(Node& node, NodeMap& index) {
    if (node.kind == Kind::Text && node.wrap_w >= 0) index.emplace(node.id, &node);
    for (auto& child : node.children) index_text(child, index);
}
void reuse_text(Node& node, const NodeMap& index) {
    if (node.kind == Kind::Text) {
        auto found = index.find(node.id);
        if (found != index.end()) {
            auto& old = *found->second;
            if (node.text == old.text && node.font == old.font && node.text_h == old.text_h &&
                node.weight == old.weight && node.family == old.family &&
                node.text_display.max_lines == old.text_display.max_lines &&
                node.text_display.soft_wrap == old.text_display.soft_wrap &&
                node.text_display.align == old.text_display.align &&
                node.text_display.overflow == old.text_display.overflow) {
                node.lines = std::move(old.lines);
                node.leading = std::move(old.leading);
                node.line_widths = std::move(old.line_widths);
                node.line_dirs = std::move(old.line_dirs);
                node.glyphs = std::move(old.glyphs);
                node.text_box = old.text_box;
                node.wrap_w = old.wrap_w;
                node.wrap_h = old.wrap_h;
            }
        }
    }
    for (auto& child : node.children) reuse_text(child, index);
}
using Slots = std::unordered_map<std::string, std::shared_ptr<detail::Slot>>;
struct Build {
    Node* node;
    Canvas* canvas = nullptr;
    std::deque<Scheme>* palettes;
    Slots* slots;
    std::shared_ptr<detail::Signal> signal;
    std::shared_ptr<detail::TaskClock> task_clock;
    // Slots claimed in this build carry this pass.
    std::uint64_t pass = 0;
    std::unordered_set<std::string>* ids = nullptr;
    std::function<Size(Node&, float, float)> measure;
    std::vector<std::string> retained_scopes;
    std::vector<std::shared_ptr<MovingLayer>>* moving_layers;
    std::unordered_map<std::string, std::size_t> ordinals;
    std::string scope;
    std::vector<std::pair<const void*, std::shared_ptr<detail::Slot>>> locals;
    struct Effect {
        std::string id, key;
        Action enter, leave;
    };
    struct BackEntry {
        bool enabled = true;
        Action action;
    };
    struct TaskEntry {
        std::string id, key;
        Task task;
        TaskCallback on_cancel;
        TaskErrorCallback on_error;
    };
    std::vector<Effect> effects;
    std::vector<Action> side_effects;
    std::vector<BackEntry> back_handlers;
    std::vector<TaskEntry> tasks;
    std::vector<std::pair<std::string, CoroutineScope>> task_groups;
    double now = 0;
    float density = 1, font_scale = 1, safe_top = 0;
    Size window, full_window;
    std::size_t palette = 0, root_palette = 0;
    Color status_fill;
    ImageBitmap status_img;
    bool root_theme = false, top_slot = false, has_status = false, snap = false, vis_on = false;
    std::deque<Node>* overlays = nullptr;
    float opacity = 1;
    bool input = true, prefetch = true;
    TextStyle text_style;
    std::string snack_host;
    // The previous composition, from which unchanged rows may be moved.
    Node* last_root = nullptr;
    const std::deque<Scheme>* last_palettes = nullptr;
    bool reuse = false;
};
thread_local Build* current = nullptr;
thread_local std::weak_ptr<detail::Signal> read_override;
#ifdef __ANDROID__
// Names the code that declared UI outside composition: library offsets for llvm-symbolizer.
void log_callers() {
    int depth = 0;
    _Unwind_Backtrace([](_Unwind_Context* frame, void* arg) {
        auto& at = *static_cast<int*>(arg);
        const auto pc = _Unwind_GetIP(frame);
        Dl_info info{};
        if (pc && dladdr(reinterpret_cast<void*>(pc), &info) && info.dli_fname) {
            const char* name = std::strrchr(info.dli_fname, '/');
            __android_log_print(ANDROID_LOG_ERROR, "m3cpp", "Outside composition #%d %s+0x%zx", at,
                                name ? name + 1 : info.dli_fname,
                                static_cast<std::size_t>(pc - reinterpret_cast<std::uintptr_t>(info.dli_fbase)));
        }
        return ++at < 24 ? _URC_NO_REASON : _URC_END_OF_STACK;
    }, &depth);
}
#endif
Build& context() {
    if (!current) {
#ifdef __ANDROID__
        log_callers();
#endif
        throw std::logic_error("UI declarations require Engine::setContent composition");
    }
    return *current;
}
std::string token(const std::string& text) { return std::to_string(text.size()) + ":" + text; }
// Pass numbers start above zero, the stamp of a slot no build has claimed.
std::uint64_t next_pass() {
    static std::atomic<std::uint64_t> last{0};
    return ++last;
}
struct Guard {
    Build* previous;
    explicit Guard(Build& build) : previous(current) { current = &build; }
    ~Guard() { current = previous; }
};
Node& add(Kind kind, const Modifier& mod) {
    auto& build = context();
    std::size_t ordinal = build.scope.empty() ? build.node->ordinal++ :
                          build.ordinals[build.node->id + "/" + build.scope]++;
    std::string id;
    id.reserve(build.node->id.size() + build.scope.size() + mod.tag.size() + 24);
    id = build.node->id;
    id += '/'; id += build.scope;
    id += std::to_string(static_cast<int>(kind)); id += ':';
    if (mod.tag.empty()) {
        id += 'i';
        id += std::to_string(ordinal);
    } else {
        id += 'k';
        id += std::to_string(mod.tag.size());
        id += ':';
        id += mod.tag;
    }
    if (!build.ids->insert(id).second) throw std::logic_error("duplicate UI node key: " + mod.tag);
    return build.node->children.emplace_back(kind, std::move(id), mod, build.palette);
}
void nested(Node& node, const Content& content, bool prefetch = true) {
    auto& build = context();
    Node* previous = build.node;
    std::string scope = std::move(build.scope);
    float opacity = build.opacity;
    bool input = build.input;
    const bool prior = build.prefetch;
    build.prefetch = prior && prefetch;
    build.opacity *= node.mod.opacity;
    build.input = build.input && node.mod.input_on && node.mod.click_on && node.enabled;
    build.node = &node; build.scope.clear();
    try { if (content) content(); }
    catch (...) {
        build.node = previous; build.scope = std::move(scope); build.opacity = opacity; build.input = input;
        build.prefetch = prior;
        throw;
    }
    build.node = previous; build.scope = std::move(scope);
    build.opacity = opacity; build.input = input;
    build.prefetch = prior;
}
Node& container(Kind kind, const Modifier& mod, const Content& content, float gap = 0) {
    if (!std::isfinite(gap)) throw std::invalid_argument("gap");
    auto& node = add(kind, mod); node.gap = gap; nested(node, content);
    return node;
}
float line_h(float font) { return font <= 16 ? font + 8 : font + 6; }
bool text_fits(float extent, float width) {
    // Padding round trips can lose one float ULP at an exact measured width.
    return extent <= width + .001f;
}
std::pair<std::size_t, std::size_t> para_end(std::string_view text, std::size_t start) {
    for (auto at = text.find_first_of("\r\n\xe2", start); at != std::string_view::npos;
         at = text.find_first_of("\r\n\xe2", at + 1)) {
        if (text[at] == '\n') return {at, at + 1};
        if (text[at] == '\r') return {at, at + 1 + (at + 1 < text.size() && text[at + 1] == '\n')};
        if (const auto cp = detail::peek_cp(text, at); cp == 0x2028 || cp == 0x2029) return {at, at + 3};
    }
    return {text.size(), std::string_view::npos};
}

void wrap(Canvas& canvas, std::string_view text, float font, float width, FontWeight weight,
          FontFamily family, TextDir dir, std::vector<std::string>& lines) {
    const auto first = text.find_first_not_of(' ');
    if (first == std::string_view::npos) {
        lines.emplace_back();
        return;
    }
    text.remove_prefix(first);
    if (text.find(' ') != std::string_view::npos) {
        std::string whole(text);
        if (text_fits(canvas.measureFace(whole, font, weight, family, dir).w, width)) {
            lines.push_back(std::move(whole));
            return;
        }
    }
    std::string line;
    for (std::size_t pos = 0; pos < text.size();) {
        if (text[pos] == ' ') {
            if (!line.empty()) line += ' ';
            ++pos; continue;
        }
        std::size_t end = text.find(' ', pos);
        if (end == std::string::npos) end = text.size();
        std::string word(text.substr(pos, end - pos));
        std::string trial = line + word;
        float length = canvas.measureFace(trial, font, weight, family, dir).w;
        if (text_fits(length, width)) {
            line = std::move(trial);
            pos = end; continue;
        }
        if (!line.empty()) {
            while (!line.empty() && line.back() == ' ') line.pop_back();
            lines.push_back(line); line.clear();
            length = canvas.measureFace(word, font, weight, family, dir).w;
        }
        if (text_fits(length, width)) line = std::move(word);
        else {
            // Only oversized words need individual glyph checks.
            for (std::size_t part = pos; part < end;) {
                const auto next = detail::glyph_end(text, part);
                std::string glyph(text.substr(part, next - part));
                if (!line.empty() && !text_fits(canvas.measureFace(line + glyph, font, weight, family, dir).w, width)) {
                    lines.push_back(line); line.clear();
                }
                line += glyph;
                part = next;
            }
        }
        pos = end;
    }
    lines.push_back(std::move(line));
}
std::size_t next_utf8(const std::string& text, std::size_t index) {
    if (index >= text.size()) return text.size();
    ++index;
    while (index < text.size() && (static_cast<unsigned char>(text[index]) & 0xc0) == 0x80) ++index;
    return index;
}
std::size_t prev_utf8(std::string_view text, std::size_t index) {
    if (index == 0) return 0;
    --index;
    while (index > 0 && (static_cast<unsigned char>(text[index]) & 0xc0) == 0x80) --index;
    return index;
}
std::size_t utf8_count(const std::string& text) {
    std::size_t count = 0;
    for (std::size_t index = 0; index < text.size(); index = next_utf8(text, index)) ++count;
    return count;
}
std::size_t utf8_limit(const std::string& text, std::size_t count) {
    std::size_t index = 0;
    while (count-- && index < text.size()) index = next_utf8(text, index);
    return index;
}
std::size_t utf8_boundary(const std::string& text, std::size_t index) {
    index = std::min(index, text.size());
    while (index > 0 && index < text.size() &&
           (static_cast<unsigned char>(text[index]) & 0xc0) == 0x80) --index;
    return index;
}
std::string single_line(std::string text) {
    for (auto& ch : text) if (ch == '\n' || ch == '\r') ch = ' ';
    return text;
}
bool end_space(std::uint32_t cp) {
    return cp == ' ' || cp == '\t' || cp == 0x1680 || cp == 0x205f || cp == 0x3000 ||
           (cp >= 0x2000 && cp <= 0x200a && cp != 0x2007);
}
std::size_t line_ink(std::string_view text) {
    auto end = text.size();
    while (end > 0) {
        const auto before = prev_utf8(text, end);
        if (!end_space(detail::peek_cp(text, before))) break;
        end = before;
    }
    return end;
}
#ifdef __ANDROID__
struct UBreakIterator;
struct UText;
struct IcuBreak {
    // The public ICU C API starts at 31 and needs the system ICU data directory.
    void* lib = std::getenv("ANDROID_I18N_ROOT") ? dlopen("libicu.so", RTLD_NOW | RTLD_LOCAL) : nullptr;

    template<class Fn>
    Fn sym(const char* name) const {
        return lib ? reinterpret_cast<Fn>(dlsym(lib, name)) : nullptr;
    }

    UBreakIterator* (*open)(int, const char*, const char16_t*, std::int32_t, int*) =
        sym<decltype(open)>("ubrk_open");
    void (*close)(UBreakIterator*) = sym<decltype(close)>("ubrk_close");
    void (*set)(UBreakIterator*, UText*, int*) = sym<decltype(set)>("ubrk_setUText");
    std::int32_t (*next)(UBreakIterator*) = sym<decltype(next)>("ubrk_next");
    UText* (*text)(UText*, const char*, std::int64_t, int*) = sym<decltype(text)>("utext_openUTF8");
    UText* (*drop)(UText*) = sym<decltype(drop)>("utext_close");
};
bool icu_break(std::string_view text, std::vector<std::size_t>& breaks) {
    static const IcuBreak icu;
    if (!icu.open || !icu.close || !icu.set || !icu.next || !icu.text || !icu.drop ||
        text.size() > static_cast<std::size_t>(std::numeric_limits<std::int32_t>::max())) return false;
    int status = 0;
    constexpr int ubrk_line = 2;
    std::unique_ptr<UBreakIterator, decltype(icu.close)> iter(
        icu.open(ubrk_line, nullptr, nullptr, 0, &status), icu.close);
    if (!iter || status > 0) return false;
    std::unique_ptr<UText, decltype(icu.drop)> utf(
        icu.text(nullptr, text.data(), text.size(), &status), icu.drop);
    if (!utf || status > 0) return false;
    icu.set(iter.get(), utf.get(), &status);
    if (status > 0) return false;
    std::size_t edge = 0;
    for (auto at = icu.next(iter.get()); at >= 0; at = icu.next(iter.get())) {
        const auto off = static_cast<std::size_t>(at);
        if (off == 0) continue;
        if (off >= text.size()) break;
        while (edge < off) edge = detail::glyph_end(text, edge);
        if (edge != off) continue;
        const auto cp = detail::peek_cp(text, prev_utf8(text, off));
        // Android's simple line breaker leaves these boundaries to hyphenation.
        if (cp == '-' || cp == 0x00ad || cp == 0x058a || cp == 0x05be || cp == 0x1400 ||
            cp == 0x2010 || cp == 0x2013 || cp == 0x2027 || cp == 0x2e17 || cp == 0x2e40) continue;
        breaks.push_back(off);
    }
    return true;
}
#endif
std::vector<std::size_t> line_breaks(std::string_view text) {
    std::vector<std::size_t> breaks;
#ifdef __ANDROID__
    if (!icu_break(text, breaks))
#endif
    {
        bool space = false;
        for (std::size_t pos = 0; pos < text.size();) {
            const auto cp = detail::peek_cp(text, pos);
            const bool blank = end_space(cp) || cp == 0x200b;
            if (space && !blank) breaks.push_back(pos);
            space = blank;
            pos = detail::glyph_end(text, pos);
        }
    }
    breaks.push_back(text.size());
    return breaks;
}
bool pass_field(const Node& node) {
    return node.text_options.keyboard_type == KeyboardType::Password;
}

std::size_t field_len(const Node& node, std::size_t line) {
    return pass_field(node) ? node.text.size() : node.lines[line].size();
}

std::vector<FontSpan> cut_font(const TextFieldOptions& opts, std::size_t first, std::size_t last) {
    if (opts.keyboard_type == KeyboardType::Password) return {};
    std::vector<FontSpan> spans;
    if (opts.marks) for (const auto& font : opts.marks->fonts) {
        const auto a = std::max(first, font.first), b = std::min(last, font.last);
        if (a < b) spans.push_back({a - first, b - first, font.family, font.weight});
    }
    return spans;
}

void wrap_field(Canvas& canvas, Node& node, float width) {
    node.lines.clear();
    node.line_starts.clear();
    node.line_dirs.clear();
    node.field_rows.clear();
    const bool masked = pass_field(node) && !node.pass_show;
    const bool single = masked || node.text_options.single_line;
    constexpr std::string_view dot = "•";
    std::string mask;
    std::vector<std::size_t> offsets;
    if (masked) {
        offsets.push_back(0);
        for (std::size_t i = 0; i < node.text.size();) {
            i = detail::glyph_end(node.text, i);
            offsets.push_back(i);
            mask.append(dot);
        }
    }
    const auto* marks = node.text_options.marks.get();
    const auto count = marks && !single ? marks->blocks.size() : 0;
    node.field_groups.assign(count, {});
    std::size_t slot = 0;
    const auto& text = masked ? mask : node.text;
    for (std::size_t start = 0; start != std::string::npos;) {
        const auto [end, next] = single ? std::make_pair(text.size(), std::string::npos) : para_end(text, start);
        const auto para = std::string_view(text).substr(start, end - start);
        const auto dir = masked ? TextDir::Ltr : canvas.textDir(para);
        while (slot < count && marks->blocks[slot].last <= start) ++slot;
        const auto* block = slot < count && marks->blocks[slot].first <= start ? &marks->blocks[slot] : nullptr;
        const auto font = block && block->font > 0 ? block->font : node.font;
        const auto inset = block ? block->inset : 0.f;
        std::size_t first = 0;
        auto push = [&](std::size_t last) {
            if (block) {
                auto& group = node.field_groups[slot];
                if (!group.count++) group.first = node.lines.size();
                group.rtl |= dir == TextDir::Rtl;
                if (block->folded && block->limit && group.count > block->limit) {
                    if (!group.cut) group.cut = start + first;
                    first = last;
                    return;
                }
                ++group.shown;
            }
            node.lines.emplace_back(para.substr(first, last - first));
            node.line_starts.push_back(start + first);
            node.line_dirs.push_back(dir);
            node.field_rows.push_back({0, node.text_h, font, inset, block ? slot : count});
            first = last;
        };
        auto fits = [&](std::size_t last) {
            if (last <= first) return true;
            const auto line = std::string(para.substr(first, last - first));
            const auto fonts = cut_font(node.text_options, start + first, start + last);
            const auto size = fonts.empty() ? canvas.measureFace(line, font, node.weight, node.family, dir) :
                canvas.shapeRun(line, font, node.weight, node.family, dir, fonts).size;
            return text_fits(size.w, std::max(0.f, width - inset));
        };
        if (!single && !fits(line_ink(para))) {
            std::size_t last = 0;
            for (auto stop : line_breaks(para)) {
                const auto ink = line_ink(para.substr(0, stop));
                if (!fits(ink)) {
                    const bool has_word = last > first;
                    if (has_word) push(last);
                    if (!has_word || !fits(ink)) {
                        for (auto pos = first; pos < ink;) {
                            const auto after = detail::glyph_end(para, pos);
                            if (pos > first && !fits(after)) push(pos);
                            pos = after;
                        }
                    }
                }
                last = stop;
            }
        }
        push(para.size());
        start = next;
    }
    node.leading.clear();
    node.line_widths.clear();
    node.line_maps.clear();
    float max_w = 0, top = 0;
    for (std::size_t i = 0; i < node.lines.size(); ++i) {
        const auto& item = node.lines[i];
        const auto dir = node.line_dirs[i];
        const auto first = node.line_starts[i];
        const auto fonts = cut_font(node.text_options, first, first + item.size());
        auto& row = node.field_rows[i];
        auto shape = fonts.empty() ? FontLine{canvas.measureFace(item.empty() ? " " : item, row.font, node.weight,
            node.family, dir), {}, canvas.textMap(item, row.font, node.weight, node.family, dir), 0} :
            canvas.shapeRun(item, row.font, node.weight, node.family, dir, fonts);
        const auto size = shape.size;
        node.line_widths.push_back(item.empty() ? 0 : size.w);
        max_w = std::max(max_w, node.line_widths.back() + row.inset);
        float pad = 0;
        if (row.block < count) {
            const auto& block = marks->blocks[row.block];
            const auto& group = node.field_groups[row.block];
            const float gap = group.count == 1 ? block.short_gap : block.gap;
            if (i == group.first) pad = gap + (block.last == text.size() ? block.gap : 0.f);
            row.height += pad;
            if (i + 1 == group.first + group.shown) {
                row.height += gap;
                if (block.limit && group.count > block.limit &&
                    (group.rtl || size.w + row.inset > width - std::max(block.control.w, block.reserve) - block.edge))
                    row.height += block.control.h;
            }
        }
        row.top = count ? top : i * node.text_h;
        row.pad = pad;
        top += row.height;
        node.leading.push_back((node.text_h - size.h) * .5f + pad);
        if (masked && !item.empty()) {
            auto& spans = shape.map.spans;
            if (spans.empty()) {
                const float advance = size.w / (offsets.size() - 1);
                for (std::size_t i = 1; i < offsets.size(); ++i)
                    spans.push_back({offsets[i - 1], offsets[i], (i - 1) * advance, i * advance, 0});
            } else {
                // Caret and IME selection positions refer to the original UTF-8 bytes.
                for (auto& span : spans) {
                    span.first = offsets[span.first / dot.size()];
                    span.last = offsets[span.last / dot.size()];
                }
            }
        } else if (marks && !marks->art.empty()) {
            auto& spans = shape.map.spans;
            for (const auto& art : marks->art) {
                if (art.first < first || art.last > first + item.size()) continue;
                const auto contains = [&](const TextSpan& span) {
                    return first + span.first >= art.first && first + span.last <= art.last;
                };
                auto start = std::find_if(spans.begin(), spans.end(), contains);
                if (start == spans.end()) continue;
                const auto end = std::find_if_not(start, spans.end(), contains);
                // A fallback font can report variation selectors and joined glyphs as separate spans.
                float left = std::min(start->head, start->tail), right = std::max(start->head, start->tail);
                for (auto it = start + 1; it != end; ++it) {
                    left = std::min({left, it->head, it->tail});
                    right = std::max({right, it->head, it->tail});
                }
                const bool rtl = start->level & 1;
                *start = {art.first - first, art.last - first, rtl ? right : left, rtl ? left : right, start->level};
                spans.erase(start + 1, end);
            }
        }
        node.line_maps.push_back(std::move(shape.map));
    }
    node.text_box = {max_w, count ? top : node.text_h * node.lines.size()};
    node.wrap_w = width;
}
constexpr float label_top = 8;
constexpr double blink_s = .5;
constexpr float tap_slop = 8;
constexpr float menu_slop = 2 * tap_slop;
bool has_label(const Node& node) { return !node.text_options.label.empty(); }

Rect field_box(const Node& node) {
    Rect box = node.box;
    const float top = has_label(node) ? std::min(label_top, box.h) : 0.f;
    return {box.x, box.y + top, box.w, box.h - top};
}

Rect field_area(const Node& node) {
    Rect box = field_box(node);
    if (has_label(node) || !node.text_options.single_line) {
        box.x += node.mod.pad_x;
        box.w = std::max(0.f, box.w - 2 * node.mod.pad_x);
    }
    box.w = std::max(0.f, box.w - node.field_tail);
    if (!node.text_options.single_line) {
        box.y += node.mod.pad_y;
        box.h = std::max(0.f, box.h - 2 * node.mod.pad_y);
    }
    return box;
}

float line_top(const Node& node) {
    Rect box = field_box(node);
    const auto height = std::max(node.text_box.h, node.text_h * node.text_options.min_lines);
    float top = (box.h - height) * .5f;
    if (has_label(node) || !node.text_options.single_line) top = std::max(node.mod.pad_y, top);
    return box.y + top - node.text_shift_y;
}

float field_left(const Node& node, std::size_t line) {
    const float inner_w = node.box.w - 2 * node.mod.pad_x - node.field_tail;
    const auto inset = node.field_rows[line].inset;
    const bool rtl = node.line_dirs[line] == TextDir::Rtl;
    const float lead = rtl ? 0.f : inset;
    const float extra = inner_w - node.line_widths[line] - inset;
    if (node.text_options.align == TextAlign::Center) return lead + std::max(0.f, extra * .5f);
    if (node.text_options.align == TextAlign::End) return lead + std::max(0.f, extra);
    if (!rtl) return lead;
    const float left = inner_w - node.line_widths[line] - 2;
    return node.text_options.single_line ? std::max(0.f, left) : left;
}

std::size_t field_row(const Node& node, float y) {
    const auto after = std::upper_bound(node.field_rows.begin(), node.field_rows.end(), y,
        [](float at, const Node::FieldRow& row) { return at < row.top; });
    return after == node.field_rows.begin() ? 0 : static_cast<std::size_t>(after - node.field_rows.begin() - 1);
}

FieldMark::BlockInk field_block(const Node& node, std::size_t slot) {
    const auto& spec = node.text_options.marks->blocks[slot];
    const auto& group = node.field_groups[slot];
    const auto& first = node.field_rows[group.first];
    const auto& last = node.field_rows[group.first + group.shown - 1];
    auto panel = field_area(node);
    panel.y = line_top(node) + first.top;
    panel.h = last.top + last.height - first.top;
    Rect control;
    if (spec.limit && group.count > spec.limit && spec.control.w > 0 && spec.control.h > 0)
        control = {panel.x + panel.w - spec.edge - spec.control.w, panel.y + panel.h - spec.edge - spec.control.h,
            spec.control.w, spec.control.h};
    return {spec.first, panel, control, spec.folded, group.rtl, false};
}

std::optional<std::size_t> block_at(const Node& node, Vec2 point) {
    if (node.kind != Kind::TextField || !node.text_options.marks || !node.text_options.marks->block_tap ||
        !field_area(node).contains(point)) return {};
    for (std::size_t slot = 0; slot < node.field_groups.size(); ++slot) {
        if (!node.field_groups[slot].shown) continue;
        const auto ink = field_block(node, slot);
        if (ink.control.contains(point)) return ink.first;
    }
    return {};
}

std::size_t field_edge(const Node& node, std::size_t pos, bool ahead) {
    for (std::size_t slot = 0; slot < node.field_groups.size(); ++slot) {
        const auto cut = node.field_groups[slot].cut;
        const auto end = node.text_options.marks->blocks[slot].last;
        if (cut && cut < pos && pos < end) return ahead ? end : cut;
    }
    return pos;
}

bool reader_field(const Node& node) {
    return node.kind == Kind::TextField && node.text_options.read_only && !node.text_options.show_ime && !node.text_change;
}

bool field_ink_at(const Node& node, Vec2 point) {
    if (!field_area(node).contains(point) || node.field_rows.empty()) return false;
    const float y = point.y - line_top(node);
    if (y < 0 || y >= node.text_box.h) return false;
    const auto index = field_row(node, y);
    const float x = point.x - node.box.x - node.mod.pad_x + node.text_shift_x - field_left(node, index);
    return x >= 0 && x < node.line_widths[index];
}

bool soft_end(const Node& node, std::size_t line) {
    return line + 1 < node.lines.size() &&
           node.line_starts[line] + field_len(node, line) == node.line_starts[line + 1];
}

float prefix_w(Canvas& canvas, const Node& node, std::size_t line, std::size_t end) {
    return canvas.measureFace(node.lines[line].substr(0, end), node.field_rows[line].font, node.weight,
                              node.family, node.line_dirs[line]).w;
}

std::size_t field_index(Canvas& canvas, const Node& node, Vec2 point) {
    if (node.lines.empty()) return 0;
    float x = point.x - node.box.x - node.mod.pad_x + node.text_shift_x;
    const std::size_t line = field_row(node, point.y - line_top(node));
    x -= field_left(node, line);
    const auto start = node.line_starts[line];
    const auto& text = node.lines[line];
    const auto hit = [&](std::size_t off) {
        // The shared offset belongs to the following line's caret.
        if (off == text.size() && soft_end(node, line)) off = detail::glyph_prev(text, off);
        return start + off;
    };
    const auto& spans = node.line_maps[line].spans;
    if (!spans.empty()) {
        for (const auto& span : spans) {
            if (x < std::max(span.head, span.tail))
                return hit(std::abs(x - span.head) <= std::abs(x - span.tail)
                    ? span.first : span.last);
        }
        const auto& edge = spans.back();
        return hit(edge.level & 1 ? edge.first : edge.last);
    }
    for (std::size_t pos = 0; pos < text.size();) {
        const auto next = detail::glyph_end(text, pos);
        const float before = prefix_w(canvas, node, line, pos);
        const float after = prefix_w(canvas, node, line, next);
        if (x < (before + after) * .5f) return start + pos;
        pos = next;
    }
    return hit(field_len(node, line));
}
bool word_byte(unsigned char value) {
    return value >= 0x80 || (value >= 'a' && value <= 'z') ||
           (value >= 'A' && value <= 'Z') || (value >= '0' && value <= '9') || value == '_';
}
std::pair<std::size_t, std::size_t> word_range(const std::string& text, std::size_t index) {
    if (text.empty()) return {0, 0};
    index = utf8_boundary(text, std::min(index, text.size()));
    if (index == text.size()) index = prev_utf8(text, index);
    if (!word_byte(static_cast<unsigned char>(text[index])) && index > 0) {
        const auto before = prev_utf8(text, index);
        if (word_byte(static_cast<unsigned char>(text[before]))) index = before;
    }
    const bool word = word_byte(static_cast<unsigned char>(text[index]));
    std::size_t first = index, last = next_utf8(text, index);
    if (word) {
        while (first > 0) {
            auto before = prev_utf8(text, first);
            if (!word_byte(static_cast<unsigned char>(text[before]))) break;
            first = before;
        }
        while (last < text.size() && word_byte(static_cast<unsigned char>(text[last])))
            last = next_utf8(text, last);
    }
    return {first, last};
}
float field_x(Canvas& canvas, const Node& node, std::size_t line, std::size_t offset, int edge,
               bool* rtl) {
    const auto& map = node.line_maps[line];
    if (rtl) *rtl = map.rtl;
    if (map.spans.empty()) return prefix_w(canvas, node, line, offset);
    const auto width = node.line_widths[line];
    const auto end = field_len(node, line);
    unsigned level = 256;
    float x = 0;
    if (!edge && (!offset || offset == end)) {
        level = map.rtl;
        x = (map.rtl != (offset == end)) ? width : 0;
    }
    for (const auto& span : map.spans) {
        if (offset < span.first || offset > span.last) continue;
        if ((edge == 1 && offset == span.first) || (edge == -1 && offset == span.last)) {
            if (rtl) *rtl = span.level & 1;
            return edge == 1 ? span.head : span.tail;
        }
        if (span.level >= level) continue;
        level = span.level;
        if (rtl) *rtl = level & 1;
        x = offset == span.last ? span.tail : span.head;
    }
    return x;
}

std::pair<std::size_t, float> field_pos(Canvas& canvas, const Node& node, std::size_t index,
                                       int edge = 0, bool* rtl = nullptr) {
    index = utf8_boundary(node.text, index);
    for (std::size_t line = 0; line < node.lines.size(); ++line) {
        const std::size_t start = node.line_starts[line];
        const std::size_t end = start + field_len(node, line);
        if ((index <= end && !(edge != -1 && index == end && soft_end(node, line))) ||
            line + 1 == node.lines.size()) {
            const auto offset = std::clamp(index, start, end) - start;
            float x = field_left(node, line) + field_x(canvas, node, line, offset, edge, rtl);
            if (!node.text_options.single_line)
                x = std::clamp(x, 0.f, std::max(0.f, node.box.w - 2 * node.mod.pad_x - 1.5f));
            return {line, x};
        }
    }
    return {0, 0};
}

template<class Draw>
void field_range(Canvas& canvas, const Node& node, std::size_t low, std::size_t high, Draw draw) {
    if (low >= high) return;
    for (std::size_t line = 0; line < node.lines.size(); ++line) {
        const auto start = node.line_starts[line];
        const auto end = start + field_len(node, line);
        const auto from = std::max(low, start), to = std::min(high, end);
        if (from >= to) continue;
        const float origin = node.box.x + node.mod.pad_x - node.text_shift_x + field_left(node, line);
        const auto& spans = node.line_maps[line].spans;
        if (spans.empty()) {
            const float left = prefix_w(canvas, node, line, from - start);
            const float right = prefix_w(canvas, node, line, to - start);
            draw(line, origin + left, right - left);
            continue;
        }
        float left = 0, right = 0;
        for (const auto& span : spans) {
            if (span.first + start >= to || span.last + start <= from) continue;
            const auto a = std::min(span.head, span.tail);
            const auto z = std::max(span.head, span.tail);
            if (z <= a) continue;
            if (right <= left || a > right + .001f) {
                if (right > left) draw(line, origin + left, right - left);
                left = a;
                right = z;
            } else right = std::max(right, z);
        }
        if (right > left) draw(line, origin + left, right - left);
    }
}

std::size_t field_step(Canvas& canvas, const Node& node, std::size_t index, bool left) {
    if (node.lines.empty()) return index;
    const auto [line, x] = field_pos(canvas, node, index);
    const auto& map = node.line_maps[line];
    const auto start = node.line_starts[line];
    if (!map.spans.empty()) {
        struct Stop { std::size_t at; float x; unsigned level; };
        const float width = node.line_widths[line];
        const auto end = field_len(node, line);
        std::vector<Stop> stops{{0, map.rtl ? width : 0.f, map.rtl},
                                {end, map.rtl ? 0.f : width, map.rtl}};
        stops.reserve(map.spans.size() * 2 + 2);
        for (const auto& span : map.spans) {
            stops.push_back({span.first, span.head, span.level});
            stops.push_back({span.last, span.tail, span.level});
        }
        std::stable_sort(stops.begin(), stops.end(), [](const Stop& a, const Stop& b) {
            return a.at < b.at || (a.at == b.at && a.level < b.level);
        });
        stops.erase(std::unique(stops.begin(), stops.end(), [](const Stop& a, const Stop& b) {
            return a.at == b.at;
        }), stops.end());
        std::sort(stops.begin(), stops.end(), [&](const Stop& a, const Stop& b) {
            return a.x < b.x || (a.x == b.x && (map.rtl ? a.at > b.at : a.at < b.at));
        });
        const float local = x - field_left(node, line);
        const auto hit = std::find_if(stops.begin(), stops.end(),
            [&](const Stop& stop) { return start + stop.at == index; });
        if (hit != stops.end()) {
            if (left && hit != stops.begin()) return start + std::prev(hit)->at;
            if (!left && std::next(hit) != stops.end()) return start + std::next(hit)->at;
        } else if (left) {
            for (auto at = stops.rbegin(); at != stops.rend(); ++at)
                if (at->x <= local) return start + at->at;
        } else {
            for (const auto& stop : stops)
                if (stop.x >= local) return start + stop.at;
        }
    }
    const bool prev = left != (node.line_dirs[line] == TextDir::Rtl);
    return prev ? detail::glyph_prev(node.text, index) : detail::glyph_end(node.text, index);
}
bool column(const Node& node) {
    return node.kind == Kind::Column || node.kind == Kind::Card || node.kind == Kind::LazyColumn ||
           node.kind == Kind::LazyGrid;
}
bool row(const Node& node) {
    return node.kind == Kind::Row || node.kind == Kind::Button ||
           node.kind == Kind::TabRow || node.kind == Kind::NavRow || node.kind == Kind::LazyRow;
}
bool target(const Node& node) {
    const auto& gestures = node.mod.gesture;
    return node.enabled && node.mod.click_on && (node.mod.hit_block || node.mod.click ||
        gestures.tap || gestures.hold || gestures.twice || gestures.drag || gestures.pan || gestures.zoom ||
        gestures.press || gestures.track || gestures.transform || gestures.press_at ||
        (node.kind == Kind::Overlay && node.place != LayerPlace::Snack) ||
        node.kind == Kind::Button || node.kind == Kind::Switch ||
        node.kind == Kind::Checkbox || node.kind == Kind::Radio || node.kind == Kind::Slider ||
        node.kind == Kind::IconBtn || node.kind == Kind::NavItem || node.kind == Kind::TextField);
}
Rect face(const Node& node) {
    if (node.kind == Kind::Button || node.mod.visual_w >= 0 || node.mod.visual_h >= 0) {
        float width = std::min(node.mod.visual_w >= 0 ? node.mod.visual_w : node.box.w, node.box.w);
        float height = std::min(node.mod.visual_h >= 0 ? node.mod.visual_h :
                                (node.kind == Kind::Button ? 40.f : node.box.h), node.box.h);
        return {node.box.x + (node.box.w - width) / 2 + node.mod.visual_x,
                node.box.y + (node.box.h - height) / 2 + node.mod.visual_y, width, height};
    }
    return node.box;
}
struct Sample { double time; float y, raw = 0; };
struct Fx {
    Vec2 origin;
    double down = -1, released = -1;
    bool pressed = false, ready = false, pend_down = false, pend_up = false, canceled = false;
    bool check_on = false, check_set = false;
    float goal = 0, press_goal = 0;
    float slide_raw = 0, slide_draw = -1;
    double slide_at = -1, check_off = -1, tick = -1;
    double ind_at = -1, style_at = -1;
    bool styled = false;
    std::uint32_t style = 0;
    std::array<Color, 3> style_from, style_draw;
    std::vector<Sample> slide_pts;
    detail::ArcProg arc;
    Spring spring{0, 1400, .9};
    Spring press{0, 1400, .9};
    Spring check{0, 700, .9};
    Spring tab_pos{0, 700, 1}, tab_size{24, 700, 1};
    bool tab_set = false;
    bool field_on = false;
    TextFade float_fx, focus_fx;
    VisibilityValue menu_fx{0, 0, 0};
    std::string tab_id;
    ImageBitmap particles;
    Rect particle_box;
};
struct Fling {
    std::string id;
    double started = -1, duration = 0;
    double from = 0, distance = 0, speed = 0;
    double last = 0;
};
struct Snack {
    double started = 0, deadline = -1;
    bool expired = false;
};
std::pair<double, double> fling_curve(double time) {
    time = std::max(0., std::min(1., time));
    double u = time;
    // AOSP's (.175,.5,.35,1) spline reduces to these two cubics. Solving
    // in double precision also gives continuous velocity near the tail.
    for (int i = 0; i < 8; ++i)
        u -= (u * (.525 + .475 * u * u) - time) / (.525 + 1.425 * u * u);
    return {u * (1.5 - .5 * u * u), (1.5 - 1.5 * u * u) / (.525 + 1.425 * u * u)};
}
}

namespace detail {
double frameTime() { return context().now; }
std::weak_ptr<Signal> compositionSignal() { return context().signal; }
namespace {
// Set while list position observers are invalidated.
thread_local bool scroll_cause = false;
}
// Marks a composition dirty. Only list scrolling keeps its rows reusable.
// A row's signal passes every mark to the composition that holds the row.
void mark_dirty(Signal& signal, bool scroll = false) noexcept {
    signal.dirty = true;
    if (!scroll) signal.only_scroll = false;
    if (auto up = signal.parent.lock()) {
        up->dirty = true;
        if (!scroll) up->only_scroll = false;
        up->wake.notify();
    }
}
void list_notify(const StateObservers& observers) noexcept {
    scroll_cause = true;
    observers.invalidate();
    scroll_cause = false;
}
std::weak_ptr<Signal> currentSignal() noexcept {
    if (auto live = read_override.lock()) return live;
    return current ? std::weak_ptr<Signal>(current->signal) : std::weak_ptr<Signal>{};
}
std::shared_ptr<Signal> makeObservationSignal() { return std::make_shared<Signal>(); }
TaskSignal signalWake(const std::shared_ptr<Signal>& signal) {
    return signal ? signal->wake : TaskSignal{};
}
void captureStateReads(const std::weak_ptr<Signal>& signal,
                       const std::function<void()>& action) {
    auto previous = read_override;
    read_override = signal;
    try { if (action) action(); } catch (...) { read_override = previous; throw; }
    read_override = previous;
}
void invalidateSignal(const std::weak_ptr<Signal>& signal) noexcept {
    auto live = signal.lock();
    if (!live) return;
    if (motion_note) {
        char where[48];
        std::snprintf(where, sizeof where, "set %p %p", __builtin_return_address(0), __builtin_return_address(1));
        motion_note(where);
    }
    mark_dirty(*live, scroll_cause);
    live->wake.notify();
}
std::pair<std::shared_ptr<Slot>, std::weak_ptr<Signal>> remember_slot(
    const std::string& key, std::type_index type,
    const std::function<std::shared_ptr<Slot>()>& create) {
    if (key.empty()) throw std::invalid_argument("empty state key");
    auto& build = context();
    // Bubbles look up dozens of slots each frame; reuse one buffer for their ids.
    thread_local std::string id;
    id.clear();
    id.append(build.node->id).append("/").append(build.scope).append("s");
    id.append(std::to_string(key.size())).append(":").append(key);
    auto found = build.slots->find(id);
    if (found == build.slots->end()) {
        std::string fresh = id;
        auto made = create();
        found = build.slots->emplace(std::move(fresh), std::move(made)).first;
    }
    auto& slot = *found->second;
    if (slot.pass == build.pass) throw std::logic_error("duplicate remember key: " + key);
    slot.pass = build.pass;
    if (slot.type() != type) throw std::logic_error("remember type changed: " + key);
    return {found->second, build.signal};
}
std::pair<std::shared_ptr<Slot>, std::weak_ptr<Signal>> remember_positional(
    std::type_index type, const std::function<std::shared_ptr<Slot>()>& create) {
    auto& build = context();
    const auto path = build.node->id + "/" + build.scope + "p";
    const auto id = path + std::to_string(build.ordinals[path]++);
    auto found = build.slots->find(id);
    if (found == build.slots->end()) found = build.slots->emplace(id, create()).first;
    if (found->second->pass == build.pass) throw std::logic_error("duplicate positional state");
    found->second->pass = build.pass;
    if (found->second->type() != type) throw std::logic_error("positional remember type changed");
    return {found->second, build.signal};
}
Slot* local_value(const void* token, std::type_index type) {
    auto& values = context().locals;
    auto found = std::find_if(values.rbegin(), values.rend(),
        [=](const auto& item) { return item.first == token; });
    if (found == values.rend()) return nullptr;
    if (found->second->type() != type) throw std::logic_error("composition local type changed");
    return found->second.get();
}
std::size_t local_mark() { return context().locals.size(); }
void local_provide(const void* token, std::shared_ptr<Slot> value) {
    if (!token || !value) throw std::invalid_argument("invalid composition local");
    context().locals.emplace_back(token, std::move(value));
}
void local_restore(std::size_t mark) {
    auto& values = context().locals;
    if (mark > values.size()) throw std::logic_error("invalid composition local scope");
    values.resize(mark);
}
void side_effect(Action action) {
    if (action) context().side_effects.push_back(std::move(action));
}
void disposable_effect(std::string key, Action enter, Action leave) {
    if (key.empty()) throw std::invalid_argument("empty disposable effect key");
    if (!enter && !leave) throw std::invalid_argument("empty disposable effect");
    auto& build = context();
    const auto path = build.node->id + "/" + build.scope + "d";
    const auto id = path + std::to_string(build.ordinals[path]++);
    build.effects.push_back({id, std::move(key), std::move(enter), std::move(leave)});
}
void back_handler(bool enabled, Action action) {
    auto& build = context();
    if (build.input) build.back_handlers.push_back({enabled, std::move(action)});
}
void launched_effect(std::string key, Task task,
                     TaskCallback on_cancel, TaskErrorCallback on_error) {
    if (key.empty()) throw std::invalid_argument("empty launched effect key");
    if (!task) throw std::invalid_argument("empty launched effect task");
    auto& build = context();
    const auto path = build.node->id + "/" + build.scope + "l";
    const auto id = path + std::to_string(build.ordinals[path]++);
    build.tasks.push_back({id, std::move(key), std::move(task),
                           std::move(on_cancel), std::move(on_error)});
}
CoroutineScope coroutine_group(const std::string& key) {
    auto& build = context();
    if (!build.task_clock) throw std::logic_error("coroutine scope requires an engine task clock");
    std::string slot_key = key;
    std::string id;
    if (slot_key.empty()) {
        const auto path = build.node->id + "/" + build.scope + "scope";
        id = path + std::to_string(build.ordinals[path]++);
        slot_key = "task_scope:" + id;
    } else {
        id = build.node->id + "/" + build.scope + "s" + token("task_scope:" + key);
        slot_key = "task_scope:" + key;
    }
    auto slot = remember_slot(slot_key, typeid(CoroutineScope), [&] {
        return std::make_shared<Cell<CoroutineScope>>(build.task_clock->scope(false));
    });
    auto cell = std::static_pointer_cast<Cell<CoroutineScope>>(slot.first);
    if (build.task_clock->isDisposed(cell->value))
        cell->value = build.task_clock->scope(false);
    auto scope = cell->value;
    build.task_groups.emplace_back(std::move(id), scope);
    return scope;
}
}

ScrollState rememberScrollState(const std::string& key, float initial) {
    if (key.empty()) throw std::invalid_argument("empty scroll state key");
    valid(initial, "initial scroll position");
    auto slot = detail::remember_slot("scroll:" + key, typeid(detail::ScrollData), [=] {
        detail::ScrollData value;
        value.value = initial;
        value.signal = detail::currentSignal();
        return std::make_shared<detail::Cell<detail::ScrollData>>(std::move(value));
    });
    auto cell = std::static_pointer_cast<detail::Cell<detail::ScrollData>>(slot.first);
    return ScrollState(std::shared_ptr<detail::ScrollData>(cell, &cell->value));
}
float ScrollState::value() const {
    if (!data) return 0;
    data->value_observers.observe();
    if (current) data->observe_value = true;
    return data->request.value_or(data->value);
}
float ScrollState::maxValue() const {
    if (!data) return 0;
    data->maximum_observers.observe();
    if (current) data->observe_maximum = true;
    return data->maximum;
}
float ScrollState::scrollBy(float delta) const {
    if (!data || !std::isfinite(delta)) return 0;
    const float before = data->request.value_or(data->value);
    const float after = clamp(before + delta, 0, data->maximum);
    if (after != before) {
        data->request = after;
        detail::invalidateSignal(data->signal);
    }
    return after - before;
}
bool TopAppBarScrollBehavior::scrolled() const {
    if (!state.data) return false;
    state.data->scrolled_observers.observe();
    if (current) state.data->observe_scrolled = true;
    return state.data->value > .5f;
}
TopAppBarScrollBehavior TopAppBarDefaults::pinnedScrollBehavior(const ScrollState& state, bool animate) {
    return {state, animate};
}

void key(const std::string& value, const Content& content) {
    auto& build = context();
    std::string previous = build.scope;
    build.scope += "g" + token(value) + "/";
    try { if (content) content(); }
    catch (...) { build.scope = std::move(previous); throw; }
    build.scope = std::move(previous);
}
const Scheme& colorScheme() {
    auto& build = context();
    return (*build.palettes)[build.palette];
}
Size windowSize() { return context().window; }
Size fullSize() { return context().full_window; }
float density() { return context().density; }
float fontScale() { return context().font_scale; }
float status_h() { return context().safe_top; }
Size textSize(const std::string& text, float size, FontWeight weight, FontFamily family) {
    valid(size, "font size");
    auto& build = context();
    return build.canvas->measureFace(text, size * build.font_scale, weight, family);
}
Size spanSize(const std::string& text, float size, FontWeight weight, FontFamily family,
              const std::vector<FontSpan>& spans) {
    if (spans.empty()) return textSize(text, size, weight, family);
    valid(size, "font size");
    auto& build = context();
    return build.canvas->shapeRun(text, size * build.font_scale, weight, family, TextDir::Auto, spans).size;
}
float textLine(float size, FontWeight weight, FontFamily family) {
    valid(size, "font size");
    auto& build = context();
    return build.canvas->textLine(size * build.font_scale, weight, family);
}
namespace {
template<class T> struct Tween {
    T from, goal, value;
    float duration;
    double started;
    Easing easing;
};
float apply_easing(Easing kind, float time) {
    switch (kind) {
        case Easing::Linear: return time;
        case Easing::Standard: return easing::standard(time);
        case Easing::Decelerate: return easing::decel(time);
        case Easing::Accelerate: return easing::accel(time);
        case Easing::Legacy: return easing::legacy(time);
        case Easing::Emphasized: return easing::emph(time);
        case Easing::OutSlow: return Bezier(0, 0, .2f, 1)(time);
        case Easing::QuinticOut: return 1.f - std::pow(1.f - time, 5.f);
        case Easing::Ease: return Bezier(.25f, .1f, .25f, 1.f)(time);
        case Easing::QuintOut: return Bezier(.23f, 1.f, .32f, 1.f)(time);
        case Easing::EaseOut: return Bezier(0, 0, .58f, 1)(time);
        case Easing::SineInOut: return .5f - .5f * std::cos(3.141592654f * time);
        case Easing::Overshoot: {
            const float rest = time - 1;
            return 1 + rest * rest * (2.5f * rest + 1.5f);
        }
    }
    throw std::invalid_argument("invalid tween easing");
}
float interpolate(float a, float b, float t) { return a + (b - a) * t; }
float visibility_value(VisibilityValue& value, double now) {
    const float part = value.duration <= 0 ? 1.f :
        clamp(static_cast<float>((now - value.started) / value.duration), 0, 1);
    value.value = part >= 1 ? value.goal :
        interpolate(value.from, value.goal, apply_easing(value.easing, part));
    return value.value;
}
constexpr std::array<float, 4> visibility_neutral{{1, 1, 0, 1}};
void set_visibility(VisibilityValue& value, float from, float goal, TweenSpec spec, double now) {
    value.from = from; value.goal = goal; value.value = from;
    value.duration = spec.duration_seconds; value.started = now; value.easing = spec.easing;
}
void settle_visibility(VisibilityValue& value, float target, double now) {
    value.from = value.goal = value.value = target;
    value.duration = 0; value.started = now;
}
float channel_target(const std::optional<VisibilityChannel>& channel, std::size_t index) {
    return channel ? channel->to : visibility_neutral[index];
}
void apply_visibility(VisibilityMotion& motion, bool visible,
                      const VisibilityTransition& enter, const VisibilityTransition& exit,
                      double now, bool snap) {
    const std::array<const std::optional<VisibilityChannel>*, 4> in{{
        &enter.alpha, &enter.height, &enter.slide_y, &enter.scale}};
    const std::array<const std::optional<VisibilityChannel>*, 4> out{{
        &exit.alpha, &exit.height, &exit.slide_y, &exit.scale}};
    const auto& transition = visible ? in : out;
    if (!motion.initialized) {
        motion.initialized = true;
        motion.target = visible;
        for (std::size_t i = 0; i < motion.channel.size(); ++i) {
            const auto& spec = *transition[i];
            if (visible && spec && !snap)
                set_visibility(motion.channel[i], spec->from, spec->to, spec->spec, now);
            else
                settle_visibility(motion.channel[i], channel_target(spec, i), now);
        }
    } else {
        bool was_running = false;
        for (auto& value : motion.channel) {
            visibility_value(value, now);
            was_running |= value.value != value.goal;
        }
        if (motion.target != visible || snap) {
            const bool reveal_from_start = visible && !motion.target && !was_running;
            motion.target = visible;
            for (std::size_t i = 0; i < motion.channel.size(); ++i) {
                const auto& spec = *transition[i];
                const float goal = channel_target(spec, i);
                if (spec && !snap)
                    set_visibility(motion.channel[i], reveal_from_start ? spec->from : motion.channel[i].value, goal,
                                   spec->spec, now);
                else
                    settle_visibility(motion.channel[i], goal, now);
            }
        }
    }
}
bool advance_visibility(VisibilityMotion& motion, double now) {
    bool running = false;
    for (auto& value : motion.channel) {
        visibility_value(value, now);
        running |= value.value != value.goal;
    }
    return running;
}
void place_vis(Node& node, const VisibilityMotion& motion) {
    node.visibility_alpha = clamp(motion.channel[0].value, 0, 1);
    node.visibility_height = clamp(motion.channel[1].value, 0, 1);
    node.visibility_slide = motion.channel[2].value;
    node.visibility_scale = std::max(0.f, motion.channel[3].value);
}
Color interpolate(Color a, Color b, float t) { return mix(a, b, t); }
Scheme interpolate(const Scheme& a, const Scheme& b, float t) {
    return {mix(a.primary, b.primary, t), mix(a.onPrimary, b.onPrimary, t),
            mix(a.primaryContainer, b.primaryContainer, t), mix(a.onPrimaryContainer, b.onPrimaryContainer, t),
            mix(a.secondary, b.secondary, t), mix(a.secondaryContainer, b.secondaryContainer, t),
            mix(a.onSecondaryContainer, b.onSecondaryContainer, t), mix(a.surface, b.surface, t),
            mix(a.surfaceContainer, b.surfaceContainer, t), mix(a.surfaceVariant, b.surfaceVariant, t),
            mix(a.onSurface, b.onSurface, t), mix(a.onSurfaceVariant, b.onSurfaceVariant, t),
            mix(a.outline, b.outline, t), mix(a.error, b.error, t), mix(a.onError, b.onError, t),
            mix(a.onSecondary, b.onSecondary, t), mix(a.tertiary, b.tertiary, t),
            mix(a.onTertiary, b.onTertiary, t), mix(a.tertiaryContainer, b.tertiaryContainer, t),
            mix(a.onTertiaryContainer, b.onTertiaryContainer, t), mix(a.errorContainer, b.errorContainer, t),
            mix(a.onErrorContainer, b.onErrorContainer, t), mix(a.outlineVariant, b.outlineVariant, t),
            mix(a.inverseSurface, b.inverseSurface, t), mix(a.inverseOnSurface, b.inverseOnSurface, t),
            mix(a.surfaceTint, b.surfaceTint, t), mix(a.surfaceContainerLowest, b.surfaceContainerLowest, t),
            mix(a.surfaceContainerLow, b.surfaceContainerLow, t), mix(a.surfaceContainerHigh, b.surfaceContainerHigh, t),
            mix(a.surfaceContainerHighest, b.surfaceContainerHighest, t), mix(a.background, b.background, t),
            mix(a.onBackground, b.onBackground, t), mix(a.surfaceDim, b.surfaceDim, t),
            mix(a.surfaceBright, b.surfaceBright, t), mix(a.scrim, b.scrim, t),
            mix(a.inversePrimary, b.inversePrimary, t)};
}
bool equal(float a, float b) { return a == b; }
bool equal(Color a, Color b) { return a.r == b.r && a.g == b.g && a.b == b.b && a.a == b.a; }
bool equal(const Scheme& a, const Scheme& b) {
    return equal(a.primary, b.primary) && equal(a.onPrimary, b.onPrimary)
        && equal(a.primaryContainer, b.primaryContainer) && equal(a.onPrimaryContainer, b.onPrimaryContainer)
        && equal(a.secondary, b.secondary) && equal(a.secondaryContainer, b.secondaryContainer)
        && equal(a.onSecondaryContainer, b.onSecondaryContainer) && equal(a.surface, b.surface)
        && equal(a.surfaceContainer, b.surfaceContainer) && equal(a.surfaceVariant, b.surfaceVariant)
        && equal(a.onSurface, b.onSurface) && equal(a.onSurfaceVariant, b.onSurfaceVariant)
        && equal(a.outline, b.outline) && equal(a.error, b.error) && equal(a.onError, b.onError)
        && equal(a.onSecondary, b.onSecondary) && equal(a.tertiary, b.tertiary)
        && equal(a.onTertiary, b.onTertiary) && equal(a.tertiaryContainer, b.tertiaryContainer)
        && equal(a.onTertiaryContainer, b.onTertiaryContainer) && equal(a.errorContainer, b.errorContainer)
        && equal(a.onErrorContainer, b.onErrorContainer) && equal(a.outlineVariant, b.outlineVariant)
        && equal(a.inverseSurface, b.inverseSurface) && equal(a.inverseOnSurface, b.inverseOnSurface)
        && equal(a.surfaceTint, b.surfaceTint) && equal(a.surfaceContainerLowest, b.surfaceContainerLowest)
        && equal(a.surfaceContainerLow, b.surfaceContainerLow) && equal(a.surfaceContainerHigh, b.surfaceContainerHigh)
        && equal(a.surfaceContainerHighest, b.surfaceContainerHighest) && equal(a.background, b.background)
        && equal(a.onBackground, b.onBackground) && equal(a.surfaceDim, b.surfaceDim)
        && equal(a.surfaceBright, b.surfaceBright) && equal(a.scrim, b.scrim)
        && equal(a.inversePrimary, b.inversePrimary);
}
template<class T> T animate(T target, const std::string& key, float duration, const char* kind,
                            Easing curve = Easing::Standard) {
    valid(duration, "animation duration");
    if (key.empty()) throw std::invalid_argument("empty animation key");
    auto& build = context();
    auto slot = detail::remember_slot(std::string(kind) + key, typeid(Tween<T>), [&] {
        return std::make_shared<detail::Cell<Tween<T>>>(
            Tween<T>{target, target, target, duration, build.now, curve});
    });
    auto& tween = std::static_pointer_cast<detail::Cell<Tween<T>>>(slot.first)->value;
    bool changed = !equal(target, tween.goal) || duration != tween.duration || curve != tween.easing;
    if (!changed || !std::is_same<T, Scheme>::value) {
        float time = tween.duration == 0 ? 1 : clamp(static_cast<float>((build.now - tween.started) / tween.duration), 0, 1);
        tween.value = time == 1 ? tween.goal : interpolate(tween.from, tween.goal, apply_easing(tween.easing, time));
    }
    if (changed) {
        tween.from = tween.value; tween.goal = target;
        tween.started = build.now; tween.duration = duration; tween.easing = curve;
    }
    if (build.snap || duration == 0) {
        tween.from = tween.goal = tween.value = target;
        tween.started = build.now - tween.duration;
    }
    if (!equal(tween.value, target)) {
        build.signal->recompose_on_frame = true;
        if (motion_note) motion_note(key);
    }
    return tween.value;
}
}
void MaterialTheme(const Scheme& target, const Content& content, float duration) {
    auto& build = context();
    auto ordinal = build.ordinals[build.node->id + "/" + build.scope + "theme"]++;
    key("MaterialTheme_" + std::to_string(ordinal), [&] {
        auto colors = animate(target, "scheme", duration, "theme:");
        auto& build = context();
        auto previous = build.palette;
        build.palette = build.palettes->size();
        build.palettes->push_back(colors);
        if (!build.root_theme) {
            build.root_palette = build.palette;
            build.root_theme = true;
        }
        try { if (content) content(); }
        catch (...) { build.palette = previous; throw; }
        build.palette = previous;
    });
}
float animateFloatAsState(float target, const std::string& key, float duration) {
    if (!std::isfinite(target)) throw std::invalid_argument("animation target");
    return animate(target, key, duration, "float:");
}
float animateFloatAsState(float target, const std::string& key, TweenSpec spec) {
    if (!std::isfinite(target)) throw std::invalid_argument("animation target");
    (void)apply_easing(spec.easing, 0);
    return animate(target, key, spec.duration_seconds, "float:", spec.easing);
}
DrawFloat draw_tween(float target, const std::string& key, TweenSpec spec) {
    if (!std::isfinite(target) || key.empty()) throw std::invalid_argument("invalid draw tween");
    valid(spec.duration_seconds, "animation duration");
    (void)apply_easing(spec.easing, 0);
    auto& build = context();
    const auto id = "draw:" + key;
    auto slot = detail::remember_slot(id, typeid(VisibilityValue), [&] {
        return std::make_shared<detail::Cell<VisibilityValue>>(
            VisibilityValue{target, target, target, spec.duration_seconds, build.now, spec.easing});
    });
    auto cell = std::static_pointer_cast<detail::Cell<VisibilityValue>>(slot.first);
    auto& value = cell->value;
    visibility_value(value, build.now);
    if (build.snap || spec.duration_seconds == 0) settle_visibility(value, target, build.now);
    else if (target != value.goal || spec.duration_seconds != value.duration || spec.easing != value.easing)
        set_visibility(value, value.value, target, spec, build.now);
    if (value.value == target) return {target, {}};

    m3::key(id, [&] {
        LaunchedEffect(id, [cell, signal = slot.second](const TaskContext& tick) {
            auto& value = cell->value;
            if (visibility_value(value, tick.now) != value.goal) return TaskStep::nextFrame();
            // The settled draw can participate in navigation-layer caching again.
            detail::invalidateSignal(signal);
            return TaskStep::done();
        });
    });
    return {target, std::shared_ptr<const float>(cell, &value.value)};
}
float animateDpAsState(float target, const std::string& key, TweenSpec spec) {
    return animateFloatAsState(target, key, spec);
}
float animateFloatAsState(float target, const std::string& key, SpringSpec spec) {
    if (!std::isfinite(target)) throw std::invalid_argument("animation target");
    if (key.empty()) throw std::invalid_argument("empty animation key");
    struct Motion {
        Spring spring;
        SpringSpec spec;
        float goal;
        double previous;
        bool running = false;
    };
    auto& build = context();
    auto slot = detail::remember_slot("spring:" + key, typeid(Motion), [&] {
        return std::make_shared<detail::Cell<Motion>>(Motion{Spring(target, spec.stiffness, spec.damping), spec, target, build.now});
    });
    auto& motion = std::static_pointer_cast<detail::Cell<Motion>>(slot.first)->value;
    if (spec.stiffness != motion.spec.stiffness || spec.damping != motion.spec.damping) {
        motion.spring = Spring(motion.spring.value(), spec.stiffness, spec.damping);
        motion.spring.target(target);
        motion.spec = spec;
    }
    double dt = motion.running ? std::max(0., build.now - motion.previous) : 0;
    motion.previous = build.now;
    if (motion.goal != target) {
        motion.goal = target;
        motion.spring.target(target);
    }
    if (build.snap) motion.spring.snap(target);
    motion.running = motion.spring.advance(dt);
    if (motion.running) {
        build.signal->recompose_on_frame = true;
        if (motion_note) motion_note("spring:" + key);
    }
    return static_cast<float>(motion.spring.value());
}
Color animateColorAsState(Color target, const std::string& key, float duration) {
    if (!std::isfinite(target.r) || !std::isfinite(target.g) || !std::isfinite(target.b) || !std::isfinite(target.a))
        throw std::invalid_argument("animation color");
    return animate(target, key, duration, "color:");
}
Color animateColorAsState(Color target, const std::string& key, TweenSpec spec) {
    if (!std::isfinite(target.r) || !std::isfinite(target.g) ||
        !std::isfinite(target.b) || !std::isfinite(target.a))
        throw std::invalid_argument("animation color");
    (void)apply_easing(spec.easing, 0);
    return animate(target, key, spec.duration_seconds, "color:", spec.easing);
}
void Column(const Modifier& modifier, const Content& content, float gap) {
    container(Kind::Column, modifier, content, gap);
}
void Column(const Modifier& modifier, const Content& content, float gap,
            Arrangement arrangement, Alignment alignment) {
    auto& node = container(Kind::Column, modifier, content, gap);
    node.gap += arrangement.spacing;
    node.arrangement = arrangement;
    node.alignment = alignment;
    node.explicit_alignment = true;
}
void Column(const Modifier& modifier, const Content& content, Arrangement arrangement,
            Alignment alignment) {
    Column(modifier, content, 0, arrangement, alignment);
}
void Row(const Modifier& modifier, const Content& content, float gap) {
    container(Kind::Row, modifier, content, gap);
}
void Row(const Modifier& modifier, const Content& content, float gap,
         Arrangement arrangement, Alignment alignment) {
    auto& node = container(Kind::Row, modifier, content, gap);
    node.gap += arrangement.spacing;
    node.arrangement = arrangement;
    node.alignment = alignment;
    node.explicit_alignment = true;
}
void Row(const Modifier& modifier, const Content& content, Arrangement arrangement,
         Alignment alignment) {
    Row(modifier, content, 0, arrangement, alignment);
}
void Box(const Modifier& modifier, const Content& content) {
    container(Kind::Box, modifier, content);
}
void Box(const Modifier& modifier, const Content& content, Alignment alignment) {
    auto& node = container(Kind::Box, modifier, content);
    node.alignment = alignment;
    node.explicit_alignment = true;
}
void ClipBox(const Modifier& modifier, const Content& content) {
    container(Kind::Box, modifier.clip(), content).clip_ink = true;
}
void FadeEdges(const Modifier& modifier, EdgeMask mask, const Content& content) {
    auto& node = container(Kind::Box, modifier.clip(), content);
    node.edge_mask = mask;
}
void TurnLayer(const Modifier& modifier, TurnAnim turn, const Content& content) {
    auto& node = container(Kind::Box, modifier, content);
    node.turn = std::move(turn);
}
void ScatterLayer(const Modifier& modifier, std::function<float(double)> age, const Content& content) {
    container(Kind::Box, modifier, content).scatter = std::move(age);
}
void PerspectivePage(float position, const Modifier& modifier, const Content& content) {
    auto& node = container(Kind::Box, modifier.fillMaxSize(), content);
    node.page_position = position;
}
void EdgeList(const Modifier& modifier, const Content& list,
              const Content& top, const Content& bottom, bool under_end, float over_top,
              std::function<void(Canvas&, Rect, float)> backdrop, const Content& end_actions) {
    valid(over_top, "edge list overlap");
    auto& node = container(Kind::EdgeList, modifier.fillMaxSize().clip(), [&] {
        Box(Modifier{}.fillMaxSize().key("list"), [&] {
            context().node->edge_body = true;
            if (list) list();
        });
        Box(Modifier{}.fillMaxWidth().key("top"), top);
        Box(Modifier{}.fillMaxWidth().key("bottom"), bottom);
        if (end_actions) Box(Modifier{}.fillMaxWidth().key("end_acts"), end_actions, Alignment::TopEnd);
    });
    node.checked = under_end;
    node.value = over_top;
    node.draw = std::move(backdrop);
    node.draw_static = true;
}
void DockPane(const Modifier& modifier, const Content& panel, const Content& footer) {
    auto& node = container(Kind::Column, modifier, [&] {
        Box(Modifier{}.fillMaxWidth().clip().key("panel"), panel);
        Box(Modifier{}.fillMaxWidth().key("footer"), footer);
    });
    node.under_end = true;
}
void detail::movingBox(const Modifier& modifier, const Content& content, Alignment alignment,
                       std::function<LayerPlacement(double)> sample, bool prefetch, bool window) {
    auto& build = context();
    const auto placement = sample(build.now);
    auto layer = std::make_shared<MovingLayer>(MovingLayer{std::move(sample), placement, window, {}, {}});
    auto& node = add(Kind::Box, modifier.alpha(placement.alpha));
    nested(node, content, prefetch);
    node.alignment = alignment;
    node.explicit_alignment = true;
    node.moving_layer = layer;
    build.moving_layers->push_back(std::move(layer));
}
void Surface(const Modifier& modifier, const Content& content) { container(Kind::Surface, modifier, content); }
void Card(const Modifier& modifier, const Content& content) { container(Kind::Card, modifier, content); }
void AnimatedVisibility(bool visible, const Modifier& modifier, const Content& content,
                        VisibilityTransition enter, VisibilityTransition exit) {
    auto& node = add(Kind::Visibility, modifier);
    node.mod.input_on = node.mod.input_on && visible;
    const auto& height = visible ? enter.height : exit.height;
    node.vis_bottom = height && height->bottom;
    nested(node, [&] {
        auto& build = context();
        auto slot = detail::remember_slot("visibility", typeid(VisibilityMotion), [] {
            return std::make_shared<detail::Cell<VisibilityMotion>>(VisibilityMotion{});
        });
        auto state = std::static_pointer_cast<detail::Cell<VisibilityMotion>>(slot.first);
        auto& motion = state->value;
        apply_visibility(motion, visible, enter, exit, build.now, build.snap);
        const bool running = advance_visibility(motion, build.now);
        node.visibility_content = visible || running;
        place_vis(node, motion);
        if (running) {
            node.vis = std::move(state);
            build.vis_on = true;
        }
        if (node.visibility_content && content) content();
    });
}
void detail::list_layout(const Modifier& modifier, const Content& content) {
    container(Kind::List, modifier, content);
}
void ProvideTextStyle(TextStyle style, const Content& content) {
    valid(style.size, "text size"); valid(style.line_height, "text line height");
    if (style.size <= 0 || style.line_height <= 0) throw std::invalid_argument("text style must be positive");
    auto& build = context();
    auto previous = build.text_style; build.text_style = style;
    try { if (content) content(); }
    catch (...) { build.text_style = previous; throw; }
    build.text_style = previous;
}
void Text(const std::string& text, float size, const Modifier& modifier, Color color, FontWeight weight) {
    Text(text, TextOptions{}, size, modifier, color, weight);
}
void Text(const std::string& text, TextOptions options, float size,
          const Modifier& modifier, Color color, FontWeight weight) {
    auto style = context().text_style;
    bool styled = size == -1;
    if (styled) size = style.size;
    valid(size, "font size");
    if (size == 0) throw std::invalid_argument("font size must be positive");
    if (options.max_lines < 0 || options.align > TextAlign::End || options.overflow > TextOverflow::Visible)
        throw std::invalid_argument("invalid text layout options");
    valid(options.line_height, "text line height");
    auto& node = add(Kind::Text, modifier); node.text = text;
    node.font = size * context().font_scale; node.ink = color;
    node.weight = styled && weight == FontWeight::Normal ? style.weight : weight;
    node.family = options.family;
    node.text_h = styled || size == style.size ? style.line_height : line_h(size);
    if (options.line_height > 0) node.text_h = options.line_height;
    node.text_h *= context().font_scale;
    node.text_display = options;
}

void MarkedText(const std::string& text, TextOptions options, float size, const Modifier& mod, Color ink,
                FontWeight weight, std::shared_ptr<const TextMark> mark) {
    Text(text, options, size, mod, ink, weight);
    context().node->children.back().text_mark = std::move(mark);
}

void mark_spans(std::vector<Rect>& rects, const TextMap& map, std::size_t first, std::size_t last, Rect line) {
    const auto base = rects.size();
    for (const auto& span : map.spans) {
        if (span.first >= last || span.last <= first) continue;
        const auto left = line.x + std::min(span.head, span.tail);
        const auto right = line.x + std::max(span.head, span.tail);
        if (left >= right) continue;
        if (rects.size() > base && left <= rects.back().x + rects.back().w + .01f)
            rects.back().w = std::max(rects.back().w, right - rects.back().x);
        else rects.push_back({left, line.y, right - left, line.h});
    }
}

void mark_line(std::vector<Rect>& rects, Canvas& canvas, const std::string& text, std::size_t first,
               std::size_t last, Rect line, float size, FontWeight weight, FontFamily family, TextDir dir) {
    if (first >= last) return;
    const auto map = canvas.textMap(text, size, weight, family, dir);
    if (!map.spans.empty()) {
        mark_spans(rects, map, first, last, line);
        return;
    }
    const float left = canvas.measureFace(text.substr(0, first), size, weight, family, dir).w;
    const float right = canvas.measureFace(text.substr(0, last), size, weight, family, dir).w;
    if (left < right) rects.push_back({line.x + left, line.y, right - left, line.h});
}

void TrackBox(const std::function<void(Rect)>& track) {
    auto& node = *context().node;
    node.draw = [track](Canvas&, Rect box, float) { track(box); };
}
void Image(const ImageBitmap& bitmap, const Modifier& modifier, ContentScale content_scale, Color tint) {
    if (content_scale != ContentScale::Fit && content_scale != ContentScale::Crop &&
        content_scale != ContentScale::FillBounds)
        throw std::invalid_argument("invalid image content scale");
    if (!std::isfinite(tint.r) || !std::isfinite(tint.g) ||
        !std::isfinite(tint.b) || !std::isfinite(tint.a))
        throw std::invalid_argument("invalid image tint");
    auto& build = context();
    auto& node = add(Kind::Image, modifier);
    node.bitmap = bitmap;
    node.intrinsic = {bitmap.width() / build.density, bitmap.height() / build.density};
    node.content_scale = content_scale;
    node.image_tint = tint;
}
void CanvasDraw(const Modifier& modifier,
                const std::function<void(Canvas&, Rect, float)>& paint,
                const Content& content, DrawTime time) {
    auto& node = add(Kind::Box, modifier);
    node.draw = paint;
    node.draw_static = time == DrawTime::Content;
    if (content) nested(node, content);
}

void LayoutInk(const Modifier& modifier, const std::function<void(TextInk)>& sample,
               const Content& content) {
    auto& node = add(Kind::Box, modifier.input(false));
    node.ink_sample = sample;
    nested(node, content);
}
void StatusBg(const ImageBitmap& bitmap) { context().status_img = bitmap; }
void StatusTone() { context().node->status_on = true; }
static void build_field(const std::string& value, std::function<void(std::string)> on_value_change,
                        const Modifier& modifier, TextFieldOptions options, bool visible, float tail) {
    valid(options.font_size, "text field font size");
    valid(options.line_height, "text field line height");
    valid(options.padding_x, "text field horizontal padding");
    valid(options.padding_y, "text field vertical padding");
    valid(options.min_height, "text field minimum height");
    if (options.font_size == 0 || options.line_height == 0 ||
        options.min_lines < 1 || options.max_lines < 1 || options.max_lines < options.min_lines ||
        options.max_chars < 0)
        throw std::invalid_argument("invalid text field limits");
    if (options.keyboard_type == KeyboardType::Password) {
        options.single_line = true;
        options.marks.reset();
    }
    if (options.single_line) options.min_lines = options.max_lines = 1;
    auto mod = modifier;
    if (!mod.pad_set && (options.padding_x > 0 || options.padding_y > 0))
        mod = mod.padding(options.padding_x, options.padding_y);
    auto& node = add(Kind::TextField, mod);
    node.text = value;
    node.text_options = std::move(options);
    node.pass_show = visible;
    node.field_tail = tail;
    node.ink = node.text_options.color;
    node.font = node.text_options.font_size * context().font_scale;
    node.weight = node.text_options.weight;
    node.family = node.text_options.family;
    node.text_h = node.text_options.line_height * context().font_scale;
    node.text_change = std::move(on_value_change);
    node.enabled = node.text_options.enabled;
}

void BasicTextField(const std::string& value, std::function<void(std::string)> on_value_change,
                    const Modifier& modifier, TextFieldOptions options) {
    build_field(value, std::move(on_value_change), modifier, std::move(options), false, 0);
}

void pass_input(const std::string& value, std::function<void(std::string)> change,
                const Modifier& mod, TextFieldOptions options, bool visible, float tail) {
    valid(tail, "password control width");
    options.keyboard_type = KeyboardType::Password;
    build_field(value, std::move(change), mod, std::move(options), visible, tail);
}

TextInk fieldInk(Canvas& canvas, const std::string& value, float width, const TextFieldOptions& options) {
    Node node(Kind::TextField, {}, Modifier{}.padding(options.padding_x, options.padding_y), 0);
    node.text = value;
    node.text_options = options;
    node.font = options.font_size;
    node.weight = options.weight;
    node.family = options.family;
    node.text_h = options.line_height;
    wrap_field(canvas, node, std::max(0.f, width - 2 * options.padding_x));
    node.box = {0, 0, width, node.text_box.h + 2 * options.padding_y};
    TextInk result;
    result.size = node.font;
    result.view = node.box;
    for (std::size_t i = 0; i < node.lines.size(); ++i) {
        const float x = options.padding_x + field_left(node, i);
        const auto& row = node.field_rows[i];
        const float y = options.padding_y + row.top;
        const auto& line = node.lines[i];
        result.rows.push_back({x, y, node.line_widths[i], row.height});
        if (line.empty()) continue;
        const auto first = node.line_starts[i];
        auto fonts = cut_font(options, first, first + line.size());
        auto glyph = fonts.empty() ? canvas.boundsFace(line, row.font, node.weight, node.family, node.line_dirs[i]) :
            canvas.shapeRun(line, row.font, node.weight, node.family, node.line_dirs[i], fonts).ink;
        glyph.x += x;
        glyph.y += y + node.leading[i];
        result.box = unite(result.box, glyph);
        result.runs.push_back({{x, y + node.leading[i]}, line, {}, row.font, options.color,
                               node.weight, node.family, node.line_dirs[i], std::move(fonts), i, first});
    }
    return result;
}
void Icon(IconName name, float size, const Modifier& modifier, Color color) {
    valid(size, "icon size");
    auto& node = add(Kind::Icon, modifier); node.icon = name; node.font = size; node.ink = color;
}
void IconButton(IconName name, Action click, const Modifier& modifier, bool enabled) {
    auto& node = add(Kind::IconBtn, modifier);
    node.icon = name; node.click = std::move(click); node.enabled = enabled;
}
void TopAppBar(const Content& title, const Modifier& modifier,
               const Content& nav_icon, const Content& actions,
               const TopAppBarScrollBehavior& scroll_behavior) {
    Surface(modifier.height(64).fillMaxWidth().clip().hitBlock(), [&] {
        auto& build = context();
        auto colors = colorScheme();
        auto& node = *build.node;
        node.app_bar = true;
        node.value = scroll_behavior.scrolled() ? 1.f : 0.f;
        node.checked = scroll_behavior.animate;
        if (build.top_slot && !build.has_status) {
            node.status_on = true;
            build.status_fill = modifier.fill.a < 0 ?
                mix(colors.surface, colors.surfaceContainer, node.value) : modifier.fill;
            build.has_status = true;
        }
        Row(Modifier{}.fillMaxSize().padding(4, 0), [&] {
            if (nav_icon) Row(Modifier{}.height(64).key("nav_icon"), nav_icon);
            else Spacer(Modifier{}.width(8));
            Row(Modifier{}.weight(1).height(64).padding(4, 0).clip().key("title"), title);
            if (actions) Row(Modifier{}.height(64).clip().key("actions"), actions);
        });
    });
}
void Scaffold(const Modifier& modifier, const Content& top_bar,
              const Content& bottom_bar, const Content& content) {
    Column(modifier.fillMaxSize(), [&] {
        auto& build = context();
        bool previous = build.top_slot;
        build.top_slot = true;
        try { if (top_bar) top_bar(); }
        catch (...) { build.top_slot = previous; throw; }
        build.top_slot = previous;
        if (!build.has_status) { build.status_fill = colorScheme().surface; build.has_status = true; }
        auto host = build.snack_host;
        build.snack_host = build.node->id;
        try {
            Box(Modifier{}.fillMaxWidth().weight(1).clip().key("content"), content);
            if (bottom_bar) bottom_bar();
        } catch (...) { build.snack_host = std::move(host); throw; }
        build.snack_host = std::move(host);
    });
}
void NavigationBar(const Modifier& modifier, const Content& content) {
    Surface(modifier.height(80).fillMaxWidth().background(colorScheme().surfaceContainer), [&] {
        auto& node = add(Kind::NavRow, Modifier{}.fillMaxSize());
        nested(node, content);
        for (auto& item : node.children)
            if (item.kind == Kind::NavItem) item.shared_mark = true;
    });
}
void NavigationBarItem(bool selected, IconName name, const std::string& label, Action click,
                       const Modifier& modifier, bool enabled) {
    auto& node = add(Kind::NavItem, modifier);
    node.icon = name; node.text = label; node.click = std::move(click); node.checked = selected;
    node.enabled = enabled; node.font = 12 * context().font_scale; node.weight = FontWeight::Normal;
}
void TabRow(const Modifier& modifier, const Content& content) {
    auto mod = modifier.fillMaxWidth();
    auto& node = add(Kind::TabRow, mod);
    nested(node, content);
    float height = std::max(48.f, mod.req_h);
    for (const auto& child : node.children) height = std::max(height, child.mod.req_h);
    for (auto& child : node.children)
        if (child.kind == Kind::Tab) child.mod = child.mod.height(height);
    node.mod = node.mod.minSize(0, height);
}
void Tab(bool selected, Action click, const Content& text, const Modifier& modifier,
         const Content& icon, bool enabled) {
    auto colors = colorScheme();
    float height = std::max(48.f, modifier.req_h >= 0 ? modifier.req_h : icon && text ? 72.f : 48.f);
    auto mod = modifier.height(height).minSize(48, 48).clickable(std::move(click), enabled);
    if (mod.flex <= 0 && mod.req_w < 0 && !mod.fill_w) mod = mod.weight(1);
    auto& node = add(Kind::Tab, mod);
    node.checked = selected; node.enabled = enabled;
    nested(node, [&] {
        Color ink = animateColorAsState(!enabled ? colors.onSurface.opacity(.38f) :
            selected ? colors.primary : colors.onSurfaceVariant, "tab_ink", .15f);
        Box(Modifier{}.fillMaxSize().center().padding(16, 0).contentColor(ink), [&] {
            Column(Modifier{}.center(), [&] {
                if (icon) {
                    Box(Modifier{}.size(24, 24).center(), icon);
                    if (text) Spacer(Modifier{}.height(4));
                }
                if (text) Box(Modifier{}.key("text"), text);
            });
        });
    });
}
void Spacer(const Modifier& modifier) { add(Kind::Spacer, modifier); }
void Divider(const Modifier& modifier) { add(Kind::Divider, modifier.fillMaxWidth()); }
void SafeArea(Insets insets, const Modifier& modifier, const Content& content) {
    valid(insets.left, "left inset"); valid(insets.top, "top inset");
    valid(insets.right, "right inset"); valid(insets.bottom, "bottom inset");
    auto& build = context();
    const auto window = build.window;
    const auto safe_top = build.safe_top;
    build.window = {std::max(0.f, window.w - insets.left - insets.right),
                    std::max(0.f, window.h - insets.top - insets.bottom)};
    build.safe_top = insets.top;
    build.has_status = false;
    build.status_img = {};
    build.status_fill = modifier.fill.a >= 0 ? modifier.fill : colorScheme().surface;
    try {
        Column(modifier.fillMaxSize(), [&] {
            auto* column = build.node;
            Spacer(Modifier{}.fillMaxWidth().height(insets.top).key("safe_top"));
            Row(Modifier{}.fillMaxWidth().weight(1), [&] {
                Spacer(Modifier{}.width(insets.left));
                Box(Modifier{}.fillMaxHeight().weight(1).clip().key("safe_body"), content);
                Spacer(Modifier{}.width(insets.right));
            });
            Spacer(Modifier{}.fillMaxWidth().height(insets.bottom).key("safe_end"));
            if (!build.status_img.empty()) {
                const auto& image = build.status_img;
                const auto& pixels = image.pixels();
                Color tone{0, 0, 0, 0};
                for (int y = 0; y < 4; ++y) for (int x = 0; x < 4; ++x) {
                    const auto i = (static_cast<std::size_t>(y * (image.height() - 1) / 3) * image.width()
                                    + x * (image.width() - 1) / 3) * 4;
                    const float alpha = pixels[i + 3] / 255.f;
                    tone.r += (pixels[i] / 255.f * alpha + build.status_fill.r * (1 - alpha)) / 16;
                    tone.g += (pixels[i + 1] / 255.f * alpha + build.status_fill.g * (1 - alpha)) / 16;
                    tone.b += (pixels[i + 2] / 255.f * alpha + build.status_fill.b * (1 - alpha)) / 16;
                }
                tone.a = 1;
                build.status_fill = tone;
            }
            auto& top = column->children.front();
            top.mod = top.mod.background(build.status_fill);
            if (!build.status_img.empty()) {
                top.kind = Kind::Image;
                top.bitmap = build.status_img;
                top.content_scale = ContentScale::FillBounds;
            }
        });
    } catch (...) {
        build.window = window; build.safe_top = safe_top;
        throw;
    }
    build.window = window;
    build.safe_top = safe_top;
}
void Button(Action click, const Modifier& modifier, const Content& content, ButtonKind kind,
            bool enabled, ButtonColors colors) {
    auto mod = modifier;
    if (!mod.pad_set && mod.pad_x == 0) mod.pad_x = 24;
    auto& node = add(Kind::Button, mod);
    node.click = std::move(click); node.button = kind; node.enabled = enabled;
    node.button_colors = colors;
    nested(node, content);
}
void Switch(bool checked, std::function<void(bool)> change, const Modifier& modifier, bool enabled) {
    auto& node = add(Kind::Switch, modifier);
    node.checked = checked; node.toggle = std::move(change); node.enabled = enabled;
}
void Checkbox(bool checked, std::function<void(bool)> change, const Modifier& modifier, bool enabled) {
    auto& node = add(Kind::Checkbox, modifier);
    node.checked = checked; node.toggle = std::move(change); node.enabled = enabled;
}
void RadioButton(bool selected, Action click, const Modifier& modifier, bool enabled) {
    auto& node = add(Kind::Radio, modifier);
    node.checked = selected; node.click = std::move(click); node.enabled = enabled;
}
void Slider(float value, std::function<void(float)> change, const Modifier& modifier, float min, float max, bool enabled) {
    if (!std::isfinite(value) || !std::isfinite(min) || !std::isfinite(max) || max <= min)
        throw std::invalid_argument("invalid slider range or value");
    auto& node = add(Kind::Slider, modifier);
    node.value = clamp(value, min, max); node.change = std::move(change);
    node.low = min; node.high = max; node.enabled = enabled;
}
void LinearProgressIndicator(float progress, const Modifier& modifier, bool enabled) {
    if (!std::isfinite(progress) || (progress < 0 && progress != -1) || progress > 1)
        throw std::invalid_argument("progress must be -1 or between zero and one");
    auto mod = modifier;
    if (mod.req_h < 0) mod = mod.height(4);
    if (!mod.fill_w && mod.req_w < 0) mod = mod.width(240);
    auto& node = add(Kind::LinearProgress, mod);
    node.value = progress; node.enabled = enabled;
}
void CircularProgressIndicator(float progress, const Modifier& modifier, bool enabled) {
    if (!std::isfinite(progress) || (progress < 0 && progress != -1) || progress > 1)
        throw std::invalid_argument("progress must be -1 or between zero and one");
    auto mod = modifier;
    if (mod.req_w < 0 && !mod.fill_w) mod = mod.width(40);
    if (mod.req_h < 0 && !mod.fill_h) mod = mod.height(40);
    auto& node = add(Kind::CircularProgress, mod);
    node.value = progress; node.enabled = enabled;
}
void Badge(const std::string& label, const Modifier& modifier) {
    auto& node = add(Kind::Badge, modifier);
    node.text = label; node.font = 11 * context().font_scale;
}
void BadgedBox(const Content& content, const Content& badge, const Modifier& modifier) {
    auto& node = add(Kind::BadgedBox, modifier);
    nested(node, [&] {
        Box(Modifier{}.key("content"), content);
        Box(Modifier{}.key("badge"), badge);
    });
}

namespace {
Node* layer(Action dismiss, const Modifier& modifier, const Content& content,
           LayerPlace place, const std::string& anchor = {}, const Content& handle = {}) {
    auto& build = context();
    if (!build.input || build.opacity <= 0) return nullptr;
    auto mod = Modifier{}.fillMaxSize().alpha(build.opacity);
    if (modifier.preserve_focus) mod = mod.preserveFocus();
    if (!modifier.tag.empty()) mod = mod.key(modifier.tag + "_layer");
    add(Kind::Overlay, mod);
    build.overlays->push_back(std::move(build.node->children.back()));
    build.node->children.pop_back();
    auto& node = build.overlays->back();
    node.click = std::move(dismiss); node.place = place;
    node.anchor = place == LayerPlace::Snack ? build.snack_host : anchor;
    nested(node, [&] {
        auto body = place == LayerPlace::Snack ? modifier : modifier.clip();
        if (place == LayerPlace::Anchor) {
            if (body.req_w < 0) body = body.width(200);
            if (!body.pad_set) body = body.padding(0, 8);
            if (body.corner < 0 && body.radii[0] < 0) body = body.radius(14);
            if (body.fill.a < 0) body = body.background(colorScheme().surfaceContainer);
            if (body.elev <= 0) body = body.elevation(3);
        } else if (place == LayerPlace::Bottom) {
            if (body.req_w < 0) body = body.fillMaxWidth();
            if (body.corner < 0 && body.radii[0] < 0) body = body.corners(28, 28, 0, 0);
            if (body.fill.a < 0) body = body.background(colorScheme().surfaceContainerLow);
        }
        if (place == LayerPlace::Full) body = body.fillMaxSize();
        auto& surface = add(place == LayerPlace::Center || place == LayerPlace::Snack || place == LayerPlace::Full
                            ? Kind::Box : Kind::Column, body.hitBlock());
        nested(surface, [&] {
            if (handle) handle();
            else if (place == LayerPlace::Bottom) {
                Box(Modifier{}.fillMaxWidth().height(28).center(), [] {
                    Box(Modifier{}.size(32, 4).radius(2).background(colorScheme().onSurfaceVariant), {});
                });
            }
            if (content) content();
        });
    });
    return &node;
}
void keep_ids(const Node& node, std::unordered_set<std::string>& ids) {
    ids.insert(node.id);
    for (const auto& child : node.children) keep_ids(child, ids);
}
void remap(Node& node, const std::deque<Scheme>& previous, std::deque<Scheme>& palettes,
           std::unordered_map<std::size_t, std::size_t>& index) {
    auto found = index.find(node.palette);
    if (found == index.end()) {
        auto palette = palettes.size(); palettes.push_back(previous[node.palette]);
        found = index.emplace(node.palette, palette).first;
    }
    node.palette = found->second;
    for (auto& child : node.children) remap(child, previous, palettes, index);
}
}
namespace detail {
void retainScope() {
    auto& build = context();
    if (!build.scope.empty()) build.retained_scopes.push_back(build.scope);
}
} // namespace detail
namespace detail {
struct Life {
    struct LiveTask { std::string id, key; Job job; };
    struct LiveScope { std::string id; CoroutineScope scope; };
    std::vector<Build::Effect> effects;
    std::vector<Build::BackEntry> back_handlers;
    std::vector<LiveTask> tasks;
    std::vector<LiveScope> task_groups;
    std::uint64_t epoch = 0;

    ~Life() {
        try { clear(); } catch (...) {}
    }

    void clear(detail::TaskClock* clock = nullptr) {
        ++epoch;
        auto old = std::move(effects);
        auto old_tasks = std::move(tasks);
        auto old_groups = std::move(task_groups);
        effects.clear();
        back_handlers.clear();
        tasks.clear();
        task_groups.clear();
        if (clock) {
            for (auto it = old_groups.rbegin(); it != old_groups.rend(); ++it)
                clock->dispose(it->scope);
        }
        for (auto it = old_tasks.rbegin(); it != old_tasks.rend(); ++it)
            it->job.cancel();
        for (auto it = old.rbegin(); it != old.rend(); ++it)
            if (it->leave) it->leave();
    }

    void commit(Build& build) {
        const auto commit_epoch = ++epoch;
        std::vector<bool> kept(effects.size(), false);
        std::vector<bool> start;
        std::vector<Build::Effect> next;
        next.reserve(build.effects.size());
        start.reserve(build.effects.size());
        for (auto& incoming : build.effects) {
            auto found = std::find_if(effects.begin(), effects.end(), [&](const auto& old) {
                return old.id == incoming.id && old.key == incoming.key;
            });
            if (found == effects.end()) {
                next.push_back(std::move(incoming));
                start.push_back(true);
                continue;
            }
            kept[static_cast<std::size_t>(found - effects.begin())] = true;
            next.push_back(*found);
            start.push_back(false);
        }
        std::vector<Action> leave;
        for (std::size_t i = effects.size(); i > 0; --i)
            if (!kept[i - 1] && effects[i - 1].leave)
                leave.push_back(effects[i - 1].leave);
        for (auto& action : leave) {
            action();
            if (epoch != commit_epoch) return;
        }

        std::vector<bool> task_kept(tasks.size(), false);
        std::vector<bool> task_start;
        std::vector<LiveTask> next_tasks;
        next_tasks.reserve(build.tasks.size());
        task_start.reserve(build.tasks.size());
        for (auto& incoming : build.tasks) {
            auto found = std::find_if(tasks.begin(), tasks.end(), [&](const auto& old_task) {
                return old_task.id == incoming.id && old_task.key == incoming.key;
            });
            if (found == tasks.end()) {
                next_tasks.push_back({incoming.id, incoming.key, {}});
                task_start.push_back(true);
            } else {
                task_kept[static_cast<std::size_t>(found - tasks.begin())] = true;
                next_tasks.push_back(*found);
                task_start.push_back(false);
            }
        }
        std::vector<bool> group_kept(task_groups.size(), false);
        std::vector<LiveScope> next_groups;
        std::vector<bool> group_start;
        next_groups.reserve(build.task_groups.size());
        group_start.reserve(build.task_groups.size());
        for (auto& incoming : build.task_groups) {
            auto found = std::find_if(task_groups.begin(), task_groups.end(), [&](const auto& old_group) {
                return old_group.id == incoming.first &&
                       (!build.task_clock || !build.task_clock->isDisposed(old_group.scope));
            });
            if (found == task_groups.end()) {
                next_groups.push_back({incoming.first, incoming.second});
                group_start.push_back(true);
            } else {
                group_kept[static_cast<std::size_t>(found - task_groups.begin())] = true;
                next_groups.push_back(*found);
                group_start.push_back(false);
            }
        }
        auto old_tasks = std::move(tasks);
        auto old_groups = std::move(task_groups);
        tasks = std::move(next_tasks);
        task_groups = std::move(next_groups);
        effects = std::move(next);
        back_handlers = std::move(build.back_handlers);
        for (std::size_t i = old_groups.size(); i > 0; --i)
            if (!group_kept[i - 1] && build.task_clock)
                build.task_clock->dispose(old_groups[i - 1].scope);
        for (std::size_t i = old_tasks.size(); i > 0; --i)
            if (!task_kept[i - 1]) old_tasks[i - 1].job.cancel();
        if (epoch != commit_epoch) return;
        if (build.task_clock) {
            for (std::size_t i = 0; i < task_groups.size(); ++i)
                if (group_start[i]) build.task_clock->activate(task_groups[i].scope);
            for (std::size_t i = 0; i < build.tasks.size(); ++i) {
                if (!task_start[i]) continue;
                auto& incoming = build.tasks[i];
                tasks[i].job = build.task_clock->launch(
                    std::move(incoming.task), std::move(incoming.on_cancel),
                    std::move(incoming.on_error));
            }
        }
        std::vector<Action> enter;
        enter.reserve(effects.size());
        for (std::size_t i = 0; i < effects.size(); ++i)
            if (start[i] && effects[i].enter) enter.push_back(effects[i].enter);
        for (auto& action : enter) {
            action();
            if (epoch != commit_epoch) return;
        }
        auto side_effects = build.side_effects;
        for (auto& action : side_effects) {
            if (!action) continue;
            action();
            if (epoch != commit_epoch) return;
        }
    }

    bool back() {
        for (auto it = back_handlers.rbegin(); it != back_handlers.rend(); ++it) {
            if (!it->enabled) continue;
            if (it->action) it->action();
            return true;
        }
        return false;
    }
};
}
namespace detail {
struct LazyItem {
    Slots slots;
    // What the row declared when last composed, replayed while it is reused.
    struct Memo {
        bool ok = false;
        std::uint64_t stamp = 0, env = 0;
        std::size_t palette = 0;
        std::shared_ptr<Signal> watch;
        std::vector<Build::Effect> effects;
        std::vector<Build::BackEntry> backs;
        std::vector<Build::TaskEntry> tasks;
        std::vector<std::pair<std::string, CoroutineScope>> groups;
        bool vis_on = false;
    } memo;
};
}
namespace {
float lazy_sum(const detail::LazyData& state, std::size_t count) {
    float sum = 0;
    for (std::size_t index = count; index > 0; index -= index & (~index + 1))
        sum += state.tree[index];
    return sum;
}
float grid_sum(const detail::LazyData& state, std::size_t count) {
    float sum = 0;
    for (std::size_t index = count; index > 0; index -= index & (~index + 1))
        sum += state.line_tree[index];
    return sum;
}
float grid_start(const detail::LazyData& state, std::size_t line) {
    return state.pad_start + state.alignment + grid_sum(state, line) + state.gap * line;
}
float lazy_start(const detail::LazyData& state, std::size_t index) {
    if (state.grid) {
        const auto line = index < state.grid_lines.size() ? state.grid_lines[index] : state.line_sizes.size();
        return grid_start(state, line);
    }
    return state.pad_start + state.alignment + lazy_sum(state, index) + state.gap * index;
}
float lazy_size(const detail::LazyData& state, std::size_t index) {
    return state.grid ? state.line_sizes[state.grid_lines[index]] : state.sizes[index];
}
float end_pos(const detail::LazyData& state, std::size_t index) {
    return lazy_start(state, index) + lazy_size(state, index) + state.pad_end - state.viewport;
}
float req_pos(const detail::LazyData& state) {
    if (state.want_end) return end_pos(state, state.request_index);
    if (state.pin_start && state.request_index == 0 && state.request_offset == 0) return 0;
    return lazy_start(state, state.request_index) + state.request_offset;
}
float seek_pos(const detail::LazyData& state) {
    const auto& seek = state.seek;
    return seek.to_start ? 0.f : lazy_start(state, seek.index) + seek.offset;
}
float lazy_length(const detail::LazyData& state) {
    if (state.grid) {
        if (state.line_sizes.empty()) return state.pad_start + state.pad_end;
        return state.pad_start + grid_sum(state, state.line_sizes.size()) +
               state.gap * (state.line_sizes.size() - 1) + state.pad_end;
    }
    if (state.sizes.empty()) return state.pad_start + state.pad_end;
    return state.pad_start + lazy_sum(state, state.sizes.size()) +
           state.gap * (state.sizes.size() - 1) + state.pad_end;
}
std::size_t lazy_at(const detail::LazyData& state, float position);
std::size_t lazy_find(const std::vector<float>& tree, float target, float gap) {
    if (tree.size() <= 1) return 0;
    const std::size_t count = tree.size() - 1;
    std::size_t index = 0;
    float sum = 0;
    std::size_t step = 1;
    while (step <= count / 2) step <<= 1;
    for (; step; step >>= 1) {
        std::size_t next = index + step;
        if (next > count) continue;
        float total = sum + tree[next] + gap * next;
        if (total <= target) {
            index = next;
            sum += tree[next];
        }
    }
    return std::min(index, count - 1);
}
std::size_t lazy_at(const detail::LazyData& state, float position) {
    // Keep entering items mounted at the pinned start even while their size is zero.
    if (state.keys.empty() || (state.pin_start && position <= 0)) return 0;
    const float target = std::max(0.f, position - state.pad_start - state.alignment);
    if (state.grid) return state.line_starts[lazy_find(state.line_tree, target, state.gap)];
    return lazy_find(state.tree, target, state.gap);
}
void lazy_tree(const std::vector<float>& sizes, std::vector<float>& tree) {
    tree.assign(sizes.size() + 1, 0);
    for (std::size_t slot = 1; slot < tree.size(); ++slot) {
        tree[slot] += sizes[slot - 1];
        // Each completed Fenwick bucket contributes once to its parent.
        const auto parent = slot + (slot & (~slot + 1));
        if (parent < tree.size()) tree[parent] += tree[slot];
    }
}
float lazy_update(detail::LazyData& state, std::size_t index, float size) {
    if (index >= state.sizes.size() || state.sizes[index] == size) return 0;
    float delta = size - state.sizes[index];
    state.sizes[index] = size;
    for (std::size_t slot = index + 1; slot < state.tree.size(); slot += slot & (~slot + 1))
        state.tree[slot] += delta;
    return delta;
}
void lazy_scroll(detail::LazyData& state, float position) {
    const bool old_backward = state.can_backward;
    const bool old_forward = state.can_forward;
    float length = lazy_length(state);
    state.maximum = std::max(0.f, length - state.viewport);
    const auto old_first = state.first;
    const auto old_offset = state.first_offset;
    state.position = std::clamp(static_cast<double>(position), 0., static_cast<double>(state.maximum));
    state.first = lazy_at(state, static_cast<float>(state.position));
    state.first_offset = std::max(0.f, static_cast<float>(state.position) - lazy_start(state, state.first));
    auto signal = state.signal.lock();
    if (signal && ((state.observe_index && state.first != old_first) ||
                   (state.observe_offset && state.first_offset != old_offset)))
        mark_dirty(*signal, true);
    if (state.first != old_first) list_notify(state.index_observers);
    if (state.first_offset != old_offset) list_notify(state.offset_observers);
    state.can_backward = state.position > 0;
    state.can_forward = state.position + .001 < state.maximum;
    if (old_backward != state.can_backward) list_notify(state.backward_observers);
    if (old_forward != state.can_forward) list_notify(state.forward_observers);
    LazyLayoutInfo info;
    info.totalItemsCount = state.keys.size();
    info.viewportSize = state.viewport;
    if (!state.keys.empty() && state.viewport > 0) {
        const auto first = lazy_at(state, static_cast<float>(state.position));
        const auto end = lazy_at(state, static_cast<float>(state.position) + state.viewport);
        const auto last = std::min(state.keys.size(), end + 1);
        for (std::size_t index = first; index < last; ++index) {
            const float start = lazy_start(state, index);
            const float size = lazy_size(state, index);
            if (start + size <= state.position || start >= state.position + state.viewport) continue;
            info.visibleItemsInfo.push_back({index, start - static_cast<float>(state.position), size});
        }
    }
    bool changed = info.totalItemsCount != state.layout_info.totalItemsCount ||
                   info.viewportSize != state.layout_info.viewportSize ||
                   info.visibleItemsInfo.size() != state.layout_info.visibleItemsInfo.size();
    if (!changed) {
        for (std::size_t i = 0; i < info.visibleItemsInfo.size(); ++i) {
            const auto& a = info.visibleItemsInfo[i];
            const auto& b = state.layout_info.visibleItemsInfo[i];
            if (a.index != b.index || a.offset != b.offset || a.size != b.size) {
                changed = true;
                break;
            }
        }
    }
    if (changed) {
        const auto first_index = [](const LazyLayoutInfo& layout) {
            return layout.visibleItemsInfo.empty() ? layout.totalItemsCount : layout.visibleItemsInfo.front().index;
        };
        const auto last_index = [](const LazyLayoutInfo& layout) {
            return layout.visibleItemsInfo.empty() ? 0 : layout.visibleItemsInfo.back().index;
        };
        const bool first_changed = first_index(info) != first_index(state.layout_info) ||
            info.visibleItemsInfo.empty() != state.layout_info.visibleItemsInfo.empty();
        const bool last_changed = last_index(info) != last_index(state.layout_info);
        state.layout_info = std::move(info);
        if (first_changed) list_notify(state.first_watch);
        if (last_changed) list_notify(state.last_watch);
        list_notify(state.layout_observers);
        const double now = std::chrono::duration<double>(std::chrono::steady_clock::now().time_since_epoch()).count();
        if (!state.scrolling || now - state.calm_at >= .15) {
            state.calm_at = now;
            list_notify(state.calm_watch);
        }
    }
}
constexpr std::size_t lazy_limit = 120;

std::pair<std::size_t, std::size_t> lazy_window(const detail::LazyData& state,
                                                float position, float viewport, float spare) {
    if (state.keys.empty()) return {0, 0};
    const float begin = std::max(0.f, position - std::max(spare, state.ink_start));
    const float end = position + viewport + std::max(spare, state.ink_end);
    if (state.grid) {
        if (state.line_sizes.empty()) return {0, 0};
        const float target = std::max(0.f, begin - state.pad_start - state.alignment);
        const auto first_line = lazy_find(state.line_tree, target, state.gap);
        const float limit = std::max(0.f, end - state.pad_start - state.alignment);
        const auto last_line = lazy_find(state.line_tree, limit, state.gap);
        return {state.line_starts[first_line], state.line_starts[last_line + 1]};
    }
    std::size_t first = lazy_at(state, begin);
    std::size_t last = first;
    while (last < state.keys.size() && lazy_start(state, last) < end &&
           last - first < lazy_limit) ++last;
    return {first, std::max(first + 1, last)};
}

Node* find_node(Node& node, const std::string& id) {
    if (node.id == id) return &node;
    for (auto& child : node.children)
        if (auto* found = find_node(child, id)) return found;
    return nullptr;
}
std::uint64_t mix_stamp(std::uint64_t hash, std::string_view text) {
    for (const unsigned char ch : text) hash = (hash ^ ch) * 1099511628211ull;
    return (hash ^ 0xff) * 1099511628211ull;
}
// Rows show their neighbors' grouping and dates, so neighbor keys join the stamp.
std::uint64_t row_stamp(std::uint64_t stamp, const std::vector<std::string>& keys, std::size_t index) {
    if (!stamp) return 0;
    auto hash = mix_stamp(1469598103934665603ull ^ stamp, keys[index]);
    hash = mix_stamp(hash, index ? std::string_view(keys[index - 1]) : std::string_view("<"));
    hash = mix_stamp(hash, index + 1 < keys.size() ? std::string_view(keys[index + 1]) : std::string_view(">"));
    return hash | 1;
}
std::uint64_t row_env(const Build& build) {
    std::uint64_t hash = 1469598103934665603ull;
    for (const float value : {build.density, build.font_scale, build.safe_top, build.window.w, build.window.h,
                              build.full_window.w, build.full_window.h, build.opacity})
        hash = (hash ^ std::hash<float>{}(value)) * 1099511628211ull;
    hash = (hash ^ (build.input ? 1 : 2) ^ (build.prefetch ? 4 : 8)) * 1099511628211ull;
    return hash;
}
// Moves an unchanged row out of the previous composition and replays what it declared.
bool reuse_row(Build& build, detail::LazyItem& stored, std::uint64_t stamp, Node* old_list, Node& item) {
    auto& memo = stored.memo;
    if (!old_list || !memo.ok || memo.stamp != stamp || !memo.watch || memo.watch->dirty ||
        memo.env != row_env(build)) return false;
    const auto old = std::find_if(old_list->children.begin(), old_list->children.end(),
                                  [&](const Node& row) { return row.id == item.id; });
    if (old == old_list->children.end()) return false;
    const auto index = item.lazy_index;
    const auto palette = item.palette;
    item = std::move(*old);
    item.lazy_index = index;
    std::unordered_map<std::size_t, std::size_t> palettes{{memo.palette, palette}};
    remap(item, *build.last_palettes, *build.palettes, palettes);
    for (const auto& child : item.children) keep_ids(child, *build.ids);
    build.back_handlers.insert(build.back_handlers.end(), memo.backs.begin(), memo.backs.end());
    build.vis_on |= memo.vis_on;
    build.effects.insert(build.effects.end(), memo.effects.begin(), memo.effects.end());
    build.tasks.insert(build.tasks.end(), memo.tasks.begin(), memo.tasks.end());
    build.task_groups.insert(build.task_groups.end(), memo.groups.begin(), memo.groups.end());
    memo.palette = palette;
    return true;
}
bool has_lazy(const Node& node) {
    return node.lazy || std::any_of(node.children.begin(), node.children.end(), has_lazy);
}
}
std::size_t LazyListState::firstVisibleItemIndex() const {
    if (!data) return 0;
    data->index_observers.observe();
    if (current) data->observe_index = true;
    return data->first;
}
std::size_t LazyListState::last_visible() const {
    if (!data) return 0;
    data->last_watch.observe();
    const auto& items = data->layout_info.visibleItemsInfo;
    return items.empty() ? 0 : items.back().index;
}
std::pair<std::size_t, std::size_t> LazyListState::vis_range() const {
    if (!data) return {};
    data->first_watch.observe();
    data->last_watch.observe();
    const auto& items = data->layout_info.visibleItemsInfo;
    if (items.empty()) return {};
    return {items.front().index, items.back().index + 1};
}
float LazyListState::firstVisibleItemScrollOffset() const {
    if (!data) return 0;
    data->offset_observers.observe();
    if (current) data->observe_offset = true;
    return data->first_offset;
}
float LazyListState::scrollOffset() const {
    if (!data) return 0;
    data->layout_observers.observe();
    return static_cast<float>(data->position);
}
LazyLayoutInfo LazyListState::layoutInfo() const {
    if (!data) return {};
    data->layout_observers.observe();
    return data->layout_info;
}
LazyLayoutInfo LazyListState::coarseLayout() const {
    if (!data) return {};
    data->calm_watch.observe();
    // Stopping a scroll invalidates these, so the final layout is read.
    data->scrolling_observers.observe();
    return data->layout_info;
}
std::string LazyListState::itemKey(std::size_t index) const {
    if (!data || index >= data->keys.size()) return {};
    const auto& key = data->keys[index];
    return key.compare(0, 4, "key:") == 0 ? key.substr(4) : std::string{};
}
bool LazyListState::canScrollBackward() const {
    if (data) data->backward_observers.observe();
    return data && data->position > 0;
}
bool LazyListState::canScrollForward() const {
    if (data) data->forward_observers.observe();
    return data && data->position + .001 < data->maximum;
}
bool LazyListState::isScrollInProgress() const {
    if (!data) return false;
    data->scrolling_observers.observe();
    return data->scrolling;
}
void LazyListState::pin_start() const {
    if (data) data->pin_start = true;
}
void LazyListState::prefetch_on_scroll() const {
    if (data) data->warm_on_scroll = true;
}
std::optional<ListMark> LazyListState::mark() const {
    if (!data || data->keys.empty() || data->layout_info.visibleItemsInfo.empty()) return {};
    if (data->position == 0) return ListMark{};
    auto key = itemKey(data->first);
    if (key.empty()) return {};
    return ListMark{std::move(key), static_cast<float>(data->position) - lazy_start(*data, data->first)};
}
void LazyListState::scrollToItem(std::size_t index, float offset) const {
    if (!data) throw std::invalid_argument("empty lazy list state");
    if (!std::isfinite(offset)) throw std::invalid_argument("lazy list scroll offset");
    data->seek = {};
    data->stop_move = true;
    data->request = true;
    data->want_end = false;
    data->request_index = index;
    data->request_offset = offset;
    if (auto signal = data->signal.lock()) mark_dirty(*signal, true);
}
void LazyListState::snap_end(std::size_t index) const {
    scrollToItem(index);
    data->want_end = true;
}
void LazyListState::animateScrollToItem(std::size_t index, float offset, Action on_done) const {
    if (!data) throw std::invalid_argument("empty lazy list state");
    if (!std::isfinite(offset)) throw std::invalid_argument("lazy list scroll offset");
    seek_item(index, offset, std::move(on_done));
    data->seek.to_start = data->pin_start && index == 0 && offset == 0;
}
void LazyListState::animateScrollBy(float distance) const {
    if (!data) throw std::invalid_argument("empty lazy list state");
    if (!std::isfinite(distance)) throw std::invalid_argument("lazy list scroll distance");
    if (data->keys.empty()) return;
    const float target = static_cast<float>(std::clamp(data->position + distance, 0.,
                                                       static_cast<double>(data->maximum)));
    if (target == data->position) return;
    const auto index = lazy_at(*data, target);
    seek_item(index, target - lazy_start(*data, index), {});
}
void LazyListState::seek_item(std::size_t index, float offset, Action on_done) const {
    data->seek = {};
    data->seek.index = index;
    data->seek.offset = offset;
    data->seek.done = std::move(on_done);
    data->seek.wanted = true;
    data->stop_move = true;
    data->request = false;
    if (!data->scrolling) {
        data->scrolling = true;
        list_notify(data->scrolling_observers);
    }
    if (auto signal = data->signal.lock()) mark_dirty(*signal, true);
}
LazyListState rememberLazyListState(const std::string& key, std::size_t index, float offset) {
    if (key.empty()) throw std::invalid_argument("empty lazy list state key");
    valid(offset, "initial lazy list scroll offset");
    auto slot = detail::remember_slot("lazy:" + key, typeid(detail::LazyData), [=] {
        auto initial = std::make_shared<detail::Cell<detail::LazyData>>(detail::LazyData{});
        initial->value.request = index != 0 || offset != 0;
        initial->value.request_index = index;
        initial->value.request_offset = offset;
        return initial;
    });
    auto cell = std::static_pointer_cast<detail::Cell<detail::LazyData>>(slot.first);
    return LazyListState(std::shared_ptr<detail::LazyData>(cell, &cell->value));
}
void LazyListScope::append(std::string key, Content content, bool positional) {
    if (key.empty()) throw std::invalid_argument("empty lazy item key");
    const std::size_t index = item_count++;
    providers.push_back({index, 1,
        [key = std::move(key)](std::size_t) { return key; },
        [content = std::move(content)](std::size_t) { if (content) content(); }, {}});
    positional_keys = positional_keys && positional;
}
void LazyListScope::item(const std::string& key, const Content& content) {
    if (key.empty()) throw std::invalid_argument("empty lazy item key");
    append("key:" + key, content, false);
}
void LazyListScope::item(const Content& content) {
    append("index:" + std::to_string(item_count), content, true);
}
void LazyListScope::append_items(std::size_t count,
    std::function<std::string(std::size_t)> key,
    std::function<void(std::size_t)> content, bool positional, Span span) {
    if (!count) return;
    providers.push_back({item_count, count, std::move(key), std::move(content), std::move(span)});
    item_count += count;
    positional_keys = positional_keys && positional;
}
std::size_t LazyListScope::item_span(std::size_t index, std::size_t cols,
                                     std::size_t free) const {
    auto found = std::upper_bound(providers.begin(), providers.end(), index,
        [](std::size_t value, const Provider& provider) { return value < provider.start; });
    if (found == providers.begin()) throw std::out_of_range("lazy grid item index");
    --found;
    if (index - found->start >= found->count) throw std::out_of_range("lazy grid item index");
    if (found->full_row) return cols;
    if (!found->span) return 1;
    const std::size_t requested = found->span(index - found->start, cols, free);
    if (!requested || requested > cols)
        throw std::invalid_argument("invalid lazy grid item span");
    return requested;
}
void LazyListScope::compose_item(std::size_t index) const {
    auto found = std::upper_bound(providers.begin(), providers.end(), index,
        [](std::size_t value, const Provider& provider) { return value < provider.start; });
    if (found != providers.begin()) {
        --found;
        if (index - found->start < found->count) {
            found->content(index - found->start);
            return;
        }
    }
    throw std::out_of_range("lazy item index");
}
std::uint64_t LazyListScope::item_stamp(std::size_t index) const {
    auto found = std::upper_bound(providers.begin(), providers.end(), index,
        [](std::size_t value, const Provider& provider) { return value < provider.start; });
    if (found == providers.begin()) return 0;
    --found;
    if (!found->stamp || index - found->start >= found->count) return 0;
    return found->stamp(index - found->start);
}
void LazyListScope::reuse(std::function<std::uint64_t(std::size_t)> stamp) {
    if (!providers.empty()) providers.back().stamp = std::move(stamp);
}
void LazyListScope::items(std::size_t count, const std::function<void(std::size_t)>& content) {
    const auto start = item_count;
    append_items(count,
        [start](std::size_t index) { return "index:" + std::to_string(start + index); },
        content, true);
}
void LazyListScope::items(std::size_t count, const std::function<void(std::size_t)>& content,
                          const std::function<std::string(std::size_t)>& key) {
    if (!key) { items(count, content); return; }
    append_items(count, [key](std::size_t index) {
        auto value = key(index);
        if (value.empty()) throw std::invalid_argument("empty lazy item key");
        return "key:" + value;
    }, content, false);
}
void LazyListScope::items_view(std::size_t count, const std::function<void(std::size_t)>& content,
                               const std::function<std::string_view(std::size_t)>& key) {
    items_view(count, content, key, {});
}
void LazyListScope::items_view(std::size_t count, const std::function<void(std::size_t)>& content,
                               const std::function<std::string_view(std::size_t)>& key, std::string prefix) {
    if (!key) { items(count, content); return; }
    if (!count) return;
    append_items(count, {}, content, false);
    providers.back().view = key;
    providers.back().prefix = std::move(prefix);
}
void LazyListScope::compose(const Modifier& modifier, const LazyListState& state,
                            bool horizontal, float spacedBy, float contentPaddingStart,
                            float contentPaddingEnd, bool reverseLayout,
                            ListArrangement arrangement, std::size_t grid_cols, float grid_min,
                            float col_gap, float pad_left, float pad_right) {
    if (!state.data) throw std::invalid_argument("empty lazy list state");
    valid(spacedBy, "lazy list spacing");
    valid(contentPaddingStart, "lazy list start padding");
    valid(contentPaddingEnd, "lazy list end padding");
    auto& build = context();
    auto data = state.data;
    const float pad_offset = static_cast<float>(data->position) - data->pad_start - data->alignment;
    const float anchor_offset = data->pin_start && data->first == 0 && pad_offset < 0
        ? pad_offset : data->first_offset;
    data->signal = build.signal;
    data->horizontal = horizontal;
    const bool was_grid = data->grid;
    data->grid = grid_cols > 0 || grid_min > 0;
    data->reverse = reverseLayout;
    data->prefetch = build.prefetch && (!data->warm_on_scroll || data->did_scroll);
    data->spacing = spacedBy;
    data->gap = spacedBy;
    data->pad_start = contentPaddingStart;
    data->pad_end = contentPaddingEnd;
    if (data->grid) {
        float width = data->grid_width >= 0 ? data->grid_width : build.window.w - 2 * modifier.pad_x;
        if (modifier.req_w >= 0) width = modifier.req_w - 2 * modifier.pad_x;
        if (grid_min > 0) {
            const double area = std::max(0.f, width - pad_left - pad_right);
            const double fit = (area + col_gap) / (static_cast<double>(grid_min) + col_gap);
            grid_cols = static_cast<std::size_t>(std::clamp(fit, 1., static_cast<double>(std::numeric_limits<int>::max())));
        }
        data->grid_min = grid_min;
        data->grid_hgap = col_gap;
        data->grid_left = pad_left;
        data->grid_right = pad_right;
    }

    std::vector<std::string> keys;
    const bool same_count = data->keys.size() == item_count;
    bool reuse_keys = same_count && ((key_src && data->key_src.lock() == key_src) ||
                                     (positional_keys && data->positional_keys));
    if (same_count && !reuse_keys && std::any_of(providers.begin(), providers.end(),
            [](const Provider& provider) { return bool(provider.view); })) {
        // Chat histories retain their owned keys between frames. Compare the
        // IDs in place until an insert, deletion, or reorder changes them.
        reuse_keys = std::all_of(providers.begin(), providers.end(), [&](const Provider& provider) {
            const auto prefix = std::string_view(provider.prefix);
            const auto id_at = 4 + prefix.size();
            for (std::size_t i = 0; i < provider.count; ++i) {
                const std::string_view old = data->keys[provider.start + i];
                if (provider.view) {
                    if (old.size() <= id_at || old.substr(0, 4) != "key:" || old.substr(4, prefix.size()) != prefix ||
                        old.substr(id_at) != provider.view(i)) return false;
                } else if (old != provider.key(i)) return false;
            }
            return true;
        });
    }
    if (!reuse_keys) {
        keys.reserve(item_count);
        for (const auto& provider : providers) {
            for (std::size_t i = 0; i < provider.count; ++i) {
                if (provider.view) {
                    const auto id = provider.view(i);
                    if (id.empty()) throw std::invalid_argument("empty lazy item key");
                    keys.emplace_back("key:").append(provider.prefix).append(id);
                } else keys.push_back(provider.key(i));
            }
        }
    }

    const bool keep_anchor = !data->request && !data->keys.empty() && item_count != 0 &&
        (!data->pin_start || data->position > 0);
    const std::string_view anchor = keep_anchor
        ? std::string_view(data->keys[std::min(data->first, data->keys.size() - 1)]) : std::string_view{};

    const bool keys_changed = !reuse_keys && keys != data->keys;
    data->positional_keys = positional_keys;
    if (keys_changed) {
        // Unchanged keys were validated when they first entered the list.
        // Validate with contiguous storage to avoid allocating a node per history row.
        std::vector<std::string_view> sorted(keys.begin(), keys.end());
        std::sort(sorted.begin(), sorted.end());
        if (const auto repeat = std::adjacent_find(sorted.begin(), sorted.end()); repeat != sorted.end())
            throw std::logic_error("duplicate lazy item key: " + std::string(*repeat));
        const auto present = [&](const std::string& key) {
            return std::binary_search(sorted.begin(), sorted.end(), std::string_view(key));
        };
        data->measured_total = 0;
        data->measured_count = 0;
        for (auto it = data->measured.begin(); it != data->measured.end();) {
            if (!present(it->first)) {
                it = data->measured.erase(it);
                continue;
            }
            data->measured_total += it->second;
            ++data->measured_count;
            ++it;
        }
        if (data->measured_count)
            data->average = static_cast<float>(data->measured_total / data->measured_count);
        // Keep the old keys alive for the scroll anchor until composition ends.
        data->keys.swap(keys);
        data->sizes.assign(data->keys.size(), data->average);
        if (!data->measured.empty()) {
            for (std::size_t index = 0; index < data->keys.size(); ++index)
                if (const auto size = data->measured.find(data->keys[index]); size != data->measured.end())
                    data->sizes[index] = size->second;
        }
        lazy_tree(data->sizes, data->tree);
        for (auto it = data->items.begin(); it != data->items.end();) {
            if (present(it->first)) { ++it; continue; }
            it = data->items.erase(it);
        }
    }
    data->key_src = key_src;
    bool grid_changed = false;
    if (data->grid) {
        const bool spans = std::any_of(providers.begin(), providers.end(),
                                      [](const Provider& p) { return bool(p.span); });
        if (keys_changed || !was_grid || data->grid_cols_count != grid_cols ||
            spans || data->grid_custom_span || data->grid_full_rows != full_rows) {
            std::vector<std::size_t> lines, cols, widths, starts{0};
            lines.reserve(item_count);
            cols.reserve(item_count);
            widths.reserve(item_count);
            std::size_t col = 0;
            for (std::size_t index = 0; index < item_count; ++index) {
                if (col == grid_cols) { starts.push_back(index); col = 0; }
                auto span = item_span(index, grid_cols, grid_cols - col);
                if (span > grid_cols - col) { starts.push_back(index); col = 0; }
                lines.push_back(starts.size() - 1);
                cols.push_back(col);
                widths.push_back(span);
                col += span;
            }
            if (item_count) starts.push_back(item_count);
            grid_changed = keys_changed || !was_grid || data->grid_cols_count != grid_cols ||
                           data->grid_cols != cols || data->grid_spans != widths;
            if (grid_changed) {
                data->grid_cols_count = grid_cols;
                data->grid_lines = std::move(lines);
                data->grid_cols = std::move(cols);
                data->grid_spans = std::move(widths);
                data->line_starts = std::move(starts);
                data->line_sizes.assign(data->line_starts.size() - 1, 0);
                for (std::size_t index = 0; index < item_count; ++index) {
                    auto& line = data->line_sizes[data->grid_lines[index]];
                    line = std::max(line, data->sizes[index]);
                }
                lazy_tree(data->line_sizes, data->line_tree);
            }
            data->grid_full_rows = std::move(full_rows);
        }
        data->grid_custom_span = spans;
    }
    if (keep_anchor && (keys_changed || grid_changed || was_grid != data->grid)) {
        auto found = std::find(data->keys.begin(), data->keys.end(), anchor);
        if (found != data->keys.end()) {
            data->position = lazy_start(*data, static_cast<std::size_t>(found - data->keys.begin())) + anchor_offset;
            data->apply_position = true;
        }
    }
    if (!item_count) data->request = false;
    const bool on_edge = build.node->edge_body && !horizontal && !data->grid;
    const bool first_view = on_edge && data->viewport <= 0 && !data->request && !data->apply_position;
    // The first estimate already includes the bars. Measure the visible
    // history before mounting additional rows for scroll prefetch.
    float estimate = horizontal ? build.window.w : build.window.h;
    if (data->viewport > 0) estimate = data->viewport;
    if (horizontal && modifier.req_w >= 0) estimate = modifier.req_w - 2 * modifier.pad_x;
    if (!horizontal && modifier.req_h >= 0) estimate = modifier.req_h - 2 * modifier.pad_y;
    data->viewport = std::max(1.f, estimate);
    data->alignment = 0;
    const auto content_length = lazy_length(*data);
    const float free = std::max(0.f, data->viewport - content_length);
    if (arrangement == ListArrangement::Center) data->alignment = free * .5f;
    else if (arrangement == ListArrangement::End) data->alignment = free;
    data->gap = spacedBy;
    if (arrangement == ListArrangement::SpaceBetween && data->keys.size() > 1)
        data->gap += free / static_cast<float>(data->keys.size() - 1);
    const auto extent = lazy_length(*data);
    data->maximum = std::max(0.f, extent - data->viewport);
    if (data->request) {
        data->request_index = std::min(data->request_index, item_count - 1);
        data->position = req_pos(*data);
        data->apply_position = true;
    }
    data->position = std::clamp(data->position, 0., static_cast<double>(data->maximum));
    data->first = lazy_at(*data, static_cast<float>(data->position));
    data->first_offset = std::max(0.f, static_cast<float>(data->position) - lazy_start(*data, data->first));
    auto [first, last] = lazy_window(*data, static_cast<float>(data->position), data->viewport,
                                    first_view || !data->prefetch ? 0.f : data->viewport * .65f);
    if (data->request) {
        first = std::min(first, data->request_index);
        last = std::max(last, data->request_index + 1);
    }
    data->mounted_first = first;
    data->mounted_last = last;

    Modifier scroll_mod = modifier.scrollable();
    scroll_mod = horizontal ? scroll_mod.fillMaxHeight() : scroll_mod.fillMaxWidth();
    auto& node = add(data->grid ? Kind::LazyGrid : horizontal ? Kind::LazyRow : Kind::LazyColumn, scroll_mod);
    node.lazy = data;
    node.gap = spacedBy;
    node.edge_body = on_edge;
    node.full_item = !horizontal && !data->grid && (full_item || (on_edge && data->reverse));
    node.children.reserve(last - first);

    bool probe = first_view && build.measure && modifier.fill_h && modifier.fill_w &&
                 modifier.req_h < 0 && modifier.req_w < 0;
    float covered = probe ? lazy_start(*data, first) : 0;
    const float probe_w = std::max(0.f, build.window.w - 2 * modifier.pad_x);
    const float probe_h = std::max(0.f, data->viewport - 2 * modifier.pad_y);
    const bool stamped = std::any_of(providers.begin(), providers.end(),
                                     [](const Provider& provider) { return bool(provider.stamp); });
    Node* old_list = stamped && build.reuse && build.last_root ? find_node(*build.last_root, node.id) : nullptr;
    for (std::size_t index = first; index < last; ++index) {
        const auto& key = data->keys[index];
        auto& stored = data->items[key];
        if (!stored) stored = std::make_shared<detail::LazyItem>();
        node.children.emplace_back();
        Node& item = node.children.back();
        item.kind = Kind::Box;
        if (data->grid) item.mod = item.mod.fillMaxWidth();
        item.palette = build.palette;
        item.id = node.id + "/lazy/" + token(key);
        item.lazy_index = index;
        if (!build.ids->insert(item.id).second)
            throw std::logic_error("duplicate lazy node key: " + key);

        const auto stamp = row_stamp(item_stamp(index), data->keys, index);
        if (!reuse_row(build, *stored, stamp, old_list, item)) {
            Build item_build{};
            item_build.pass = next_pass();
            item_build.node = &item;
            item_build.ids = build.ids;
            item_build.measure = build.measure;
            item_build.canvas = build.canvas;
            item_build.palettes = build.palettes;
            item_build.slots = &stored->slots;
            item_build.signal = build.signal;
            item_build.task_clock = build.task_clock;
            item_build.moving_layers = build.moving_layers;
            item_build.scope = build.scope + "lazy:" + token(node.id) + token(key) + "/";
            item_build.locals = build.locals;
            item_build.now = build.now;
            item_build.density = build.density;
            item_build.font_scale = build.font_scale;
            item_build.safe_top = build.safe_top;
            item_build.full_window = build.full_window;
            item_build.window = build.window;
            item_build.palette = build.palette;
            item_build.root_palette = build.root_palette;
            item_build.status_fill = build.status_fill;
            item_build.status_img = build.status_img;
            item_build.root_theme = build.root_theme;
            item_build.top_slot = build.top_slot;
            item_build.has_status = build.has_status;
            item_build.snap = build.snap;
            item_build.overlays = build.overlays;
            item_build.opacity = build.opacity;
            item_build.input = build.input;
            item_build.prefetch = build.prefetch;
            item_build.text_style = build.text_style;
            item_build.snack_host = build.snack_host;
            auto& memo = stored->memo;
            memo.ok = false;
            if (stamp) {
                if (!memo.watch) memo.watch = std::make_shared<detail::Signal>();
                memo.watch->parent = build.signal;
                memo.watch->dirty = false;
            }
            const bool animated = build.signal->recompose_on_frame;
            build.signal->recompose_on_frame = false;
            const auto layers = build.overlays ? build.overlays->size() : 0;
            const auto moving = build.moving_layers ? build.moving_layers->size() : 0;
            {
                Guard item_guard(item_build);
                if (stamp) detail::captureStateReads(memo.watch, [&] { compose_item(index); });
                else compose_item(index);
            }
            // Rows that animate, run side effects, open layers, or hold lists are rebuilt.
            memo.ok = stamp && !build.signal->recompose_on_frame && item_build.side_effects.empty() &&
                      layers == (build.overlays ? build.overlays->size() : 0) &&
                      moving == (build.moving_layers ? build.moving_layers->size() : 0) && !has_lazy(item);
            build.signal->recompose_on_frame = build.signal->recompose_on_frame || animated;
            if (memo.ok) {
                memo.stamp = stamp;
                memo.env = row_env(build);
                memo.palette = build.palette;
                memo.effects = item_build.effects;
                memo.backs = item_build.back_handlers;
                memo.tasks = item_build.tasks;
                memo.groups = item_build.task_groups;
                memo.vis_on = item_build.vis_on;
            }
            for (auto it = stored->slots.begin(); it != stored->slots.end();) {
                if (it->second->pass == item_build.pass) { ++it; continue; }
                it = stored->slots.erase(it);
            }
            build.back_handlers.insert(build.back_handlers.end(),
                                       item_build.back_handlers.begin(), item_build.back_handlers.end());
            build.vis_on |= item_build.vis_on;
            for (auto& effect : item_build.effects) build.effects.push_back(std::move(effect));
            for (auto& effect : item_build.side_effects) build.side_effects.push_back(std::move(effect));
            for (auto& task : item_build.tasks) build.tasks.push_back(std::move(task));
            for (auto& group : item_build.task_groups) build.task_groups.push_back(std::move(group));
            item_build.effects.clear();
            item_build.side_effects.clear();
            item_build.tasks.clear();
            item_build.task_groups.clear();
        }
        // Use the first rows' measured sizes to stop filling the initial
        // estimate. Layout corrects the window if the parent's bounds differ.
        probe = probe && !has_lazy(item);
        if (probe) {
            covered += build.measure(item, probe_w, node.full_item ? 1000000.f : probe_h).h;
            if (covered >= probe_h) {
                data->mounted_last = index + 1;
                break;
            }
            covered += data->gap;
        }
    }
}
void LazyColumn(const Modifier& modifier, const LazyListState& state,
                const std::function<void(LazyListScope&)>& content,
                float spacedBy, float contentPaddingStart, float contentPaddingEnd,
                bool reverseLayout, ListArrangement arrangement) {
    LazyListScope scope;
    if (content) content(scope);
    scope.compose(modifier, state, false, spacedBy, contentPaddingStart,
                  contentPaddingEnd, reverseLayout, arrangement);
}
void LazyRow(const Modifier& modifier, const LazyListState& state,
             const std::function<void(LazyListScope&)>& content,
             float spacedBy, float contentPaddingStart, float contentPaddingEnd,
             bool reverseLayout, ListArrangement arrangement) {
    LazyListScope scope;
    if (content) content(scope);
    scope.compose(modifier, state, true, spacedBy, contentPaddingStart,
                  contentPaddingEnd, reverseLayout, arrangement);
}
GridCells GridCells::Fixed(std::size_t count) {
    if (!count) throw std::invalid_argument("lazy grid requires a positive column count");
    return {count, 0};
}
GridCells GridCells::Adaptive(float minSize) {
    if (!std::isfinite(minSize) || minSize <= 0)
        throw std::invalid_argument("lazy grid requires a positive minimum cell size");
    return {0, minSize};
}
LazyGridState rememberLazyGridState(const std::string& key, std::size_t index, float offset) {
    if (key.empty()) throw std::invalid_argument("empty lazy grid state key");
    return rememberLazyListState("grid:" + key, index, offset);
}
void LazyGridScope::span_last(const ItemSpan& span) {
    if (span) providers.back().span = [span](std::size_t, std::size_t cols, std::size_t free) {
        return span({cols, free}).count;
    };
}
void LazyGridScope::full_row(const std::string& key, const Content& content) {
    LazyListScope::item(key, content);
    providers.back().full_row = true;
    full_rows.push_back(item_count - 1);
}
void LazyGridScope::item(const Content& content, const ItemSpan& span) {
    LazyListScope::item(content);
    span_last(span);
}
void LazyGridScope::item(const std::string& key, const Content& content, const ItemSpan& span) {
    LazyListScope::item(key, content);
    span_last(span);
}
void LazyGridScope::items(std::size_t count, const std::function<void(std::size_t)>& content,
                         const ItemsSpan& span) {
    items(count, content, {}, span);
}
void LazyGridScope::items(std::size_t count, const std::function<void(std::size_t)>& content,
                         const std::function<std::string(std::size_t)>& key, const ItemsSpan& span) {
    if (!count) return;
    LazyListScope::items(count, content, key);
    if (span) providers.back().span = [span](std::size_t index, std::size_t cols, std::size_t free) {
        return span(index, {cols, free}).count;
    };
}
void LazyGridScope::compose(const GridCells& columns, const Modifier& modifier,
                            const LazyGridState& state, float vert_gap, float horz_gap,
                            GridPadding pad, bool reverse) {
    valid(horz_gap, "lazy grid horizontal spacing");
    valid(pad.left, "lazy grid left padding");
    valid(pad.right, "lazy grid right padding");
    LazyListScope::compose(modifier, state, false, vert_gap, reverse ? pad.bottom : pad.top,
                           reverse ? pad.top : pad.bottom, reverse, ListArrangement::Start,
                           columns.count, columns.minimum, horz_gap, pad.left, pad.right);
}
void LazyVerticalGrid(const GridCells& columns, const Modifier& modifier, const LazyGridState& state,
                      const std::function<void(LazyGridScope&)>& content,
                      float vert_gap, float horz_gap, GridPadding pad, bool reverse) {
    LazyGridScope scope;
    if (content) content(scope);
    scope.compose(columns, modifier, state, vert_gap, horz_gap, pad, reverse);
}
void SideEffect(Action effect) { detail::side_effect(std::move(effect)); }
void DisposableEffect(const std::string& key, Action enter, Action leave) {
    detail::disposable_effect(key, std::move(enter), std::move(leave));
}
void BackHandler(Action handler, bool enabled) {
    detail::back_handler(enabled, std::move(handler));
}
void BackHandler(bool enabled, Action handler) {
    detail::back_handler(enabled, std::move(handler));
}
void LaunchedEffect(const std::string& key, Task task,
                    TaskCallback on_cancel, TaskErrorCallback on_error) {
    detail::launched_effect(key, std::move(task), std::move(on_cancel), std::move(on_error));
}
CoroutineScope rememberCoroutineScope(const std::string& key) {
    return detail::coroutine_group(key);
}
CoroutineScope rememberCoroutineScope() {
    return detail::coroutine_group({});
}
void Dialog(Action onDismiss, const Modifier& modifier, const Content& content) {
    layer(std::move(onDismiss), modifier, content, LayerPlace::Center);
}
void Fullscreen(Action onDismiss, const Modifier& modifier, const Content& content) {
    auto& build = context();
    const auto saved = build.window;
    build.window = build.full_window;
    try { layer(std::move(onDismiss), modifier, content, LayerPlace::Full); }
    catch (...) { build.window = saved; throw; }
    build.window = saved;
}
void FullscreenPaint(const Modifier& modifier, const Content& content) {
    auto& build = context();
    const auto saved = build.window;
    build.window = build.full_window;
    try {
        if (auto* node = layer({}, modifier.input(false), content, LayerPlace::Full)) node->passive = true;
    } catch (...) { build.window = saved; throw; }
    build.window = saved;
}
void DropdownMenu(bool expanded, Action onDismiss, const Modifier& modifier,
                  const Content& content, const std::string& anchor, bool from_top, MenuStyle style, Insets safe,
                  std::optional<Vec2> point) {
    if (!expanded) return;
    const bool glass = style == MenuStyle::Glass;
    const bool split = style == MenuStyle::Split;
    const auto mod = glass || split ? modifier.background({0, 0, 0, 0}) : modifier;
    if (auto* node = layer(std::move(onDismiss), mod, content, LayerPlace::Anchor, anchor)) {
        node->menu_top = from_top;
        node->glass = glass;
        node->split = split;
        node->menu_safe = safe;
        node->menu_at = point;
        if (glass || split) node->children.front().mod.elev = 0;
        // Leave the space between split panels available for outside dismissal.
        if (split) node->children.front().mod.hit_block = modifier.hit_block;
    }
}
void ModalBottomSheet(Action onDismiss, const Modifier& modifier, const Content& content,
                      const Content& handle, std::optional<SheetMotion> motion) {
    ModalBottomSheet(std::move(onDismiss), modifier, content, handle, motion, {});
}
void ModalBottomSheet(Action onDismiss, const Modifier& modifier, const Content& content,
                      const Content& handle, std::optional<SheetMotion> motion, Action onBack) {
    if (auto* node = layer(std::move(onDismiss), modifier, content, LayerPlace::Bottom, {}, handle)) {
        node->sheet_fx = motion;
        node->layer_back = std::move(onBack);
    }
}
void detail::snack_layer(const Modifier& modifier, const Content& content, double timeout, Action onDismiss) {
    if (auto* node = layer({}, modifier, content, LayerPlace::Snack)) {
        node->timeout = timeout;
        node->click = std::move(onDismiss);
    }
}

struct Engine::Impl {
    PaintCanvas canvas;
    Content content;
    Scheme colors = Scheme::light();
    Scheme displayed = colors;
    std::deque<Scheme> palettes{colors};
    Color status_fill = colors.surface;
    ImageBitmap status_img;
    bool has_status = false, settling = false, snap_fx = false;
    std::shared_ptr<detail::Signal> signal = std::make_shared<detail::Signal>();
    std::shared_ptr<detail::TaskClock> task_clock = std::make_shared<detail::TaskClock>();
    Slots slots;
    detail::Life life;
    Node root;
    std::deque<Node> overlays;
    std::vector<std::shared_ptr<MovingLayer>> moving_layers;
    std::unordered_map<std::string, Fx> effects;
    std::unordered_map<std::string, float> scrolls;
    std::unordered_map<std::string, Snack> snacks;
    int width = 0, height = 0;
    float density = 1, font_scale = 1;
    Insets safe;
    double now = 0, previous = -1;
    double event_at = -1;
    double moved_at = -1, raw_at = -1;
    std::string pressed, scroller, focused_text;
    std::string gest_id, drag_owner;
    Gestures gest_cb;
    struct DragOpt { std::string owner; Gestures events; };
    std::vector<DragOpt> drag_opts;
    std::vector<Sample> flick_pts;
    double flick_x = -1, flick_y = -1;
    std::shared_ptr<decltype(Gestures::track)> track_cb;
    std::function<void(float, Vec2, Vec2)> zoom_move;
    std::function<void(bool)> zoom_done;
    std::string xform_id;
    decltype(Gestures::transform) xform_cb;
    TransformAt xform_at{};
    Rect gest_box, gest_world;
    Rect press_box;
    std::optional<LayerPlace> press_layer;
    double gest_at = -1;
    bool gest_drag = false, gest_held = false, gest_twice = false, gest_skip = false;
    std::optional<std::size_t> press_block;
    struct TapWait {
        std::string id;
        Action click;
        Vec2 at;
        double due = -1;
    } tap_wait;
    float nest_last = 0, nest_sum = 0;
    bool nest_used = false;
    Action fling_stop;
    EditState edit;
    float edit_scroll = 0;
    std::uint64_t text_focus_request = 0;
    std::size_t select_anchor = 0;
    std::optional<TextCmd> text_cmd;
    double text_down = -1, caret_deadline = -1;
    double blink_at = -1, blink_due = -1;
    double tap_at = -1;
    Vec2 grip_off, tap_pos;
    Rect text_clip;
    TextTools tools;
    int text_handle = 0, menu_press = -1;
    bool text_pending = false, word_selected = false, text_menu_on = false;
    bool was_focus = false, double_tap = false;
    bool sel_handles = false, handle_moved = false;
    Vec2 start;
    float scroll_at = 0, drag_bias = 0;
    float drag_raw = 0, drag_draw = 0, drag_step = 0, drag_dir = 0;
    double drag_time = -1;
    bool dragging = false, moving = false, block_tap = false, slide_lock = false;
    bool drag_shown = false, timed = false, drag_horizontal = false, drag_reverse = false;
    bool layout_dirty = true, pos_dirty = true, cache_on = false, frames_dirty = false;
    bool vis_live = false;
    struct PaintWatch {
        bool live = false;
        std::optional<Color> status;
    };
    PaintWatch* watching = nullptr;
    std::vector<Sample> samples;
    Fling fling;

    explicit Impl(Canvas& target) : canvas(target) { root.id = "root"; }
    ~Impl() {
        life.clear(task_clock.get());
        task_clock->cancelAll();
    }

    void compose() {
        if (motion_note) motion_note("compose");
        Node next;
        next.id = "root"; next.mod = Modifier().fillMaxSize().clip();
        Slots staged = slots;
        for (auto& entry : staged) {
            if (entry.second->type() == typeid(detail::ScrollData)) {
                auto& scroll = std::static_pointer_cast<detail::Cell<detail::ScrollData>>(entry.second)->value;
                scroll.observe_value = scroll.observe_maximum = scroll.observe_scrolled = false;
            } else if (entry.second->type() == typeid(detail::LazyData)) {
                auto& list = std::static_pointer_cast<detail::Cell<detail::LazyData>>(entry.second)->value;
                list.observe_index = list.observe_offset = false;
            }
        }
        std::deque<Scheme> next_palettes{colors};
        std::deque<Node> next_layers;
        std::vector<std::shared_ptr<MovingLayer>> next_moving_layers;
        std::unordered_set<std::string> ids;
        Build build{};
        build.pass = next_pass();
        build.ids = &ids;
        build.measure = [this](Node& node, float w, float h) { return measure(node, w, h); };
        build.canvas = &canvas;
        build.node = &next; build.palettes = &next_palettes; build.slots = &staged;
        build.signal = signal; build.task_clock = task_clock; build.now = now;
        build.density = density;
        build.font_scale = font_scale;
        build.safe_top = safe.top;
        build.full_window = {width / density, height / density};
        build.window = {std::max(0.f, width / density - safe.left - safe.right),
                        std::max(0.f, height / density - safe.top - safe.bottom)};
        build.snap = settling;
        build.overlays = &next_layers;
        build.moving_layers = &next_moving_layers;
        build.last_root = &root;
        build.last_palettes = &palettes;
        build.reuse = cache_on && signal->only_scroll;
        signal->dirty = false;
        signal->only_scroll = true;
        signal->recompose_on_frame = false;
        try { Guard guard(build); if (content) content(); }
        catch (...) { mark_dirty(*signal); throw; }
        for (auto it = snacks.begin(); it != snacks.end();) {
            bool declared = std::any_of(next_layers.begin(), next_layers.end(), [&](const Node& node) {
                return node.place == LayerPlace::Snack && node.id == it->first;
            });
            if (!declared) it = snacks.erase(it); else ++it;
        }
        for (auto& node : next_layers) {
            if (node.place != LayerPlace::Snack) continue;
            auto& snack = snacks.emplace(node.id, Snack{now, -1, false}).first->second;
            snack.deadline = node.timeout < 0 ? -1 : snack.started + node.timeout;
            if (snack.expired) { node.exiting = true; node.mod.input_on = false; }
        }
        std::unordered_map<std::size_t, std::size_t> palette_map;
        for (auto old = overlays.begin(); old != overlays.end(); ++old) {
            if (ids.count(old->id)) continue;
            old->exiting = true; old->mod.input_on = false;
            remap(*old, palettes, next_palettes, palette_map);
            keep_ids(*old, ids);
            // A replacement dialog or sheet sits above the closing layer, even on later recompositions.
            const auto above = std::find_if(next_layers.begin(), next_layers.end(), [&](const Node& layer) {
                if (layer.exiting || layer.place == LayerPlace::Snack) return false;
                const auto prior = std::find_if(overlays.begin(), overlays.end(),
                    [&](const Node& active) { return active.id == layer.id; });
                return prior > old;
            });
            next_layers.insert(above, std::move(*old));
        }
        const auto retained = [&](const std::string& id) {
            return std::any_of(build.retained_scopes.begin(), build.retained_scopes.end(),
                [&](const std::string& scope) { return id.find(scope) != std::string::npos; });
        };
        for (auto it = staged.begin(); it != staged.end();) {
            if (it->second->pass != build.pass && !retained(it->first)) it = staged.erase(it); else ++it;
        }
        for (auto it = effects.begin(); it != effects.end();) {
            if (!ids.count(it->first) && !retained(it->first)) it = effects.erase(it); else ++it;
        }
        for (auto it = scrolls.begin(); it != scrolls.end();) {
            if (!ids.count(it->first) && !retained(it->first)) it = scrolls.erase(it); else ++it;
        }
        if (cache_on) {
            NodeMap index;
            index_text(root, index);
            reuse_text(next, index);
        }
        drop_seek(root, ids);
        for (auto& old : overlays) drop_seek(old, ids);
        root = std::move(next); slots = std::move(staged); overlays = std::move(next_layers);
        moving_layers = std::move(next_moving_layers);
        vis_live |= build.vis_on;
        palettes = std::move(next_palettes);
        displayed = palettes[build.root_palette];
        status_fill = build.has_status ? build.status_fill : displayed.surface;
        status_img = std::move(build.status_img);
        has_status = build.has_status;
        settling = false;
        cache_on = true;
        layout_dirty = true;
        if (!focused_text.empty()) {
            Node* field = find_all(focused_text);
            if (!field || active_all(focused_text, true) != field ||
                field->kind != Kind::TextField || !field->enabled) {
                clear_text_focus();
            } else {
                if (edit.value != field->text) {
                    edit.value = field->text;
                    edit.selection_start = edit.selection_end = edit.value.size();
                    edit.composing_start = edit.composing_end = 0;
                    blink_at = -1;
                }
                if (field->text_options.caret_at) {
                    const auto at = utf8_boundary(edit.value, *field->text_options.caret_at);
                    edit.selection_start = edit.selection_end = select_anchor = at;
                    edit.composing_start = edit.composing_end = 0;
                    sel_handles = text_menu_on = word_selected = false;
                    blink_at = -1;
                }
                edit.key = field->id;
                edit.max_chars = field->text_options.max_chars;
                edit.keyboard_type = field->text_options.keyboard_type;
                edit.ime_action = field->text_options.ime_action;
                edit.single_line = field->text_options.single_line;
                edit.read_only = field->text_options.read_only || !field->text_change;
                edit.show_ime = field->text_options.show_ime;
                edit.selection_start = utf8_boundary(edit.value, edit.selection_start);
                edit.selection_end = utf8_boundary(edit.value, edit.selection_end);
            }
        }
        if (!pressed.empty() && !ids.count(pressed)) pressed.clear();
        if (!pressed.empty() && !active_all(pressed)) pressed.clear();
        if (!gest_id.empty() && (!ids.count(gest_id) || !active_all(gest_id))) end_gest(true);
        if (!xform_id.empty() && (!ids.count(xform_id) || !active_all(xform_id))) end_xform(true);
        if (!tap_wait.id.empty() && (!ids.count(tap_wait.id) || !active_all(tap_wait.id))) tap_wait = {};
        if (!scroller.empty() && !ids.count(scroller)) scroller.clear();
        if (!fling.id.empty() && !ids.count(fling.id)) fling.id.clear();
        life.commit(build);
    }

    void end_ink(Node& node, float extent) {
        if (node.lazy && node.lazy->horizontal) return;
        node.ink_bot = extent;
        if (node.lazy) return;
        for (auto& child : node.children) end_ink(child, extent);
    }

    Size measure(Node& node, float limit_w, float limit_h) {
        const auto& mod = node.mod;
        float width_limit = mod.max_w >= 0 ? std::min(limit_w, mod.max_w) : limit_w;
        float height_limit = mod.max_h >= 0 ? std::min(limit_h, mod.max_h) : limit_h;
        float bound_w = mod.req_w >= 0 ? std::min(width_limit, std::max(mod.min_w, mod.req_w))
            : mod.fill_w ? std::min(width_limit, std::max(mod.min_w, limit_w * mod.fill_w_fraction)) : width_limit;
        float bound_h = mod.req_h >= 0 ? std::min(height_limit, std::max(mod.min_h, mod.req_h))
            : mod.fill_h ? std::min(height_limit, std::max(mod.min_h, limit_h * mod.fill_h_fraction)) : height_limit;
        float inner_w = std::max(0.f, bound_w - 2 * mod.pad_x);
        float inner_h = std::max(0.f, bound_h - 2 * mod.pad_y);
        float natural_w = 0, natural_h = 0;
        if (node.kind == Kind::Visibility) {
            if (!node.children.empty()) {
                auto size = measure(node.children.front(), inner_w, inner_h);
                natural_w = size.w;
                natural_h = size.h;
                node.visibility_height = std::max(0.f, node.visibility_height);
            }
        } else if (node.kind == Kind::Text) {
            const bool ellipsis = node.text_display.overflow == TextOverflow::Ellipsis;
            const float line_cap = ellipsis ? std::max(1.f, std::floor(inner_h / node.text_h)) : -1.f;
            if (node.wrap_w != inner_w || node.wrap_h != line_cap) {
                node.lines.clear();
                node.line_dirs.clear();
                const auto text = std::string_view(node.text);
                for (std::size_t start = 0; start != std::string_view::npos;) {
                    const auto [end, next] = para_end(text, start);
                    const auto para = text.substr(start, end - start);
                    const auto dir = canvas.textDir(para);
                    if (node.text_display.soft_wrap)
                        wrap(canvas, para, node.font, inner_w, node.weight, node.family, dir, node.lines);
                    else node.lines.emplace_back(para);
                    node.line_dirs.resize(node.lines.size(), dir);
                    start = next;
                }
                std::size_t count = node.lines.size();
                if (node.text_display.max_lines > 0)
                    count = std::min(count, static_cast<std::size_t>(node.text_display.max_lines));
                if (ellipsis) count = std::min(count, static_cast<std::size_t>(line_cap));
                bool truncated = count < node.lines.size();
                node.lines.resize(count);
                node.line_dirs.resize(count);
                if (ellipsis) {
                    const std::string mark = "…";
                    const float mark_width = canvas.measureFace(mark, node.font, node.weight, node.family).w;
                    for (std::size_t i = 0; i < count; ++i) {
                        auto& line = node.lines[i];
                        const auto dir = node.line_dirs[i];
                        if (!(truncated && i + 1 == count) &&
                            text_fits(canvas.measureFace(line, node.font, node.weight, node.family, dir).w,
                                      inner_w)) continue;
                        if (!text_fits(mark_width, inner_w)) { line.clear(); continue; }
                        while (!line.empty() && !text_fits(
                                canvas.measureFace(line + mark, node.font, node.weight, node.family, dir).w,
                                inner_w))
                            line.resize(detail::glyph_prev(line, line.size()));
                        line += mark;
                    }
                }
                node.leading.clear(); node.glyphs.clear(); node.line_widths.clear();
                for (std::size_t i = 0; i < node.lines.size(); ++i) {
                    const auto& line = node.lines[i];
                    const auto dir = node.line_dirs[i];
                    auto size = canvas.measureFace(line, node.font, node.weight, node.family, dir);
                    natural_w = std::max(natural_w, size.w);
                    node.line_widths.push_back(size.w);
                    node.leading.push_back((node.text_h - size.h) * .5f);
                    node.glyphs.push_back(canvas.boundsFace(line, node.font, node.weight, node.family, dir));
                }
                node.text_box = {natural_w, node.text_h * node.lines.size()};
                node.wrap_w = inner_w;
                node.wrap_h = line_cap;
            }
            natural_w = node.text_box.w;
            natural_h = node.text_box.h;
        } else if (node.kind == Kind::TextField) {
            wrap_field(canvas, node, std::max(0.f, inner_w - node.field_tail));
            const auto visible = std::min<std::size_t>(node.text_options.max_lines, node.field_rows.size());
            const auto& last = node.field_rows[visible - 1];
            const float text_w = pass_field(node) ? node.text_box.w :
                canvas.measure(node.text, node.font, node.weight).w;
            natural_w = std::max(text_w, canvas.measure(node.text_options.placeholder, node.font, node.weight).w);
            if (node.text_options.line_bg)
                natural_w = std::max(node.text_box.w,
                    canvas.measureFace(node.text_options.placeholder, node.font, node.weight, node.family, TextDir::Auto).w);
            natural_w = std::max(40.f, natural_w);
            const auto height = node.field_groups.empty() ? visible * node.text_h : last.top + last.height;
            natural_h = std::max({height, node.text_options.min_lines * node.text_h,
                                 node.text_options.min_height - 2 * mod.pad_y});
            if (has_label(node)) {
                natural_w = std::max(natural_w, canvas.measure(node.text_options.label, node.font, node.weight).w);
                natural_h = label_top + std::max(natural_h, 56.f - 2 * mod.pad_y);
            }
            natural_w += node.field_tail;
        } else if (node.kind == Kind::Image) {
            natural_w = node.intrinsic.w;
            natural_h = node.intrinsic.h;
        } else if (node.kind == Kind::NavItem) {
            node.glyphs = {canvas.textBounds(node.text, node.font, node.weight)};
            natural_w = std::max(64.f, canvas.measure(node.text, node.font, node.weight).w + 16);
            natural_h = 80;
        } else if (node.kind == Kind::IconBtn) { natural_w = 48; natural_h = 48; }
        else if (node.kind == Kind::Icon) { natural_w = node.font; natural_h = node.font; }
        else if (node.kind == Kind::Switch) { natural_w = 52; natural_h = 48; }
        else if (node.kind == Kind::Checkbox || node.kind == Kind::Radio) { natural_w = 48; natural_h = 48; }
        else if (node.kind == Kind::Slider) { natural_w = std::min(inner_w, 240.f); natural_h = 48; }
        else if (node.kind == Kind::LinearProgress) { natural_w = inner_w; natural_h = 4; }
        else if (node.kind == Kind::CircularProgress) { natural_w = 40; natural_h = 40; }
        else if (node.kind == Kind::Badge) {
            auto size = canvas.measure(node.text, node.font, FontWeight::Bold);
            natural_w = node.text.empty() ? 6 : std::max(16.f, size.w + 8);
            natural_h = node.text.empty() ? 6 : 16;
        } else if (node.kind == Kind::BadgedBox) {
            for (auto& child : node.children) {
                auto size = measure(child, inner_w, inner_h);
                if (child.mod.tag == "content") {
                    natural_w = std::max(natural_w, size.w);
                    natural_h = std::max(natural_h, size.h);
                }
            }
        }
        else if (node.kind == Kind::Divider) { natural_w = inner_w; natural_h = 1; }
        else if (node.kind == Kind::List) {
            float text_w = std::max(0.f, inner_w - 32);
            auto* leading = part(node, "leading");
            auto* trailing = part(node, "trailing");
            for (auto* side : {leading, trailing}) {
                if (!side) continue;
                measure(*side, text_w, inner_h);
                text_w = std::max(0.f, text_w - side->want.w - 16);
            }
            float text_h = 0;
            for (auto name : {"overline", "headline", "support"}) {
                if (auto* label = part(node, name)) text_h += measure(*label, text_w, inner_h).h;
            }
            auto* support = part(node, "support");
            bool three = support && (part(node, "overline") || wrapped(*support));
            bool two = support || part(node, "overline");
            node.gap = three ? 12 : 8;
            node.value = text_h;
            natural_h = std::max(three ? 88.f : two ? 72.f : 56.f, text_h + node.gap * 2);
            for (auto* side : {leading, trailing}) {
                if (!side) continue;
                float extra = touch(*side) ? 0.f : node.gap * 2;
                natural_h = std::max(natural_h, side->want.h + extra);
            }
            natural_w = inner_w;
        }
        else if (node.kind == Kind::EdgeList) {
            auto& list = node.children[0];
            const auto bar_h = measure(node.children[1], inner_w, inner_h).h;
            const auto top = std::max(0.f, bar_h - node.value);
            const auto bottom = measure(node.children[2], inner_w, inner_h - top).h;
            for (auto& child : list.children) {
                if (child.kind != Kind::LazyColumn) continue;
                child.ink_top = top;
                child.ink_bot = node.checked ? bottom : 0;
            }
            measure(list, inner_w, inner_h - top - bottom);
            if (node.children.size() > 3) measure(node.children[3], inner_w, std::max(0.f, inner_h - top - bottom));
        }
        else if (node.kind == Kind::LazyColumn || node.kind == Kind::LazyRow ||
                 node.kind == Kind::LazyGrid) {
            auto& state = *node.lazy;
            state.ink_start = state.reverse ? node.ink_bot : node.ink_top;
            state.ink_end = state.reverse ? node.ink_top : node.ink_bot;
            const std::size_t anchor = state.first;
            const auto anchor_line = state.grid && anchor < state.grid_lines.size()
                ? state.grid_lines[anchor] : 0;
            std::size_t line = anchor_line;
            float line_h = 0;
            auto finish_line = [&] {
                const float delta = line_h - state.line_sizes[line];
                state.line_sizes[line] = line_h;
                for (std::size_t i = line + 1; i < state.line_tree.size(); i += i & (~i + 1))
                    state.line_tree[i] += delta;
                if (line < anchor_line && delta != 0) {
                    state.position += delta;
                    state.apply_position = true;
                }
            };
            if (state.grid) {
                state.grid_width = inner_w;
                const float usable = std::max(0.f, inner_w - state.grid_left - state.grid_right);
                if (state.grid_min > 0) {
                    const double fit = (static_cast<double>(usable) + state.grid_hgap) /
                                       (static_cast<double>(state.grid_min) + state.grid_hgap);
                    const auto cols = static_cast<std::size_t>(
                        std::clamp(fit, 1., static_cast<double>(std::numeric_limits<int>::max())));
                    if (cols != state.grid_cols_count) mark_dirty(*signal, true);
                }
                if (state.grid_cols_count > 1)
                    state.grid_cell = std::max(0.f, (usable - state.grid_hgap * (state.grid_cols_count - 1)) /
                                                      state.grid_cols_count);
                else state.grid_cell = usable;
                if (!node.children.empty()) line = state.grid_lines[node.children.front().lazy_index];
            }
            float cross = 0;
            // A chat row can be taller than the viewport, especially with the IME open.
            const float item_h = node.full_item ? 1000000.f : inner_h;
            for (auto& child : node.children) {
                const auto index = child.lazy_index;
                float width = inner_w;
                if (state.grid) {
                    const auto cols = state.grid_spans[index];
                    width = state.grid_cell * cols + state.grid_hgap * (cols - 1);
                }
                Size size = measure(child, width, item_h);
                float main = state.horizontal ? size.w : size.h;
                auto found = state.measured.find(state.keys[index]);
                if (found == state.measured.end()) {
                    state.measured.emplace(state.keys[index], main);
                    state.measured_total += main;
                    ++state.measured_count;
                } else {
                    state.measured_total += main - found->second;
                    found->second = main;
                }
                float delta = lazy_update(state, index, main);
                if (state.grid) {
                    const auto next = state.grid_lines[index];
                    if (next != line) {
                        finish_line();
                        line = next;
                        line_h = 0;
                    }
                    line_h = std::max(line_h, main);
                } else if (index < anchor && delta != 0) {
                    state.position += delta;
                    state.apply_position = true;
                }
                cross = std::max(cross, state.horizontal ? size.h : size.w);
            }
            if (state.grid && !node.children.empty()) finish_line();
            if (state.measured_count)
                state.average = static_cast<float>(state.measured_total / state.measured_count);
            const float extent = lazy_length(state);
            state.viewport = state.horizontal ? inner_w : inner_h;
            state.maximum = std::max(0.f, extent - state.viewport);
            if (state.request) {
                // Estimates can make an unmeasured list appear too short to scroll.
                state.position = req_pos(state);
                state.apply_position = true;
            }
            lazy_scroll(state, static_cast<float>(state.position));
            if (state.request) {
                // Correct the estimate when measurement exposes unmounted rows on the start side.
                const float begin = static_cast<float>(state.position) - state.ink_start;
                state.request = lazy_at(state, begin) < state.mounted_first;
                if (state.request) mark_dirty(*signal, true);
            }
            if (!state.prefetch && state.grid) {
                const auto [first, last] = lazy_window(state, static_cast<float>(state.position), state.viewport, 0);
                if (first < state.mounted_first || last > state.mounted_last) mark_dirty(*signal, true);
            } else if (!state.keys.empty() &&
                       (!state.prefetch || node.edge_body || state.ink_start > 0 || state.ink_end > 0)) {
                const float at = static_cast<float>(state.position);
                const auto first = lazy_at(state, at - state.ink_start);
                const float end = at + state.viewport + state.ink_end;
                const bool need_end = state.mounted_last < state.keys.size() &&
                    (state.prefetch || state.mounted_last < first + lazy_limit) &&
                    ((!state.prefetch && first >= state.mounted_last) || end > lazy_start(state, state.mounted_last));
                if (first < state.mounted_first || need_end) mark_dirty(*signal, true);
            }
            node.extent = extent;
            if (state.horizontal) {
                natural_w = std::min(inner_w, extent);
                natural_h = cross;
            } else {
                natural_w = state.grid ? inner_w : cross;
                natural_h = std::min(inner_h, extent);
            }
        }
        else if (node.under_end) {
            auto& panel = node.children[0];
            auto& footer = node.children[1];
            const auto foot = measure(footer, inner_w, inner_h);
            // Extend paint clips and lazy mounting, leaving layout and hit clips intact.
            end_ink(panel, foot.h);
            const auto pane = measure(panel, inner_w, std::max(0.f, inner_h - foot.h));
            natural_w = std::max(pane.w, foot.w);
            natural_h = pane.h + foot.h;
        }
        else if (column(node) || row(node)) {
            bool vertical = column(node);
            float fixed = node.children.empty() ? 0 : node.gap * (node.children.size() - 1);
            float flex = 0;
            float main_limit = vertical ? inner_h : inner_w;
            const bool scrolls_main_axis = mod.scroll && (vertical != mod.scroll_horizontal);
            if (scrolls_main_axis) main_limit = 1000000;
            bool use_flex = !scrolls_main_axis;
            for (auto& child : node.children) {
                flex += child.mod.flex;
                if (use_flex && child.mod.flex > 0) continue;
                auto size = measure(child, inner_w, vertical ? main_limit : inner_h);
                fixed += vertical ? size.h : size.w;
            }
            float remain = std::max(0.f, main_limit - fixed);
            for (auto& child : node.children) {
                if (use_flex && child.mod.flex > 0) {
                    float share = remain * child.mod.flex / flex;
                    auto size = measure(child, vertical ? inner_w : share, vertical ? share : inner_h);
                    if (child.mod.flex_fill) {
                        if (vertical) size.h = share; else size.w = share;
                    }
                    child.want = size;
                }
                if (vertical) { natural_w = std::max(natural_w, child.want.w); natural_h += child.want.h; }
                else { natural_w += child.want.w; natural_h = std::max(natural_h, child.want.h); }
            }
            if (!node.children.empty()) {
                if (vertical) natural_h += node.gap * (node.children.size() - 1);
                else natural_w += node.gap * (node.children.size() - 1);
            }
        } else {
            for (auto& child : node.children) {
                auto size = measure(child, inner_w, inner_h);
                natural_w = std::max(natural_w, size.w); natural_h = std::max(natural_h, size.h);
            }
        }
        if (!node.lazy)
            node.extent = mod.scroll_horizontal ? natural_w : natural_h;
        natural_w += 2 * mod.pad_x; natural_h += 2 * mod.pad_y;
        if (node.kind == Kind::Button) { natural_w = std::max(natural_w, 64.f); natural_h = std::max(natural_h, 48.f); }
        natural_w = std::max(mod.min_w, natural_w);
        natural_h = std::max(mod.min_h, natural_h);
        float width = mod.req_w >= 0 || mod.fill_w ? bound_w : std::min(bound_w, natural_w);
        float height = mod.req_h >= 0 || mod.fill_h ? bound_h : std::min(bound_h, natural_h);
        if (mod.aspect_ratio > 0 && !(mod.req_w >= 0 && mod.req_h >= 0)) {
            const float ratio = mod.aspect_ratio;
            if (mod.req_w >= 0) {
                width = bound_w;
                height = clamp(width / ratio, mod.min_h, bound_h);
            } else if (mod.req_h >= 0) {
                height = bound_h;
                width = clamp(height * ratio, mod.min_w, bound_w);
            } else {
                if (mod.aspect_height_first) {
                    height = std::max(mod.min_h, std::min(height, bound_h));
                    width = height * ratio;
                } else {
                    width = std::max(mod.min_w, std::min(width, bound_w));
                    height = width / ratio;
                }
                if (width > bound_w || height > bound_h) {
                    const float fit = std::min(
                        bound_w / std::max(width, .0001f),
                        bound_h / std::max(height, .0001f));
                    width *= fit;
                    height *= fit;
                }
                width = std::max(mod.min_w, width);
                height = std::max(mod.min_h, height);
            }
        }
        if (node.kind == Kind::Visibility) {
            node.visibility_height = std::max(0.f, std::min(1.f, node.visibility_height));
            node.visibility_extent = std::max(0.f, height - 2 * mod.pad_y);
            height = node.visibility_content
                ? node.visibility_extent * node.visibility_height + 2 * mod.pad_y : 0;
        }
        node.want = {std::max(0.f, width), std::max(0.f, height)};
        return node.want;
    }

    Vec2 text_pos(const Node& node, std::size_t line) const {
        float width = node.line_widths[line];
        float inner_width = std::max(0.f, node.box.w - 2 * node.mod.pad_x);
        const bool rtl = node.line_dirs[line] == TextDir::Rtl;
        float align = node.text_display.align == TextAlign::Center ? (inner_width - width) * .5f :
                      ((node.text_display.align == TextAlign::End) != rtl ? inner_width - width : 0.f);
        return {node.box.x + node.mod.pad_x + align,
                node.box.y + node.mod.pad_y + node.text_h * line + node.leading[line]};
    }

    Rect ink_box(const Node& node) const {
        if (node.mod.opacity <= 0) return {};
        Rect result;
        if (node.mod.fill.a > 0 || node.mod.brush) result = node.box;
        if (node.kind == Kind::Text) {
            for (std::size_t i = 0; i < node.lines.size(); ++i) {
                Rect ink = node.glyphs[i];
                Vec2 origin = text_pos(node, i);
                ink.x += origin.x; ink.y += origin.y;
                result = unite(result, ink);
            }
        } else if (node.kind == Kind::Surface || node.kind == Kind::Card ||
                   node.kind == Kind::Button || node.kind == Kind::Switch || node.kind == Kind::Checkbox ||
                   node.kind == Kind::Radio || node.kind == Kind::LinearProgress || node.kind == Kind::CircularProgress ||
                   node.kind == Kind::Badge || node.kind == Kind::Slider || node.kind == Kind::Divider || node.kind == Kind::Icon ||
                   node.kind == Kind::IconBtn || node.kind == Kind::NavItem ||
                   (node.kind == Kind::Image && node.image_tint.a > 0 && !node.bitmap.empty())) {
            result = face(node);
        }
        for (const auto& child : node.children) result = unite(result, ink_box(child));
        if (node.mod.clipped || node.mod.scroll || node.kind == Kind::Visibility)
            result = intersect(result, node.box);
        return result;
    }

    void shift(Node& node, float x, float y) {
        node.box.x += x; node.box.y += y;
        node.paint_box.x += x; node.paint_box.y += y;
        for (auto& child : node.children) shift(child, x, y);
    }

    void reveal_edit(Node& node, float viewport) {
        auto& state = *node.mod.scroll_data;
        const bool reveal = viewport < state.view_h || state.focus_id != focused_text;
        state.view_h = viewport;
        state.focus_id = focused_text;
        if (!reveal || focused_text.empty() || viewport <= 0) return;
        const auto* field = find(node, focused_text);
        if (!field || field->box.h <= 0) return;
        const float top = node.box.y + node.mod.pad_y;
        const float bottom = top + viewport - std::min(viewport, field->box.h);
        const float field_y = field->box.y;
        auto& scroll = scrolls.at(node.id);
        const float next = clamp(scroll + field_y - clamp(field_y, top, bottom), 0, state.maximum);
        if (std::abs(scroll - next) < .01f) return;
        for (auto& child : node.children) shift(child, 0, scroll - next);
        scroll = next;
        sync_scroll(node, scroll, state.maximum);
    }

    static float align_x(Alignment alignment) {
        switch (alignment) {
            case Alignment::TopCenter: case Alignment::Center: case Alignment::BottomCenter:
            case Alignment::CenterHorizontally: return .5f;
            case Alignment::TopEnd: case Alignment::CenterEnd: case Alignment::BottomEnd: return 1.f;
            default: return 0.f;
        }
    }
    void arrange(Node& node, float x, float y) {
        if (node.moving_layer && !node.moving_layer->window) x += node.moving_layer->placement.x;
        node.box = {x + node.mod.shift_x, y + node.mod.shift_y, node.want.w, node.want.h};
        float left = node.box.x + node.mod.pad_x, top = node.box.y + node.mod.pad_y;
        float inner_w = std::max(0.f, node.box.w - 2 * node.mod.pad_x);
        float inner_h = std::max(0.f, node.box.h - 2 * node.mod.pad_y);
        if (node.kind == Kind::EdgeList) {
            auto& top_bar = node.children[1];
            auto& bottom = node.children[2];
            arrange(node.children[0], left, top + std::max(0.f, top_bar.want.h - node.value));
            arrange(top_bar, left, top);
            arrange(bottom, left, top + inner_h - bottom.want.h);
            if (node.children.size() > 3) {
                auto& actions = node.children[3];
                arrange(actions, left, bottom.box.y - actions.want.h);
            }
            return;
        }
        if (node.mod.scroll) {
            const auto initial = node.lazy ? static_cast<float>(node.lazy->position) :
                node.mod.scroll_data ? node.mod.scroll_data->value : 0.f;
            auto inserted = scrolls.emplace(node.id, initial);
            float& scroll = inserted.first->second;
            if (node.mod.scroll_data && node.mod.scroll_data->request) {
                scroll = *node.mod.scroll_data->request;
                node.mod.scroll_data->request.reset();
            }
            const bool horizontal = node.lazy ? node.lazy->horizontal : node.mod.scroll_horizontal;
            float viewport = horizontal ? inner_w : inner_h;
            if (node.lazy) {
                node.lazy->viewport = viewport;
                if (node.lazy->apply_position) {
                    scroll = static_cast<float>(node.lazy->position);
                    node.lazy->apply_position = false;
                }
            }
            float maximum = std::max(0.f, node.extent - viewport);
            scroll = clamp(scroll, 0, maximum);
            sync_scroll(node, scroll, maximum);
            if (node.lazy) {
                lazy_scroll(*node.lazy, scroll);
                for (auto& child : node.children) {
                    const auto index = child.lazy_index;
                    float start = lazy_start(*node.lazy, index);
                    if (horizontal) {
                        float child_x = node.lazy->reverse
                            ? left + inner_w - start - child.want.w + scroll
                            : left + start - scroll;
                        float child_y = top;
                        arrange(child, child_x, child_y);
                    } else if (node.lazy->grid) {
                        const auto& grid = *node.lazy;
                        const float child_x = left + grid.grid_left +
                            grid.grid_cols[index] * (grid.grid_cell + grid.grid_hgap);
                        const float child_y = grid.reverse
                            ? top + inner_h - start - grid.line_sizes[grid.grid_lines[index]] + scroll
                            : top + start - scroll;
                        arrange(child, child_x, child_y);
                    } else {
                        float child_x = left;
                        float child_y = node.lazy->reverse
                            ? top + inner_h - start - child.want.h + scroll
                            : top + start - scroll;
                        arrange(child, child_x, child_y);
                    }
                }
                return;
            }
            if (horizontal) left -= scroll;
            else top -= scroll;
        }
        if (node.kind == Kind::List) {
            auto* leading = part(node, "leading");
            auto* trailing = part(node, "trailing");
            float text_x = left + 16 + (leading ? leading->want.w + 16 : 0);
            float text_y = node.gap == 12 ? top + 12 : top + (inner_h - node.value) / 2;
            for (auto name : {"overline", "headline", "support"}) {
                if (auto* label = part(node, name)) {
                    arrange(*label, text_x, text_y); text_y += label->want.h;
                }
            }
            for (auto* side : {leading, trailing}) {
                if (!side) continue;
                float side_x = side == leading ? left + 16 : left + inner_w - 16 - side->want.w;
                float side_y = node.gap == 12 ? top + 12 : top + (inner_h - side->want.h) / 2;
                arrange(*side, side_x, side_y);
            }
            return;
        }
        if (node.kind == Kind::Visibility) {
            if (!node.children.empty()) {
                auto& child = node.children.front();
                const float origin = node.vis_bottom ? top + inner_h - child.want.h : top;
                arrange(child, left, origin + node.visibility_slide * node.visibility_extent);
            }
            return;
        }
        if (node.kind == Kind::Button) {
            float total = node.children.empty() ? 0 : node.gap * (node.children.size() - 1);
            for (const auto& child : node.children) total += child.want.w;
            left += (inner_w - total) / 2;
        }
        const bool vertical = column(node);
        const bool linear = node.kind == Kind::Column || node.kind == Kind::Row || node.kind == Kind::Card;
        float main_cursor = vertical ? top : left;
        float extra_gap = 0;
        if (linear && !node.children.empty()) {
            float children_size = 0;
            for (const auto& child : node.children)
                children_size += vertical ? child.want.h : child.want.w;
            const float available = vertical ? inner_h : inner_w;
            const float free = std::max(0.f, available - children_size - node.gap * (node.children.size() - 1));
            switch (node.arrangement.mode) {
                case Arrangement::Mode::Center: main_cursor += free * .5f; break;
                case Arrangement::Mode::End: main_cursor += free; break;
                case Arrangement::Mode::SpaceBetween:
                    if (node.children.size() > 1) extra_gap = free / (node.children.size() - 1);
                    break;
                case Arrangement::Mode::SpaceEvenly:
                    extra_gap = free / (node.children.size() + 1);
                    main_cursor += extra_gap;
                    break;
                case Arrangement::Mode::SpaceAround:
                    extra_gap = free / node.children.size();
                    main_cursor += extra_gap * .5f;
                    break;
                case Arrangement::Mode::Start: break;
            }
        }
        auto alignment_y = [](Alignment alignment) {
            switch (alignment) {
                case Alignment::CenterStart: case Alignment::Center: case Alignment::CenterEnd:
                case Alignment::CenterVertically: return .5f;
                case Alignment::BottomStart: case Alignment::BottomCenter: case Alignment::BottomEnd: return 1.f;
                default: return 0.f;
            }
        };
        for (auto& child : node.children) {
            float child_x = left, child_y = top;
            if (node.kind == Kind::BadgedBox && child.mod.tag == "badge") {
                child_x = node.box.x + node.box.w - child.want.w * .5f;
                child_y = node.box.y - child.want.h * .5f;
                arrange(child, child_x, child_y);
                continue;
            }
            if (linear) {
                if (vertical) child_y = main_cursor;
                else child_x = main_cursor;
            }
            if (node.explicit_alignment || child.mod.align_set) {
                const Alignment alignment = child.mod.align_set ? child.mod.child_alignment : node.alignment;
                if (node.kind == Kind::Column || node.kind == Kind::Card)
                    child_x += std::max(0.f, inner_w - child.want.w) * align_x(alignment);
                else if (node.kind == Kind::Row)
                    child_y += std::max(0.f, inner_h - child.want.h) * alignment_y(alignment);
                else {
                    child_x += std::max(0.f, inner_w - child.want.w) * align_x(alignment);
                    child_y += std::max(0.f, inner_h - child.want.h) * alignment_y(alignment);
                }
            } else {
                if (row(node) || (node.mod.centered && !column(node))) child_y += (inner_h - child.want.h) / 2;
                if (node.mod.centered && !row(node)) child_x += (inner_w - child.want.w) / 2;
            }
            arrange(child, child_x, child_y);
            if (linear) main_cursor += (vertical ? child.want.h : child.want.w) + node.gap + extra_gap;
            else if (column(node)) top += child.want.h + node.gap;
            else if (row(node)) left += child.want.w + node.gap;
        }
        if (node.mod.reveal_focus && !node.mod.scroll_horizontal) reveal_edit(node, inner_h);
        if (node.kind == Kind::Button) {
            Rect ink;
            for (const auto& child : node.children) ink = unite(ink, ink_box(child));
            if (ink.w > 0 && ink.h > 0) {
                // Glyph bearings and font ascent are not visible label bounds.
                Rect pill = face(node);
                float dx = pill.x + pill.w * .5f - ink.x - ink.w * .5f;
                float dy = pill.y + pill.h * .5f - ink.y - ink.h * .5f;
                for (auto& child : node.children) shift(child, dx, dy);
            }
        }
    }

    void text_offset(Node& node) {
        if (node.kind == Kind::TextField) {
            node.text_shift_x = node.text_shift_y = 0;
            if (node.id == focused_text && !node.lines.empty()) {
                if (edit.selection_start == edit.selection_end && edit.composing_start == edit.composing_end)
                    edit.selection_start = edit.selection_end = field_edge(node, edit.selection_end, true);
                auto caret = field_pos(canvas, node, edit.selection_end);
                const float inner_w = std::max(0.f, node.box.w - 2 * node.mod.pad_x - node.field_tail);
                if (node.text_options.single_line && caret.second > inner_w - 2)
                    node.text_shift_x = caret.second - std::max(0.f, inner_w - 2);
                else if (node.text_options.single_line && caret.second < node.text_shift_x + 2)
                    node.text_shift_x = std::max(0.f, caret.second - 2);
                if (!node.text_options.single_line) {
                    const auto inner_h = field_area(node).h;
                    const auto& row = node.field_rows[caret.first];
                    const auto line_y = row.top;
                    const auto max_y = std::max(0.f, node.text_box.h - inner_h);
                    const auto end = std::min(line_y, max_y);
                    const auto start = std::clamp(line_y + row.height - inner_h, 0.f, end);
                    edit_scroll = std::clamp(edit_scroll, start, end);
                    node.text_shift_y = edit_scroll;
                }
            }
        }
        for (auto& child : node.children) text_offset(child);
    }

    Rect draw_box(const Node& node) const {
        return {node.box.x, node.box.y - node.ink_top, node.box.w,
                node.box.h + node.ink_top + node.ink_bot};
    }

    bool ink_clip(const Node& node) const {
        return node.mod.clipped || node.mod.scroll || node.kind == Kind::TextField ||
            node.kind == Kind::Visibility ||
            (node.kind == Kind::Text && node.text_display.overflow != TextOverflow::Visible &&
             (node.text_box.w > node.box.w - 2 * node.mod.pad_x ||
              node.text_box.h > node.box.h - 2 * node.mod.pad_y));
    }

    void ink_runs(const Node& node, Color inherited, std::optional<Rect> clip, TextInk& result) const {
        const float alpha = node.mod.opacity;
        if (alpha <= 0) return;
        if (ink_clip(node)) clip = clip ? intersect(*clip, draw_box(node)) : draw_box(node);
        const auto ink = (node.mod.ink.a < 0 ? inherited : node.mod.ink).opacity(alpha);
        if (node.kind == Kind::Text) {
            const auto color = node.ink.a < 0 ? ink : node.ink.opacity(alpha);
            for (std::size_t i = 0; i < node.lines.size(); ++i) {
                const auto at = text_pos(node, i);
                const auto& glyphs = node.glyphs[i];
                Rect box{glyphs.x + at.x, glyphs.y + at.y, glyphs.w, glyphs.h};
                if (clip) box = intersect(box, *clip);
                if (box.w <= 0 || box.h <= 0) continue;
                result.box = unite(result.box, box);
                result.runs.push_back({at, node.lines[i], clip, node.font, color,
                                       node.weight, node.family, node.line_dirs[i]});
            }
        }
        for (const auto& child : node.children)
            ink_runs(child, child.palette == node.palette ? ink : palettes[child.palette].onSurface, clip, result);
    }

    PaintPos paint_pos(const Node& node) const {
        const auto& box = node.box;
        const float scale = node.mod.magnify;
        const float part = node.mod.from_part;
        PaintPos pos{scale, scale, (box.x + box.w * .5f) * (1 - scale), (box.y + box.h * .5f) * (1 - scale)};
        if (part <= 0 || box.w <= 0 || box.h <= 0) return pos;
        const auto& start = node.mod.from_box;
        const float sx = 1 + (start.w / box.w - 1) * part;
        const float sy = 1 + (start.h / box.h - 1) * part;
        return {pos.sx * sx, pos.sy * sy,
                pos.x * sx + (1 - sx) * box.x + (start.x - box.x) * part,
                pos.y * sy + (1 - sy) * box.y + (start.y - box.y) * part};
    }

    Rect cache_paint(Node& node) {
        Rect box = node.kind == Kind::Text && node.text_display.overflow == TextOverflow::Visible
            ? ink_box(node) : draw_box(node);
        float spread = node.mod.elev > 0 ? 3 + node.mod.elev * 3 : 0;
        if (spread > 0) box = {box.x - spread, box.y - spread, box.w + 2 * spread, box.h + 2 * spread};
        for (auto& child : node.children) box = unite(box, cache_paint(child));
        if (node.mod.clipped || node.mod.scroll || node.kind == Kind::Visibility)
            box = intersect(box, draw_box(node));
        node.paint_box = box;
        const auto pos = paint_pos(node);
        return pos ? pos.map(box) : box;
    }

    void layout() {
        if (frames_dirty) {
            for (const auto& layer : moving_layers) layer->invalidate();
            frames_dirty = false;
        }
        if (layout_dirty) {
            float w = std::max(0.f, width / density - safe.left - safe.right);
            float h = std::max(0.f, height / density - safe.top - safe.bottom);
            measure(root, w, h);
            layout_dirty = false; pos_dirty = true;
        }
        if (pos_dirty) {
            arrange(root, safe.left, safe.top);
            text_offset(root);
            cache_paint(root);
            overlays.erase(std::remove_if(overlays.begin(), overlays.end(), [&](const Node& layer) {
                if (!layer.exiting || layer.place != LayerPlace::Anchor || layer.anchor.empty()) return false;
                // A menu leaving with its scene must not shield the incoming scene's controls.
                if (auto* anchor = find(root, layer.anchor, true)) return !active(root, anchor->id);
                return !find_all(layer.anchor, true);
            }), overlays.end());
            for (auto& overlay : overlays) {
                auto& body = overlay.children.front();
                const bool full = overlay.place == LayerPlace::Full ||
                    (overlay.place == LayerPlace::Bottom && overlay.sheet_fx && overlay.sheet_fx->edge_to_edge);
                Rect region = full ? Rect{0, 0, width / density, height / density} : root.box;
                if (overlay.place == LayerPlace::Anchor) {
                    const auto& inset = overlay.menu_safe;
                    region = intersect(region, {inset.left, inset.top,
                        std::max(0.f, width / density - inset.left - inset.right),
                        std::max(0.f, height / density - inset.top - inset.bottom)});
                }
                float edge = full ? 0.f : overlay.place == LayerPlace::Center ? 24.f : overlay.split ? 6.f : 8.f;
                float max_w = full || overlay.split ? region.w : overlay.place == LayerPlace::Bottom ? 640.f :
                              overlay.place == LayerPlace::Center ? 560.f :
                              overlay.place == LayerPlace::Snack ? 560.f : 280.f;
                float limit = std::max(0.f, region.w - (overlay.place == LayerPlace::Bottom ? 0 : edge * 2));
                const float margin = overlay.place == LayerPlace::Bottom && overlay.sheet_fx &&
                    overlay.sheet_fx->fill_window ? 0.f : edge;
                measure(body, std::min(max_w, limit), std::max(0.f, region.h - margin * 2));
                overlay.want = {region.w, region.h};
                arrange(overlay, region.x, region.y);
                text_offset(overlay);
                float x = region.x + (region.w - body.want.w) / 2;
                float y = region.y + (region.h - body.want.h) / 2;
                if (overlay.place == LayerPlace::Bottom) y = region.y + region.h - body.want.h;
                if (overlay.place == LayerPlace::Snack) {
                    float bottom = root.box.y + root.box.h;
                    if (!overlay.anchor.empty()) {
                        auto* host = find(root, overlay.anchor);
                        auto* slot = host ? part(*host, "content") : nullptr;
                        if (slot) bottom = std::min(bottom, slot->box.y + slot->box.h);
                    }
                    y = std::max(root.box.y + edge, bottom - body.want.h - edge);
                }
                if (overlay.place == LayerPlace::Anchor) {
                    auto* anchor = overlay.anchor.empty() ? nullptr : find_all(overlay.anchor, true);
                    if (anchor) overlay.menu_seed = anchor->box;
                    x = anchor ? anchor->box.x : region.x + region.w - body.want.w - edge;
                    const float align = body.mod.align_set ? align_x(body.mod.child_alignment) : 0;
                    if (anchor) {
                        const float trailing = anchor->box.x + anchor->box.w - body.want.w;
                        if (align == 1 || (!body.mod.align_set && x + body.mod.shift_x + body.want.w > region.x + region.w - edge &&
                                    trailing + body.mod.shift_x >= region.x + edge)) x = trailing;
                    }
                    y = anchor ? anchor->box.y + (overlay.menu_top ? 0 : anchor->box.h) : region.y + edge;
                    if (overlay.menu_at) {
                        const float tail = std::min(24.f, body.want.w * .5f);
                        x = overlay.menu_at->x - tail - align * (body.want.w - 2 * tail) + body.mod.shift_x;
                        y = overlay.menu_at->y + body.mod.shift_y;
                    } else {
                        x += body.mod.shift_x;
                        y += body.mod.shift_y;
                        if (anchor && y + body.want.h > region.y + region.h - edge)
                            y = anchor->box.y - body.want.h - body.mod.shift_y;
                    }
                    x = clamp(x, region.x + edge, std::max(region.x + edge, region.x + region.w - body.want.w - edge));
                    y = clamp(y, region.y + edge, std::max(region.y + edge, region.y + region.h - body.want.h - edge));
                    shift(body, x - body.box.x, y - body.box.y);
                } else {
                    shift(body, x - body.box.x + body.mod.shift_x, y - body.box.y + body.mod.shift_y);
                }
                cache_paint(overlay);
            }
            pos_dirty = false;
        }
    }

    Node* find(Node& node, const std::string& id, bool tag = false) {
        if (node.id == id || (tag && node.mod.tag == id)) return &node;
        for (auto& child : node.children) if (auto* result = find(child, id, tag)) return result;
        return nullptr;
    }

    Node* active(Node& node, const std::string& id) {
        if (!node.mod.input_on || !node.enabled || !node.mod.click_on) return nullptr;
        if (node.id == id) return &node;
        for (auto& child : node.children) if (auto* found = active(child, id)) return found;
        return nullptr;
    }

    Node* find_all(const std::string& id, bool tag = false) {
        for (auto it = overlays.rbegin(); it != overlays.rend(); ++it)
            if (auto* node = find(*it, id, tag)) return node;
        return find(root, id, tag);
    }
    Node* active_all(const std::string& id, bool for_text = false) {
        for (auto it = overlays.rbegin(); it != overlays.rend(); ++it) {
            if (it->passive) continue;
            // Closing layers keep shielding touches while text focus returns below.
            if (for_text && it->exiting) continue;
            if (auto* found = active(*it, id)) return found;
            if (it->place != LayerPlace::Snack &&
                !(for_text && it->children.front().mod.preserve_focus)) return nullptr;
        }
        return active(root, id);
    }

    Node* gest_for(Node& node, const std::string& id, Node* parent, bool zoom_only) {
        if (!node.mod.input_on || !node.enabled || !node.mod.click_on) return nullptr;
        const auto& events = node.mod.gesture;
        if (zoom_only ? static_cast<bool>(events.zoom) :
            events.tap || events.hold || events.twice || events.drag || events.pan || events.zoom ||
            events.press || events.track || events.transform || events.press_at)
            parent = &node;
        if (node.id == id) return parent;
        for (auto& child : node.children)
            if (auto* found = gest_for(child, id, parent, zoom_only)) return found;
        return nullptr;
    }

    Node* gest_for(const std::string& id, bool zoom_only = false) {
        for (auto it = overlays.rbegin(); it != overlays.rend(); ++it) {
            if (it->passive) continue;
            if (auto* found = gest_for(*it, id, nullptr, zoom_only)) return found;
            if (it->place != LayerPlace::Snack) return nullptr;
        }
        return gest_for(root, id, nullptr, zoom_only);
    }

    bool gest_path(Node& node, const std::string& id, std::vector<Node*>& path) {
        if (!node.mod.input_on || !node.enabled || !node.mod.click_on) return false;
        if (node.id == id || std::any_of(node.children.begin(), node.children.end(),
            [&](Node& child) { return gest_path(child, id, path); })) {
            path.push_back(&node);
            return true;
        }
        return false;
    }

    static void copy_drag(Gestures& into, const Gestures& from) {
        into.drag = from.drag;
        into.pan = from.pan;
        into.drag_end = from.drag_end;
        into.pan_end = from.pan_end;
        into.pan_slop = from.pan_slop;
        into.pan_y = from.pan_y;
        into.drag_when = from.drag_when;
        into.drag_fling = from.drag_fling;
    }

    Gestures gest_mix(const std::string& id, const Node* hit, std::string& drag) {
        std::vector<Node*> path;
        for (auto it = overlays.rbegin(); it != overlays.rend(); ++it) {
            if (it->passive) continue;
            if (gest_path(*it, id, path)) break;
            if (it->place != LayerPlace::Snack) return {};
        }
        if (path.empty()) gest_path(root, id, path);
        Gestures events;
        for (auto it = path.rbegin(); it != path.rend(); ++it) {
            const auto& node = **it;
            const auto& local = node.mod.gesture;
            if (local.tap) { events.tap = local.tap; events.twice = local.twice; }
            else if (local.twice) events.twice = local.twice;
            if (local.hold && (!local.hold_self || hit == &node)) {
                events.hold = local.hold;
                events.hold_move = local.hold_move;
                events.hold_ms = local.hold_ms;
                events.hold_up = local.hold_up;
                events.hold_scroll = local.hold_scroll;
            }
            if ((local.drag || local.pan) && !(local.drag_when && hit && hit->kind == Kind::Slider) &&
                (!local.drag_from || local.drag_from({node.box, start}))) {
                if (!local.drag_when) drag_opts.clear();
                else if (events.drag || events.pan) {
                    DragOpt prior{drag, {}};
                    copy_drag(prior.events, events);
                    drag_opts.push_back(std::move(prior));
                }
                copy_drag(events, local);
                drag = node.id;
            }
            if (local.press) events.press = local.press;
            if (local.press_at && hit == &node) events.press_at = [press = local.press_at, box = node.box](TouchAt at) {
                press({box, at.at, at.time});
            };
            if (local.release) events.release = local.release;
            if (local.zoom) events.zoom = local.zoom;
            if (local.track) events.track = local.track;
            if (local.transform) events.transform = local.transform;
        }
        return events;
    }

    void end_scroll(bool canceled) {
        const auto* node = active_all(scroller);
        if (!node || (!node->mod.pre_scroll && !node->mod.post_scroll)) return;
        const auto& events = node->mod.gesture;
        if (events.drag || events.pan) return;
        // The parent's release uses finger velocity before the nested scroll consumes it.
        if (events.pan_end) events.pan_end(canceled, canceled ? 0.f : -velocity(.1, true));
        else if (events.drag_end) events.drag_end(canceled);
    }

    void end_gest(bool canceled) {
        const auto events = gest_cb;
        const auto track = std::exchange(track_cb, {});
        const bool dragged = gest_drag;
        const auto flick = flick_speed();
        gest_id.clear(); drag_owner.clear(); drag_opts.clear(); flick_pts.clear(); gest_cb = {}; gest_at = -1;
        gest_drag = gest_held = gest_twice = gest_skip = false;
        if (track) {
            if (canceled) (*track)(Pointer::Cancel, {gest_box, start, now});
            return;
        }
        if (dragged && events.pan_end) {
            const auto speed = events.drag_fling ? (events.drag_fling(flick) ? flick.x : 0.f) : -velocity();
            events.pan_end(canceled, canceled ? 0.f : speed);
        }
        else if (dragged && events.drag_end) events.drag_end(canceled);
        if (events.release) events.release(canceled);
        if (events.press) events.press(false);
    }

    void end_xform(bool canceled) {
        auto callback = std::exchange(xform_cb, {});
        xform_id.clear();
        if (callback) {
            const auto last = std::exchange(xform_at, {});
            TransformAt event{last.at, {}, 1, 0, last.fingers, last.box};
            callback(canceled ? Pointer::Cancel : Pointer::Up, event);
            mark_dirty(*signal);
        }
    }

    void update_gest(double time) {
        if (tap_wait.due >= 0 && time >= tap_wait.due) {
            const auto tap = tap_wait;
            tap_wait = {};
            if (active_all(tap.id) && tap.click) { tap.click(); mark_dirty(*signal); }
        }
        if (gest_id.empty()) return;
        if (!active_all(gest_id)) { end_gest(true); return; }
        if (gest_at < 0 || time < gest_at + gest_cb.hold_ms / 1000. || !gest_cb.hold || gest_drag || gest_held) return;
        // A press animation can recompose the source before the hold reads its bounds.
        layout();
        gest_at = -1;
        gest_held = true;
        block_tap = true;
        release(true, time);
        const auto hold = gest_cb.hold;
        const auto press = gest_cb.press;
        gest_cb.press = {};
        if (press) press(false);
        if (gest_cb.hold_scroll && !scroller.empty()) gest_id = scroller;
        hold({gest_box, start});
        mark_dirty(*signal);
    }

    static float consume(const std::function<float(float)>& callback, float amount) {
        if (!callback || amount == 0) return 0;
        const float used = callback(amount);
        if (!std::isfinite(used)) throw std::invalid_argument("nested scroll consumption");
        return amount > 0 ? clamp(used, 0, amount) : clamp(used, amount, 0);
    }

    Node* hit_all(Vec2 point, std::string& scroll, Rect* bounds = nullptr, std::optional<LayerPlace>* layer = nullptr) {
        for (auto it = overlays.rbegin(); it != overlays.rend(); ++it) {
            if (it->passive) continue;
            const bool anchored = it->place == LayerPlace::Anchor;
            const auto region = anchored || it->place == LayerPlace::Full ? it->box : root.box;
            if (auto* found = hit(*it, point, region, scroll, bounds)) {
                if (layer) *layer = it->place;
                return found;
            }
            if (it->place != LayerPlace::Snack) return nullptr;
        }
        return hit(root, point, root.box, scroll, bounds);
    }

    Node* chain_child(Node& node) {
        for (auto& child : node.children) {
            if (!child.mod.input_on || !child.enabled || !child.mod.click_on || child.mod.opacity <= 0) continue;
            if (child.lazy && !child.lazy->horizontal && child.mod.scroll_chain) return &child;
            if (auto* nested = chain_child(child)) return nested;
        }
        return nullptr;
    }

    Rect input_box(const std::string& id) const {
        for (auto it = overlays.rbegin(); it != overlays.rend(); ++it)
            if ((it->place == LayerPlace::Full || it->place == LayerPlace::Anchor) && (it->id == id ||
                (id.size() > it->id.size() && id.compare(0, it->id.size(), it->id) == 0 && id[it->id.size()] == '/')))
                return it->box;
        return root.box;
    }

    float press_tol() const {
        return press_layer == LayerPlace::Anchor ? menu_slop : tap_slop;
    }

    bool press_at(Node& node, Vec2 point) {
        const bool popup = press_layer == LayerPlace::Anchor || press_layer == LayerPlace::Full;
        // An inset change can move the menu above a finger that's already pressing a control.
        if (popup && node.kind != Kind::Overlay &&
            std::hypot(point.x - start.x, point.y - start.y) <= press_tol()) return true;
        if (!input_box(node.id).contains(point)) return false;
        if (!popup) return node.box.contains(point);
        if (press_box.contains(point)) return true;
        std::string scroll;
        return hit_all(point, scroll) == &node;
    }

    float scroll_max(const Node& node) const {
        const bool horizontal = node.lazy ? node.lazy->horizontal : node.mod.scroll_horizontal;
        float viewport = horizontal ? node.want.w - 2 * node.mod.pad_x
                                    : node.want.h - 2 * node.mod.pad_y;
        return std::max(0.f, node.extent - viewport);
    }

    float axis_value(Vec2 point) const {
        float value = drag_horizontal ? point.x : point.y;
        return drag_reverse ? -value : value;
    }

    void sync_scroll(const Node& node, float value, float maximum) {
        if (!node.mod.scroll_data) return;
        auto& state = *node.mod.scroll_data;
        const bool value_changed = state.value != value;
        const bool maximum_changed = state.maximum != maximum;
        const bool scrolled_changed = (state.value > .5f) != (value > .5f);
        if ((state.observe_value && value_changed)
            || (state.observe_maximum && maximum_changed)
            || (state.observe_scrolled && scrolled_changed)) mark_dirty(*signal);
        state.value = value; state.maximum = maximum;
        if (value_changed) state.value_observers.invalidate();
        if (maximum_changed) state.maximum_observers.invalidate();
        if (scrolled_changed) state.scrolled_observers.invalidate();
    }

    void scroll_to(const Node& node, float value) {
        value = clamp(value, 0, scroll_max(node));
        float& position = scrolls[node.id];
        if (position != value) {
            position = value;
            pos_dirty = frames_dirty = true;
            const float maximum = scroll_max(node);
            sync_scroll(node, value, maximum);
            if (node.lazy) {
                if (!node.lazy->scrolling) {
                    node.lazy->scrolling = true;
                    list_notify(node.lazy->scrolling_observers);
                }
                lazy_scroll(*node.lazy, value);
                auto& list = *node.lazy;
                if (list.warm_on_scroll && !list.did_scroll) {
                    list.did_scroll = true;
                    mark_dirty(*signal, true);
                }
                const float edge = list.prefetch ? list.viewport * .35f : 0.f;
                const bool need_end = list.mounted_last < list.keys.size() &&
                    value + list.viewport + std::max(edge, list.ink_end) >= lazy_start(list, list.mounted_last);
                const bool need_beg = list.mounted_first > 0 &&
                    value <= lazy_start(list, list.mounted_first) + std::max(edge, list.ink_start);
                if (need_end || need_beg) {
                    mark_dirty(*signal, true);
                }
            }
        }
    }

    float scroll_delta(const Node& node, float delta) {
        const auto pre = -consume(node.mod.pre_scroll, -delta);
        const auto start = scrolls[node.id];
        scroll_to(node, start + delta - pre);
        const auto used = pre + scrolls[node.id] - start;
        return used - consume(node.mod.post_scroll, used - delta);
    }

    static void seek_state(detail::LazyData& state, bool running) {
        if (state.scrolling == running) return;
        state.scrolling = running;
        list_notify(state.scrolling_observers);
    }

    bool seek_live(const Node& node) const {
        if (node.lazy && (node.lazy->seek.running || node.lazy->seek.wanted)) return true;
        for (const auto& child : node.children) if (seek_live(child)) return true;
        return false;
    }

    void stop_seek(Node& node) {
        if (node.lazy && (node.lazy->seek.running || node.lazy->seek.wanted)) {
            node.lazy->seek = {};
            seek_state(*node.lazy, false);
        }
        for (auto& child : node.children) stop_seek(child);
    }

    void drop_seek(Node& node, const std::unordered_set<std::string>& ids) {
        if (node.lazy && !ids.count(node.id) && (node.lazy->seek.running || node.lazy->seek.wanted)) {
            node.lazy->seek = {};
            seek_state(*node.lazy, false);
        }
        for (auto& child : node.children) drop_seek(child, ids);
    }

    static bool seek_seen(const detail::LazyData& state) {
        return std::any_of(state.layout_info.visibleItemsInfo.begin(), state.layout_info.visibleItemsInfo.end(),
            [&](const LazyItemInfo& item) { return item.index == state.seek.index; });
    }

    float seek_dist(const Node& node, bool exact) const {
        const auto& state = *node.lazy;
        const auto& seek = state.seek;
        if (state.keys.empty()) return 0;
        const float here = static_cast<float>(state.position);
        if (exact || state.grid)
            return seek_pos(state) - here;
        double average = state.average;
        const auto& visible = state.layout_info.visibleItemsInfo;
        if (!visible.empty()) {
            average = 0;
            for (const auto& item : visible) average += item.size;
            average /= visible.size();
        }
        average += state.gap;
        return static_cast<float>(average * (static_cast<double>(seek.index) - state.first)) -
               state.first_offset + seek.offset;
    }

    void seek_phase(Node& node, bool found) {
        auto& seek = node.lazy->seek;
        seek.found = found;
        seek.base = seek.fx.value();
        seek.used = seek.base;
        float distance = seek_dist(node, found);
        if (!found) {
            // Compose LazyLayoutScrollScope: bounded searches retain velocity between loops.
            const float length = std::max(50.f, std::min(2500.f, std::abs(distance)));
            distance = seek.forward ? length : -length;
            ++seek.loops;
        }
        seek.target = seek.base + distance;
        seek.fx.target(seek.target);
    }

    void finish_seek(Node& node, bool complete, std::vector<Action>& ready) {
        auto& state = *node.lazy;
        if (complete && !state.keys.empty())
            scroll_to(node, seek_pos(state));
        const auto done = complete ? state.seek.done : Action{};
        state.seek = {};
        seek_state(state, false);
        if (done) ready.push_back(done);
    }

    void advance_seek(Node& node, std::vector<Action>& ready, bool allowed = true) {
        allowed = allowed && node.mod.input_on && node.enabled && node.mod.opacity > 0;
        if (node.lazy) {
            auto& state = *node.lazy;
            auto& seek = state.seek;
            if (state.stop_move) {
                if (fling.id == node.id) { fling.id.clear(); fling_stop = {}; }
                if (scroller == node.id && dragging) {
                    dragging = false; scroller.clear(); samples.clear();
                }
                state.stop_move = false;
                if (!seek.wanted && !seek.running) seek_state(state, false);
            }
            if ((!allowed || state.keys.empty()) && (seek.running || seek.wanted)) {
                finish_seek(node, allowed, ready);
            } else if (seek.running || seek.wanted) {
                if (seek.wanted) {
                    seek.wanted = false;
                    seek.running = true;
                    seek.index = std::min(seek.index, state.keys.size() - 1);
                    seek.forward = seek.index > state.first;
                    seek.tick = now;
                    seek.fx.snap(0);
                    // The leading edge has a known offset even when its item is offscreen.
                    seek_phase(node, seek.to_start || seek_seen(state));
                }
                const double dt = std::max(0., now - seek.tick);
                seek.tick = now;
                if (seek.found) {
                    seek.target = seek.fx.value() + seek_dist(node, true);
                    seek.fx.target(seek.target);
                }
                const bool running = seek.fx.advance(dt);
                const double value = seek.target >= seek.base ?
                    std::min(seek.fx.value(), seek.target) : std::max(seek.fx.value(), seek.target);
                const float delta = static_cast<float>(value - seek.used);
                seek.used = value;
                const float before = scrolls[node.id];
                scroll_to(node, before + delta);
                const float consumed = scrolls[node.id] - before;
                bool finished = std::abs(consumed - delta) > .1f;
                if (!seek.found) {
                    const bool passed = seek.forward ?
                        state.first > seek.index || (state.first == seek.index && state.first_offset > seek.offset) :
                        state.first < seek.index || (state.first == seek.index && state.first_offset < seek.offset);
                    if (passed) finished = true;
                    else if (seek_seen(state)) seek_phase(node, true);
                    else {
                        if (seek.loops >= 2) {
                            const auto& visible = state.layout_info.visibleItemsInfo;
                            const auto last = visible.empty() ? state.first : visible.back().index;
                            if (seek.forward && seek.index > last && seek.index - last > 100)
                                scroll_to(node, lazy_start(state, seek.index - 100));
                            else if (!seek.forward && state.first > seek.index && state.first - seek.index > 100)
                                scroll_to(node, lazy_start(state, seek.index + 100));
                        }
                        if (!running || std::abs(seek.fx.value() - seek.base) > 1500)
                            seek_phase(node, seek_seen(state));
                    }
                } else if (!running || std::abs(seek_dist(node, true)) < .01f) finished = true;
                if (finished) finish_seek(node, true, ready);
                else { seek_state(state, true); moving = true; }
            }
        }
        for (auto& child : node.children) advance_seek(child, ready, allowed);
    }

    static void add_sample(std::vector<Sample>& samples, double& moved_at, double& raw_at,
                           float y, float raw, double time) {
        if (!samples.empty() && time - samples.back().time > .1) samples.clear();
        if (!samples.empty() && time < samples.back().time) return;
        if (samples.empty() || std::abs(y - samples.back().y) > .01f) moved_at = time;
        if (samples.empty() || std::abs(raw - samples.back().raw) > .01f) raw_at = time;
        if (!samples.empty() && time == samples.back().time) {
            samples.back() = {time, y, raw};
            return;
        }
        samples.push_back({time, y, raw});
        while (samples.size() > 20 || (!samples.empty() && time - samples.front().time > .1))
            samples.erase(samples.begin());
    }

    void sample(float y, float raw, double time) {
        add_sample(samples, moved_at, raw_at, y, raw, time);
    }

    static float speed_of(const std::vector<Sample>& samples, double moved, double window, bool raw) {
        if (samples.size() < 2 || samples.back().time - moved > .04) return 0;
        std::size_t first = 0;
        while (first + 2 < samples.size() && samples.back().time - samples[first].time > window) ++first;
        if (samples.back().time - samples[first].time < .004) return 0;
        double mean_t = 0, mean_y = 0;
        for (std::size_t i = first; i < samples.size(); ++i) {
            mean_t += samples[i].time - samples.back().time;
            mean_y += raw ? samples[i].raw : samples[i].y;
        }
        mean_t /= samples.size() - first; mean_y /= samples.size() - first;
        double product = 0, square = 0;
        for (std::size_t i = first; i < samples.size(); ++i) {
            const auto& point = samples[i];
            double t = point.time - samples.back().time - mean_t;
            product += t * ((raw ? point.raw : point.y) - mean_y); square += t * t;
        }
        return square > 0 ? clamp(static_cast<float>(-product / square), -8000, 8000) : 0;
    }

    float velocity(double window = .1, bool raw = false) const {
        return speed_of(samples, raw ? raw_at : moved_at, window, raw);
    }

    Vec2 flick_speed() const {
        return {-speed_of(flick_pts, flick_x, .1, false), -speed_of(flick_pts, flick_y, .1, true)};
    }

    bool advance_drag() {
        if (!dragging || scroller.empty()) return false;
        Node* node = active_all(scroller);
        if (!node || !node->mod.scroll) return false;
        const bool chain = node->mod.scroll_chain;
        float position = drag_raw;
        float direction = drag_step;
        if (timed && samples.size() >= 2 && !nest_used) {
            const auto& last = samples.back();
            // Sample a stable point in touch history, independent of whether
            // a new packet happened to arrive before this display callback.
            double target = now - .012;
            if (target <= last.time) {
                float y = samples.front().y;
                for (std::size_t i = 1; i < samples.size(); ++i) {
                    const auto& a = samples[i - 1];
                    const auto& b = samples[i];
                    if (target <= b.time) {
                        double part = std::max(0., (target - a.time) / (b.time - a.time));
                        y = a.y + static_cast<float>((b.y - a.y) * part);
                        direction = a.y - b.y;
                        break;
                    }
                }
                position += last.y - y;
            } else {
                const auto& prev = samples[samples.size() - 2];
                double period = last.time - prev.time;
                double ahead = std::min(.008, target - last.time);
                float speed = velocity(.04);
                float recent = period > 0 ? static_cast<float>((prev.y - last.y) / period) : 0;
                if (speed * recent > 0) position += speed * static_cast<float>(ahead);
            }
        }
        // Use the sampled segment's direction at reversals. New history must
        // not rewind a previous extrapolation while the finger moves onward.
        if (direction != 0) drag_dir = direction;
        if (drag_shown) {
            if (drag_dir > 0) position = std::max(position, drag_draw);
            if (drag_dir < 0) position = std::min(position, drag_draw);
        } else if (chain) {
            if (drag_step > 0) position = std::max(position, scroll_at);
            if (drag_step < 0) position = std::min(position, scroll_at);
        }
        if (chain) scroll_delta(*node, position - (drag_shown ? drag_draw : scroll_at));
        else scroll_to(*node, position);
        drag_draw = chain ? position : scrolls[scroller];
        drag_shown = true; drag_time = now;
        // The host must keep display cadence while input samples are sparse.
        moving |= samples.empty() || now - samples.back().time < .05;
        return chain;
    }

    void fit_fling(const Node& node, float position, double speed, double time) {
        double room = speed > 0 ? static_cast<double>(scroll_max(node)) - position : position;
        const bool chain = node.mod.scroll_chain;
        if ((!chain && room <= 0) || std::abs(speed) < 1) {
            fling.id.clear();
            if (node.lazy && node.lazy->scrolling) {
                node.lazy->scrolling = false;
                list_notify(node.lazy->scrolling_observers);
            }
            return;
        }
        // AOSP OverScroller's distance equation, normalized to dp.
        const double rate = std::log(.78) / std::log(.9);
        const double physical = 9.80665 * 39.37 * 160 * .84;
        const double friction = .015;
        double decel = std::log(.35 * std::abs(speed) / (friction * physical));
        double length = friction * physical * std::exp(rate / (rate - 1) * decel);
        if (!chain) length = std::min(length, room);
        fling.id = node.id; fling.from = position; fling.started = time; fling.speed = speed;
        fling.last = position;
        fling.distance = std::copysign(length, speed);
        // Scale time with distance when an edge is closer than the natural
        // endpoint: retain release velocity, then arrive with zero velocity.
        fling.duration = length / (.35 * std::abs(speed));
    }

    void start_fling(double time) {
        Node* node = active_all(scroller);
        float speed = velocity(.04);
        if (!node || !node->mod.scroll) return;
        if (node->mod.scroll_chain) {
            float position = drag_shown ? drag_draw : scroll_at;
            if (!drag_shown || std::abs(speed) < 50) {
                float remaining = drag_raw - position;
                if (drag_shown && remaining * (drag_step != 0 ? drag_step : drag_dir) < 0) remaining = 0;
                scroll_delta(*node, remaining);
                position += remaining;
            } else time = drag_time;
            if (std::abs(speed) >= 50) fit_fling(*node, position, speed, time);
            return;
        }
        float position = clamp(drag_raw, 0, scroll_max(*node));
        // Nested scroll has already applied the final pointer sample synchronously.
        if (drag_shown && !node->mod.pre_scroll && !node->mod.post_scroll) {
            position = drag_draw;
            time = drag_time;
        }
        scroll_to(*node, position);
        if (std::abs(speed) < 50) return;
        fit_fling(*node, position, speed, time);
    }

    bool advance_fling() {
        if (fling.id.empty()) return false;
        Node* node = active_all(fling.id);
        if (!node || !node->mod.scroll) {
            fling.id.clear();
            const auto stop = std::exchange(fling_stop, {});
            if (stop) stop();
            return false;
        }
        const bool chain = node->mod.scroll_chain;
        double final = fling.from + fling.distance;
        if (!chain && (final < 0 || final > scroll_max(*node))) {
            fit_fling(*node, scrolls[node->id], fling.speed, now);
            if (fling.id.empty()) {
                const auto stop = std::exchange(fling_stop, {});
                if (stop) stop();
                return false;
            }
        }
        if (fling.started < 0) fling.started = now;
        double time = std::max(0., std::min(1., (now - fling.started) / fling.duration));
        auto curve = fling_curve(time);
        double position = fling.from + fling.distance * curve.first;
        fling.speed = fling.distance / fling.duration * curve.second;
        bool edge = false;
        if (chain) {
            const auto delta = static_cast<float>(position - fling.last);
            edge = std::abs(delta - scroll_delta(*node, delta)) > .25f;
            fling.last = position;
        } else scroll_to(*node, static_cast<float>(position));
        if (time >= 1 || edge) {
            fling.id.clear();
            if (node->lazy && node->lazy->scrolling) {
                node->lazy->scrolling = false;
                list_notify(node->lazy->scrolling_observers);
            }
            const auto stop = std::exchange(fling_stop, {});
            if (stop) stop();
        }
        else moving = true;
        return chain;
    }

    float motion(Node& node, float goal, float dt) {
        auto& fx = effects[node.id];
        if (const auto& spec = node.sheet_fx) {
            auto& value = fx.menu_fx;
            if (!fx.ready) {
                settle_visibility(value, 0, now);
                fx.ready = true;
            }
            const float current = visibility_value(value, now);
            if (snap_fx) settle_visibility(value, goal, now);
            else if (value.goal != goal)
                set_visibility(value, current, goal, goal > 0 ? spec->enter : spec->exit,
                               now + (goal > 0 ? spec->delay : 0));
            moving |= value.value != goal;
            return value.value;
        }
        if (node.split) {
            auto& fade = fx.menu_fx;
            const float current = visibility_value(fade, now);
            if (snap_fx || !node.exiting) settle_visibility(fade, goal, now);
            else if (fade.goal != goal)
                set_visibility(fade, current, goal, tween(220, Easing::Decelerate), now);
            moving |= fade.value != goal;
            return fade.value;
        }
        if (!fx.ready) {
            fx.spring = node.kind == Kind::Overlay ? Spring(0, node.glass ? 590 : 400, 1) :
                        node.app_bar ? Spring(goal, 1600, 1) :
                        node.kind == Kind::Checkbox ? Spring(goal, 1600, 1) :
                        node.kind == Kind::NavItem ? Spring(goal, 3800, 1) : Spring(goal, 1400, .9);
            fx.spring.target(goal);
            fx.goal = goal; fx.ready = true;
            dt = 0;
        }
        if (snap_fx || (node.app_bar && !node.checked)) fx.spring.snap(goal);
        if (goal != fx.goal) {
            fx.spring.target(goal); fx.goal = goal;
            // Retarget active motion without freezing it on every input sample.
            if (fx.tick < 0 || now - fx.tick > .05) dt = 0;
        }
        fx.tick = now;
        moving |= fx.spring.advance(dt * (node.glass && node.exiting ? 1.35f : 1.f));
        return static_cast<float>(fx.spring.value());
    }

    float press_fx(Node& node, float dt) {
        auto& fx = effects[node.id];
        float goal = node.enabled && pressed == node.id ? 1.f : 0.f;
        if (goal != fx.press_goal) {
            fx.press.target(goal); fx.press_goal = goal; dt = 0;
        }
        moving |= fx.press.advance(dt);
        return clamp(static_cast<float>(fx.press.value()), 0, 1);
    }

    // The nearest rounded fill around the node being painted.
    struct Shell {
        Rect box;
        std::array<float, 4> radii;
    };
    std::optional<Shell> shell;

    // A ripple that reaches a corner of its rounded container takes that corner's
    // radius, so a plain row inside a card stays within the card's shape.
    static std::array<float, 4> fit(Rect box, std::array<float, 4> radii, const Shell& outer) {
        constexpr float slack = 1;
        const bool left = box.x <= outer.box.x + slack, right = box.x + box.w >= outer.box.x + outer.box.w - slack;
        const bool top = box.y <= outer.box.y + slack, bottom = box.y + box.h >= outer.box.y + outer.box.h - slack;
        if (top && left) radii[0] = std::max(radii[0], outer.radii[0]);
        if (top && right) radii[1] = std::max(radii[1], outer.radii[1]);
        if (bottom && right) radii[2] = std::max(radii[2], outer.radii[2]);
        if (bottom && left) radii[3] = std::max(radii[3], outer.radii[3]);
        return radii;
    }

    void ripple(Node& node, Rect box, float corner, Color color, float alpha, const std::optional<Shell>& outer = {}) {
        auto it = effects.find(node.id);
        if (it == effects.end() || it->second.down < 0) return;
        auto& fx = it->second;
        float age = static_cast<float>(std::max(0., now - fx.down));
        // Compose RippleAnimation: radius 225ms, alpha in 75ms/out 150ms.
        float fade = fx.pressed ? clamp(age / .075f, 0, 1) : 1;
        if (!fx.pressed && fx.released >= 0) {
            double fade_at = fx.canceled ? fx.released : std::max(fx.released, fx.down + .225);
            fade = 1 - clamp(static_cast<float>((now - fade_at) / .150), 0, 1);
            if (fx.canceled) fade *= clamp(static_cast<float>((fx.released - fx.down) / .075), 0, 1);
        }
        if (fade <= 0 && !fx.pressed) { fx.down = -1; return; }
        float fraction = clamp(age / .225f, 0, 1);
        float progress = easing::legacy(fraction);
        float start_r = std::max(box.w, box.h) * .3f;
        float final_r = std::hypot(box.w, box.h) * .5f + 10;
        Vec2 center{fx.origin.x + (box.x + box.w * .5f - fx.origin.x) * fraction,
                    fx.origin.y + (box.y + box.h * .5f - fx.origin.y) * fraction};
        Color layer = color.opacity(.12f * fade * alpha);
        float radius = start_r + (final_r - start_r) * progress;
        auto radii = node.mod.radii;
        if (radii[0] < 0) radii.fill(corner);
        if (outer) radii = fit(box, radii, *outer);
        if (radii != std::array<float, 4>{corner, corner, corner, corner} || node.mod.radii[0] >= 0)
            canvas.roundRipple(box, radii, center, radius, layer);
        else canvas.ripple(box, corner, center, radius, layer);
        if (age < .225f || !fx.pressed) moving = true;
    }

    void tab_mark(Node& node, float dt, float alpha) {
        bool nav = node.kind == Kind::NavRow;
        Node* selected = nullptr;
        for (auto& child : node.children)
            if (child.kind == (nav ? Kind::NavItem : Kind::Tab) && child.checked) { selected = &child; break; }
        const auto& colors = palettes[node.palette];
        if (!nav) canvas.rect({node.box.x, node.box.y + node.box.h - 1, node.box.w, 1}, 0,
                             colors.outlineVariant.opacity(alpha));
        if (!selected) return;
        auto& fx = effects[node.id];
        float center = selected->box.x + selected->box.w / 2 - node.box.x;
        float width = std::min(nav ? 64.f : 24.f, selected->box.w);
        if (!fx.tab_set) {
            fx.tab_pos.snap(center); fx.tab_size.snap(width); fx.tab_set = true;
            fx.tab_id = selected->id;
            dt = 0;
        } else if (fx.tab_id != selected->id) {
            fx.tab_id = selected->id;
            if (fx.tick < 0 || now - fx.tick > .05) dt = 0;
        }
        fx.tab_pos.target(center); fx.tab_size.target(width); fx.tick = now;
        if (snap_fx) { fx.tab_pos.snap(center); fx.tab_size.snap(width); }
        bool running = fx.tab_pos.advance(dt);
        running |= fx.tab_size.advance(dt);
        moving |= running;
        float x = node.box.x + static_cast<float>(fx.tab_pos.value());
        float w = static_cast<float>(fx.tab_size.value());
        float y = nav ? selected->box.y + (selected->box.h - 80) / 2 + 12 : node.box.y + node.box.h - 4;
        canvas.rect({x - w / 2, y, w, nav ? 32.f : 3.f}, nav ? 16.f : 3.f,
                    (nav ? colors.secondaryContainer : colors.primary).opacity(alpha * (selected->enabled ? 1.f : .38f)));
    }

    void field_rim(Rect box, const std::array<float, 4>& radii, float width,
                   Color ink, float left, float right) {
        if (left >= right) {
            canvas.roundStroke(box, radii, width, ink);
            return;
        }
        // Split only the top edge so the notch stays transparent over any surface.
        const float depth = std::min(box.h, width + 1);
        const Rect bands[] = {{box.x, box.y, left - box.x, depth},
                              {right, box.y, box.x + box.w - right, depth},
                              {box.x, box.y + depth, box.w, box.h - depth}};
        for (const auto& band : bands) {
            if (band.w <= 0 || band.h <= 0) continue;
            canvas.clip(band);
            canvas.roundStroke(box, radii, width, ink);
            canvas.unclip();
        }
    }

    void paint_label(Node& node, Rect box, const std::array<float, 4>& radii,
                     const Scheme& colors, bool live, float alpha) {
        const bool focus = live && node.id == focused_text;
        const bool raised = focus || !node.text.empty();
        auto& fx = effects[node.id];
        const bool snap = !fx.field_on || snap_fx || !node.text_options.motion;
        fx.field_on = true;
        moving |= fx.float_fx.step(raised, now, snap, true);
        moving |= fx.focus_fx.step(focus, now, snap, true);
        const float lift = fx.float_fx.value;
        const float active = fx.focus_fx.value;
        const float label_font = 12 * node.font / node.text_options.font_size;
        const float font = node.font + (label_font - node.font) * lift;
        const float x = box.x + node.mod.pad_x;
        const float center = box.y + ((line_top(node) - box.y) + node.text_h * .5f) * (1 - lift);
        const float limit = std::max(0.f, box.w - node.mod.pad_x * 2);
        std::string label = node.text_options.label;
        Size extent = canvas.measure(label, font, node.weight);
        if (extent.w > limit) {
            const std::string mark = "…";
            while (!label.empty() && canvas.measure(label + mark, font, node.weight).w > limit)
                label.resize(detail::glyph_prev(label, label.size()));
            label += mark;
            extent = canvas.measure(label, font, node.weight);
        }
        float left = 0, right = 0;
        if (lift > 0 && extent.w <= limit) {
            const float mid = x + extent.w / 2;
            const float gap = (extent.w / 2 + 4) * lift;
            left = std::max(box.x, mid - gap);
            right = std::min(box.x + box.w, mid + gap);
        }
        if (node.text_options.outline.a != 0) {
            Color outline = node.text_options.outline.a >= 0 ? node.text_options.outline : colors.outline;
            outline = live ? mix(outline, colors.primary, active) : colors.onSurface.opacity(.12f);
            field_rim(box, radii, 1 + active, outline.opacity(alpha), left, right);
        }
        if (extent.w <= limit) {
            Color ink = live ? mix(colors.onSurfaceVariant, colors.primary, active) : colors.onSurface.opacity(.38f);
            canvas.text({x, std::max(node.box.y, center - extent.h * .5f)},
                        label, font, ink.opacity(alpha), node.weight);
        }
    }

    void paint_status(Color color) {
        status_fill = color;
        if (watching) watching->status = color;
    }

    void paint_window(Node& node, float dt, float alpha, Color ink, Rect clip, bool allowed) {
        auto& layer = *node.moving_layer;
        alpha *= layer.placement.alpha;
        if (alpha <= 0) return;
        if (watching) watching->live = true;
        const float dx = node.box.w * layer.placement.x + layer.placement.dp;
        auto dest = node.box;
        dest.x += dx;
        const auto view = intersect(dest, clip);
        if (view.w <= 0 || view.h <= 0) return;

        const auto* tex = layer.frame.gpu_tex();
        if (tex && !tex->name()) layer.invalidate();
        auto frame = layer.frame;
        if (frame.empty()) {
            PaintWatch watch;
            bool reuse = false;
            frame = canvas.stage([&] {
                const bool prior = std::exchange(moving, false);
                auto* parent = std::exchange(watching, &watch);
                try { paint(node, dt, 1, ink, intersect(node.box, clip), allowed, true); }
                catch (...) { watching = parent; moving |= prior; throw; }
                watching = parent;
                reuse = !moving && !watch.live && focused_text.empty();
                moving |= prior;
            });
            if (reuse && !frame.empty()) {
                layer.frame = frame;
                layer.status = watch.status;
            }
        } else if (layer.status) paint_status(*layer.status);

        canvas.clip(view);
        if (frame.empty()) {
            canvas.push(1, 1, 0, 0, dx, 0);
            auto local = view;
            local.x -= dx;
            paint(node, dt, alpha, ink, local, allowed, true);
            canvas.pop();
        } else {
            canvas.image({dx, 0, width / density, height / density}, frame,
                         ContentScale::FillBounds, {}, {1, 1, 1, alpha});
        }
        if (layer.placement.shade > 0) canvas.rect(view, 0, Color::hex(0).opacity(alpha * layer.placement.shade));
        canvas.unclip();
    }

    void paint(Node& node, float dt, float alpha, Color inherited, Rect clip,
               bool allowed = true, bool in_stage = false) {
        // Children see this node's rounded fill; siblings see the parent's again.
        const auto outer = shell;
        struct Keep {
            std::optional<Shell>& ref;
            std::optional<Shell> old;
            ~Keep() { ref = std::move(old); }
        } keep{shell, outer};
        if (!in_stage && node.moving_layer && node.moving_layer->window) {
            paint_window(node, dt, alpha, inherited, clip, allowed);
            return;
        }
        const auto& colors = palettes[node.palette];
        if (!in_stage) alpha *= node.moving_layer ? node.moving_layer->placement.alpha : node.mod.opacity;
        if (node.kind == Kind::Visibility) alpha *= node.visibility_alpha;
        if (alpha <= 0) return;
        if (!in_stage && node.page_position != 0) {
            const auto position = node.page_position;
            if (std::abs(position) >= 1.f) return;
            const Rect screen{0, 0, width / density, height / density};
            const Rect face{position * screen.w, 0, screen.w, screen.h};
            const auto draw = [&] {
                canvas.rect(screen, 0, Color::hex(0));
                paint(node, dt, 1, inherited, clip, allowed, true);
            };
            auto frame = canvas.stage(draw);
            if (frame.empty()) frame = canvas.sprite({screen.w, screen.h}, [&](Canvas&) { draw(); });
            canvas.clip(clip);
            if (!frame.empty()) {
                constexpr float quarter_turn = 1.570796327f;
                // Android's camera distance is 15 page widths through the 72-point, 160-dpi conversion.
                const float depth = 15.f * screen.w * (72.f / 160.f) / density;
                canvas.imageRotateY(face, frame, position < 0 ? face.x + face.w : face.x,
                                    position * quarter_turn, depth, alpha);
            } else {
                canvas.push(1, 1, 0, 0, face.x, 0);
                paint(node, dt, alpha, inherited, {clip.x - face.x, clip.y, clip.w, clip.h}, allowed, true);
                canvas.pop();
            }
            canvas.unclip();
            return;
        }
        const auto pos = paint_pos(node);
        if (pos) clip = pos.local(clip);
        const bool clipping = ink_clip(node);
        if (clipping) clip = intersect(clip, draw_box(node));
        Rect visible = intersect(node.paint_box, clip);
        if (visible.w <= 0 || visible.h <= 0) return;
        CanScope scale(canvas, pos);
        if (node.kind == Kind::Overlay) {
            if (node.place == LayerPlace::Full) {
                if (node.exiting) return;
                auto& body = node.children.front();
                if (body.mod.fill.a >= 0) paint_status(body.mod.fill);
                canvas.clip(node.box);
                paint(body, dt, alpha, inherited, node.box, allowed);
                canvas.unclip();
                return;
            }
            float t = clamp(motion(node, node.exiting ? 0.f : 1.f, dt), 0, 1);
            auto& body = node.children.front();
            if (node.place == LayerPlace::Center || node.place == LayerPlace::Bottom) {
                const float exposed = node.place == LayerPlace::Bottom && body.box.h > 0
                    ? 1 - clamp(body.mod.shift_y / body.box.h, 0, 1) : 1;
                const auto level = node.sheet_fx ? node.sheet_fx->scrim : .32f;
                canvas.rect({0, 0, width / density, height / density}, 0, colors.scrim.opacity(alpha * level * t * exposed));
            }
            const auto area = node.place == LayerPlace::Anchor ? node.box : root.box;
            canvas.clip(area);
            if (node.place == LayerPlace::Anchor && !node.split) {
                const auto bounds = body.box;
                const auto source = node.menu_seed;
                const Vec2 origin = node.menu_at.value_or(source.w > 0 && source.h > 0
                    ? Vec2{source.x + source.w * .5f, source.y + source.h * .5f}
                    : Vec2{bounds.x + bounds.w, bounds.y});
                const bool above = origin.y > bounds.y + bounds.h * .5f;
                const float seed_w = std::min(bounds.w, clamp(source.w, 44, 88));
                const float seed_h = std::min(bounds.h, clamp(source.h, 36, 44));
                const float seed_x = clamp(origin.x - seed_w * .5f, bounds.x, bounds.x + bounds.w - seed_w);
                const float seed_y = clamp(origin.y - seed_h * .5f, bounds.y, bounds.y + bounds.h - seed_h);
                const float w = seed_w + (bounds.w - seed_w) * t;
                const float h = seed_h + (bounds.h - seed_h) * t;
                const Rect pane{bounds.x + (seed_x - bounds.x) * (1 - t),
                                bounds.y + (seed_y - bounds.y) * (1 - t), w, h};
                node.menu_hit = pane;
                node.menu_dy = (above ? -1.f : 1.f) * (1.f - t) * 9;
                if (t > .001f && w > 0 && h > 0) {
                    const auto radii = clip_rads(body.mod, pane);
                    const auto& theme = palettes[body.palette];
                    const float coverage = alpha * std::min(1.f, t * 1.65f);
                    const auto fill = body.mod.fill;
                    const auto elev = body.mod.elev;
                    if (elev > 0) canvas.shadow(pane, radii, elev, theme.scrim.opacity(coverage * .24f));
                    auto blur = panel_blur(node.glass ? theme.surfaceContainerHigh : fill, panel_dim(theme),
                                           node.glass ? 16 : 19, radii.front());
                    blur.corners = radii;
                    const auto tint = blur.tint;
                    constexpr float pad = 29;
                    const Rect sample{bounds.x - pad, bounds.y - pad, bounds.w + 2 * pad, bounds.h + 2 * pad};
                    if (!canvas.backdrop(pane, sample, blur, {}, coverage))
                        canvas.roundRect(pane, radii, {tint.r, tint.g, tint.b, coverage});
                    canvas.clip(pane);
                    const float ink = clamp((t - .28f) / .62f, 0, 1);
                    const float dy = node.menu_dy;
                    shift(body, 0, dy);
                    body.mod.fill = {0, 0, 0, 0};
                    body.mod.elev = 0;
                    if (ink > 0) canvas.roundInk(pane, radii, density, [&] {
                        paint(body, dt, alpha * ink, inherited, pane, allowed);
                    });
                    body.mod.fill = fill;
                    body.mod.elev = elev;
                    shift(body, 0, -dy);
                    canvas.unclip();
                    canvas.roundStroke(pane, radii, 1.f / density, panel_rim(theme).opacity(coverage));
                }
                canvas.unclip();
                return;
            }
            float dy = (1 - t) * (node.split ? -5.f : node.place == LayerPlace::Bottom ? body.box.h :
                                  node.place == LayerPlace::Snack ? 16.f : 8.f);
            if (node.place == LayerPlace::Anchor || node.sheet_fx) node.menu_dy = dy;
            shift(body, 0, dy);
            auto& panel = node.place == LayerPlace::Center && body.mod.fill.a < 0 && body.children.size() == 1 &&
                          body.children.front().kind == Kind::Card ? body.children.front() : body;
            const auto fill = panel.mod.fill;
            if (!node.split && node.place != LayerPlace::Snack && t > .001f && !panel.mod.brush) {
                const auto bounds = draw_box(panel);
                const auto& theme = palettes[panel.palette];
                const auto base = fill.a < 0 ? theme.surfaceContainerHigh : fill;
                auto blur = panel_blur(base, panel_dim(theme), 19, std::max(0.f, panel.mod.corner),
                                       node.place == LayerPlace::Bottom ? .52f : .56f);
                blur.corners = panel.mod.radii;
                constexpr float pad = 38;
                const Rect sample{bounds.x - pad, bounds.y - pad, bounds.w + 2 * pad, bounds.h + 2 * pad};
                const float cover = alpha * (node.sheet_fx ? 1 : t);
                if (canvas.backdrop(bounds, sample, blur, {}, cover)) {
                    panel.mod.fill = {0, 0, 0, 0};
                    if (base.a > 0) {
                        const auto rim = panel_rim(theme).opacity(cover * base.a);
                        if (blur.corners[0] >= 0) canvas.roundStroke(bounds, blur.corners, 1.f / density, rim);
                        else canvas.stroke(bounds, blur.corner, 1.f / density, rim);
                    }
                } else {
                    panel.mod.fill = {blur.tint.r, blur.tint.g, blur.tint.b, base.a};
                }
            }
            paint(body, dt, alpha * (node.sheet_fx ? 1 : t), inherited, area, allowed);
            panel.mod.fill = fill;
            shift(body, 0, -dy);
            canvas.unclip();
            return;
        }
        bool live = allowed && node.enabled && node.mod.click_on;
        Color ink = node.mod.ink.a < 0 ? inherited : node.mod.ink;
        if (!live && node.mod.click) ink = colors.onSurface.opacity(.38f);
        if (node.ink_sample) {
            if (watching) watching->live = true;
            TextInk glyphs;
            glyphs.view = clip;
            for (const auto& child : node.children)
                ink_runs(child, child.palette == node.palette ? ink : palettes[child.palette].onSurface,
                         std::nullopt, glyphs);
            node.ink_sample(std::move(glyphs));
            return;
        }
        Color fill = node.mod.fill;
        float corner = node.mod.corner >= 0 ? node.mod.corner : 0;
        Rect box = face(node);
        if (node.app_bar) {
            // Tint is paint-only; scrolling must not rebuild the entire scene.
            float tint = clamp(motion(node, node.value, dt), 0, 1);
            if (fill.a < 0) fill = mix(colors.surface, colors.surfaceContainer, tint);
        } else if (node.kind == Kind::Surface) { if (fill.a < 0 && !node.mod.brush) fill = colors.surface; }
        if (node.status_on && fill.a >= 0) paint_status(fill);
        if (node.kind == Kind::Card) {
            if (fill.a < 0 && !node.mod.brush) fill = colors.surfaceContainer;
            if (node.mod.corner < 0) corner = 12;
        } else if (node.kind == Kind::TextField) {
            box = field_box(node);
            if (node.text_options.background.a >= 0) fill = node.text_options.background;
            if (node.mod.corner < 0) corner = node.text_options.corner;
        }
        if (node.kind == Kind::Button) {
            box = face(node); corner = node.mod.corner >= 0 ? node.mod.corner : 20;
            if (node.button == ButtonKind::Filled) { fill = colors.primary; ink = colors.onPrimary; }
            else if (node.button == ButtonKind::Tonal) { fill = colors.secondaryContainer; ink = colors.onSecondaryContainer; }
            else { fill = {0, 0, 0, 0}; ink = colors.primary; }
            if (node.mod.fill.a >= 0) fill = node.mod.fill;
            if (node.button_colors.container.a >= 0) fill = node.button_colors.container;
            if (node.button_colors.content.a >= 0) ink = node.button_colors.content;
            if (node.mod.ink.a >= 0) ink = node.mod.ink;
            if (!live) {
                fill = colors.onSurface.opacity(fill.a > 0 ? .12f : 0);
                ink = colors.onSurface.opacity(.38f);
            }
            Color outline = live ? (node.button_colors.outline.a >= 0 ? node.button_colors.outline : colors.outline) :
                                   colors.onSurface.opacity(.12f);
            std::array<Color, 3> goal{{fill, ink, outline}};
            auto& fx = effects[node.id];
            std::uint32_t state = static_cast<std::uint32_t>(node.button_colors.state) * 8u +
                                  static_cast<unsigned>(node.button) + (live ? 0u : 4u);
            if (!fx.styled) {
                fx.style_from = fx.style_draw = goal;
                fx.style = state; fx.styled = true;
            } else if (fx.style != state) {
                fx.style_from = fx.style_draw;
                fx.style_at = now; fx.style = state;
            }
            float phase = fx.style_at < 0 || snap_fx ? 1 : clamp(static_cast<float>((now - fx.style_at) / .15), 0, 1);
            float ease = easing::standard(phase);
            for (unsigned i = 0; i < goal.size(); ++i) fx.style_draw[i] = mix(fx.style_from[i], goal[i], ease);
            fill = fx.style_draw[0]; ink = fx.style_draw[1];
            if (phase < 1) moving = true;
        }
        auto radii = node.mod.radii;
        if (radii[0] < 0) radii.fill(corner);
        if (node.mod.elev > 0 && live)
            canvas.shadow(box, radii, node.mod.elev, colors.scrim.opacity(alpha * .24f));
        if (clipping) canvas.clip(draw_box(node));
        if (fill.a > 0 && !node.mod.brush && node.kind != Kind::Divider) {
            if (node.mod.radii[0] >= 0) canvas.roundRect(box, radii, fill.opacity(alpha));
            else canvas.rect(box, corner, fill.opacity(alpha));
            if (*std::max_element(radii.begin(), radii.end()) > 0) shell = Shell{box, radii};
        }
        if (node.mod.brush) {
            const auto& brush = *node.mod.brush;
            Vec2 start{box.x + brush.start.x * box.w, box.y + brush.start.y * box.h};
            Vec2 end{box.x + brush.end.x * box.w, box.y + brush.end.y * box.h};
            std::vector<GradientStop> faded;
            const std::vector<GradientStop>* stops = &brush.stops;
            if (alpha < 1) {
                faded = brush.stops;
                for (auto& stop : faded) stop.color.a *= alpha;
                stops = &faded;
            }
            auto gradient = [&](float radius) {
                if (brush.radial) canvas.radialGradient(box, start, radius, *stops);
                else canvas.linearGradient(box, start, end, *stops, radius);
            };
            if (node.mod.radii[0] < 0) {
                gradient(brush.radial ? std::min(box.w, box.h) * brush.radius : corner);
            } else {
                const std::array<Rect, 4> quadrants{{
                    {box.x, box.y, box.w * .5f, box.h * .5f},
                    {box.x + box.w * .5f, box.y, box.w * .5f, box.h * .5f},
                    {box.x + box.w * .5f, box.y + box.h * .5f, box.w * .5f, box.h * .5f},
                    {box.x, box.y + box.h * .5f, box.w * .5f, box.h * .5f}
                }};
                for (std::size_t i = 0; i < quadrants.size(); ++i) {
                    canvas.clip(quadrants[i]);
                    gradient(brush.radial ? std::min(box.w, box.h) * brush.radius : radii[i]);
                    canvas.unclip();
                }
            }
        }
        Color stroke = node.mod.stroke;
        float stroke_w = node.mod.stroke_width;
        if (node.kind == Kind::TextField && has_label(node)) {
            paint_label(node, box, radii, colors, live, alpha);
            stroke_w = 0;
        } else if (node.kind == Kind::TextField && node.text_options.outline.a >= 0) {
            stroke = node.text_options.outline;
            stroke_w = stroke.a == 0 ? 0 : node.id == focused_text ? 2 : 1;
            if (stroke.a > 0 && node.id == focused_text) stroke = colors.primary;
        }
        if (node.kind == Kind::Button && node.button == ButtonKind::Outlined) {
            stroke = effects[node.id].style_draw[2];
            stroke_w = 1;
        }
        if (stroke_w > 0 && node.mod.stroke_brush) {
            const auto& brush = *node.mod.stroke_brush;
            const Vec2 start{box.x + brush.start.x * box.w, box.y + brush.start.y * box.h};
            const Vec2 end{box.x + brush.end.x * box.w, box.y + brush.end.y * box.h};
            auto stops = brush.stops;
            for (auto& stop : stops) stop.color.a *= alpha;
            if (node.mod.radii[0] < 0) {
                canvas.linearGradientStroke(box, start, end, stops, corner, stroke_w);
            } else {
                for (unsigned i = 0; i < 4; ++i) {
                    canvas.clip({box.x + ((i == 1 || i == 2) ? box.w / 2 : 0),
                                 box.y + (i >= 2 ? box.h / 2 : 0), box.w / 2, box.h / 2});
                    canvas.linearGradientStroke(box, start, end, stops, radii[i], stroke_w);
                    canvas.unclip();
                }
            }
        } else if (stroke_w > 0 && stroke.a > 0) {
            if (node.mod.radii[0] >= 0) canvas.roundStroke(box, radii, stroke_w, stroke.opacity(alpha));
            else canvas.stroke(box, corner, stroke_w, stroke.opacity(alpha));
        }
        if (node.draw) {
            if (watching && !node.draw_static) watching->live = true;
            node.draw(canvas, box, alpha);
        }
        if (node.kind == Kind::Image) {
            canvas.image(box, node.bitmap, node.content_scale, radii,
                         node.image_tint.opacity(alpha));
        } else if (node.kind == Kind::Text) {
            Color text_color = node.ink.a >= 0 ? node.ink : ink;
            if (const auto& mark = node.text_mark) {
                std::vector<Rect> rects;
                std::size_t cursor = 0;
                for (std::size_t i = 0; i < node.lines.size() && cursor < mark->last; ++i) {
                    const auto& line = node.lines[i];
                    if (line.empty()) continue;
                    const auto first = node.text.find(line, cursor);
                    if (first == std::string::npos || first >= mark->last) break;
                    cursor = first + line.size();
                    const auto low = std::max(first, mark->first), high = std::min(cursor, mark->last);
                    if (low >= high) continue;
                    const auto at = text_pos(node, i);
                    mark_line(rects, canvas, line, low - first, high - first,
                              {at.x, at.y - node.leading[i], 0, node.text_h},
                              node.font, node.weight, node.family, node.line_dirs[i]);
                }
                if (!rects.empty()) mark->paint(canvas, rects, alpha);
            }
            for (std::size_t i = 0; i < node.lines.size(); ++i) {
                const auto at = text_pos(node, i);
                if (node.text_display.raster_scale)
                    canvas.text_scaled(at, node.lines[i], node.font, 1.f, text_color.opacity(alpha),
                                       node.weight, node.family, node.line_dirs[i]);
                else canvas.textFace(at, node.lines[i], node.font, text_color.opacity(alpha),
                                     node.weight, node.family, node.line_dirs[i]);
            }
        } else if (node.kind == Kind::TextField) {
            const Color text_color = !live ? colors.onSurface.opacity(.38f)
                : node.ink.a >= 0 ? node.ink : colors.onSurface;
            const Color cursor = node.text_options.cursor_color.a >= 0
                ? node.text_options.cursor_color : colors.primary;
            const Color selection = node.text_options.selection_color.a >= 0
                ? node.text_options.selection_color : colors.primary.opacity(.2f);
            const Color placeholder = node.text_options.placeholder_color.a >= 0
                ? node.text_options.placeholder_color : colors.onSurfaceVariant;
            const bool is_focused = node.id == focused_text;
            const auto text_bounds = field_area(node);
            const float top = line_top(node);
            const auto& marks = node.text_options.marks;
            if (marks && marks->block_art && !node.field_groups.empty()) {
                canvas.clip({box.x, text_bounds.y, box.w, text_bounds.h});
                for (std::size_t slot = 0; slot < node.field_groups.size(); ++slot) {
                    if (!node.field_groups[slot].shown) continue;
                    auto ink = field_block(node, slot);
                    ink.pressed = node.id == pressed && press_block && *press_block == ink.first;
                    marks->block_art(canvas, ink, alpha);
                }
                canvas.unclip();
            }
            if (node.text_options.line_bg && !node.text.empty()) {
                std::vector<Rect> rows;
                rows.reserve(node.lines.size());
                for (std::size_t i = 0; i < node.lines.size(); ++i)
                    rows.push_back({box.x + node.mod.pad_x - node.text_shift_x + field_left(node, i),
                                    top + node.field_rows[i].top, node.line_widths[i], node.field_rows[i].height});
                canvas.clip(field_box(node));
                node.text_options.line_bg(canvas, rows, alpha);
                canvas.unclip();
            }
            const bool inner_clip = has_label(node) || !node.text_options.single_line || node.field_tail > 0;
            if (inner_clip) canvas.clip(text_bounds);
            if (is_focused) text_clip = intersect(clip, text_bounds);
            const std::size_t low = std::min(edit.selection_start, edit.selection_end);
            const std::size_t high = std::max(edit.selection_start, edit.selection_end);
            const auto& on_ink = node.text_options.on_ink;
            std::vector<std::vector<Rect>> marked;
            if (marks && !marks->spans.empty()) {
                if (on_ink) marked.resize(node.lines.size());
                for (const auto& span : marks->spans)
                    field_range(canvas, node, span.first, span.second, [&](std::size_t line, float x, float width) {
                        const auto& row = node.field_rows[line];
                        const float y = top + row.top + row.pad;
                        canvas.rect({x, y + 2, width, std::max(0.f, node.text_h - 4)}, 2, text_color.opacity(.14f * alpha));
                        if (on_ink) marked[line].push_back({x, y, width, node.text_h});
                    });
            }
            if (is_focused)
                field_range(canvas, node, low, high, [&](std::size_t line, float x, float width) {
                    const auto& row = node.field_rows[line];
                    canvas.rect({x, top + row.top + row.pad + 1, std::max(1.f, width), node.text_h - 2},
                                1, selection.opacity(alpha));
                });
            FieldInk glyphs;
            std::vector<float> base_y;
            if (marks && !marks->rules.empty()) base_y.resize(node.lines.size());
            if (on_ink && is_focused) {
                if (edit.composing_start < edit.composing_end)
                    glyphs.selection = std::make_pair(edit.composing_start, edit.composing_end);
                else glyphs.selection = std::make_pair(low, high);
            }
            if (on_ink && !node.text.empty()) {
                glyphs.clip = inner_clip ? intersect(clip, text_bounds) : clip;
                glyphs.size = node.font;
                glyphs.color = text_color;
                glyphs.weight = node.weight;
            }
            for (std::size_t i = 0; i < node.lines.size(); ++i) {
                const auto& row = node.field_rows[i];
                Vec2 at{box.x + node.mod.pad_x - node.text_shift_x + field_left(node, i),
                        top + row.top + node.leading[i]};
                if (node.text.empty()) {
                    const float reveal = has_label(node) ?
                        (is_focused ? clamp((effects[node.id].float_fx.value - .65f) / .35f, 0, 1) : 0) : 1;
                    if (i == 0 && reveal > 0 && !node.text_options.placeholder.empty())
                        canvas.text(at, node.text_options.placeholder, node.font,
                                    placeholder.opacity(alpha * reveal), node.weight);
                } else {
                    const auto first = node.line_starts[i];
                    auto fonts = cut_font(node.text_options, first, first + node.lines[i].size());
                    const auto draw = [&] {
                        if (fonts.empty()) canvas.textFace(at, node.lines[i], row.font, text_color.opacity(alpha),
                            node.weight, node.family, node.line_dirs[i]);
                        else canvas.textSpan(at, node.lines[i], row.font, 1, text_color.opacity(alpha), node.weight,
                            node.family, node.line_dirs[i], fonts);
                    };
                    std::vector<Rect> cuts;
                    if (alpha > .001f && marks && !marks->art.empty()) {
                        const float y = top + row.top + row.pad;
                        const auto view = canvas.clip_box({text_bounds.x, y, text_bounds.w, node.text_h});
                        const auto paint_art = [&](const FieldMark::Art& art, float head, float tail) {
                            const Rect slot{at.x + std::min(head, tail), y, std::abs(tail - head), node.text_h};
                            const auto dest = TextArt::fit(slot);
                            const auto visible = intersect(dest, view);
                            if (visible.w <= 0 || visible.h <= 0) return;
                            cuts.push_back(slot);
                            const auto [image, tint] = art.resolve(dest.w, text_color);
                            if (image.empty()) return;
                            canvas.clip(visible);
                            canvas.image(dest, image, ContentScale::Fit, {}, tint.opacity(alpha));
                            canvas.unclip();
                            if (on_ink) {
                                glyphs.art.push_back({dest, visible, image, tint});
                                glyphs.box = unite(glyphs.box, visible);
                            }
                        };
                        if (view.w > 0 && view.h > 0) {
                            const auto art_at = [&](std::size_t index) {
                                return std::lower_bound(marks->art.begin(), marks->art.end(), index,
                                    [](const auto& art, std::size_t pos) { return art.first < pos; });
                            };
                            const auto& spans = node.line_maps[i].spans;
                            if (spans.empty()) {
                                // Plain LTR runs use prefix advances for both the caret and inline art.
                                const auto end = first + node.lines[i].size();
                                for (auto art = art_at(first); art != marks->art.end() && art->first < end; ++art) {
                                    if (art->last > end) continue;
                                    paint_art(*art, prefix_w(canvas, node, i, art->first - first),
                                              prefix_w(canvas, node, i, art->last - first));
                                }
                            } else for (const auto& span : spans) {
                                const auto index = first + span.first;
                                const auto art = art_at(index);
                                if (art != marks->art.end() && art->first == index && art->last == first + span.last)
                                    paint_art(*art, span.head, span.tail);
                            }
                        }
                        if (!cuts.empty()) {
                            std::sort(cuts.begin(), cuts.end(), [](Rect a, Rect b) { return a.x < b.x; });
                            float left = view.x;
                            const auto right = view.x + view.w;
                            const auto paint = [&](float end) {
                                if (end <= left) return;
                                canvas.clip({left, clip.y, end - left, clip.h});
                                draw();
                                canvas.unclip();
                            };
                            for (const auto& cut : cuts) {
                                paint(std::min(cut.x, right));
                                left = std::max(left, cut.x + cut.w);
                            }
                            paint(right);
                        }
                    }
                    if (cuts.empty()) draw();
                    const bool sample = on_ink && at.y + row.height >= glyphs.clip.y && at.y < glyphs.clip.y + glyphs.clip.h;
                    if (!sample && base_y.empty()) continue;
                    const auto shape = !fonts.empty() || !base_y.empty() ?
                        canvas.shapeRun(node.lines[i], row.font, node.weight, node.family, node.line_dirs[i], fonts) :
                        FontLine{{}, canvas.boundsFace(node.lines[i], row.font, node.weight,
                                     node.family, node.line_dirs[i]), {}, 0};
                    if (!base_y.empty()) base_y[i] = at.y + shape.baseline;
                    if (sample) {
                        auto bounds = shape.ink;
                        bounds.x += at.x;
                        bounds.y += at.y;
                        bounds = intersect(bounds, glyphs.clip);
                        if (bounds.w > 0 && bounds.h > 0) {
                            glyphs.box = unite(glyphs.box, bounds);
                            glyphs.lines.push_back({at, node.lines[i], node.line_dirs[i],
                                                 marked.empty() ? std::vector<Rect>{} : std::move(marked[i]),
                                                 std::move(fonts), std::move(cuts)});
                        }
                    }
                }
            }
            if (!base_y.empty()) for (const auto& rule : marks->rules)
                field_range(canvas, node, rule.first, rule.last, [&](std::size_t line, float x, float width) {
                    const float font = node.field_rows[line].font;
                    const float dy = font * (rule.strike ? -.28f : .105f);
                    const Rect box{x, base_y[line] + dy, width, std::max(.6f, font * .061f)};
                    const Color ink = rule.ink.a < 0 ? text_color : rule.ink;
                    canvas.rect(box, 0, ink.opacity(alpha));
                    if (on_ink) {
                        const auto visible = intersect(box, glyphs.clip);
                        if (visible.w > 0 && visible.h > 0) {
                            glyphs.rules.push_back({visible, ink});
                            glyphs.box = unite(glyphs.box, visible);
                        }
                    }
                });
            if (on_ink) {
                if (!glyphs.lines.empty()) glyphs.value = pass_field(node) ? node.lines.front() : node.text;
                on_ink(std::move(glyphs));
            }
            if (is_focused && edit.selection_start == edit.selection_end) {
                auto caret = field_pos(canvas, node, edit.selection_end);
                float x = box.x + node.mod.pad_x + caret.second - node.text_shift_x;
                const auto& row = node.field_rows[caret.first];
                float y = top + row.top + row.pad;
                Rect mark{x, y + 2, 1.5f, std::max(0.f, node.text_h - 4)};
                Rect area = intersect(mark, text_clip);
                if (area.w > 0 && area.h > 0 && caret_on())
                    canvas.rect(mark, .75f, cursor.opacity(alpha));
            }
            if (is_focused)
                field_range(canvas, node, edit.composing_start, edit.composing_end,
                    [&](std::size_t line, float x, float width) {
                        const auto& row = node.field_rows[line];
                        const float y = top + row.top + row.pad + node.text_h - 3;
                        if (width > 0) canvas.line({x, y}, {x + width, y}, 1, cursor.opacity(alpha));
                    });
            if (inner_clip) canvas.unclip();
        } else if (node.kind == Kind::IconBtn) {
            float cx = box.x + box.w * .5f, cy = box.y + box.h * .5f;
            Color icon_color = live ? ink : colors.onSurface.opacity(.38f);
            ripple(node, {cx - 20, cy - 20, 40, 40}, 20, icon_color, alpha);
            canvas.icon({cx - 12, cy - 12, 24, 24}, node.icon, icon_color.opacity(alpha));
        } else if (node.kind == Kind::NavItem) {
            float t = clamp(motion(node, node.checked ? 1.f : 0.f, dt), 0, 1);
            float cx = box.x + box.w * .5f, top = box.y + (box.h - 80) * .5f;
            float opacity = alpha * (live ? 1.f : .38f);
            Rect pill{cx - 32, top + 12, 64, 32};
            if (t > 0 && !node.shared_mark) {
                float width = 32 + 32 * t;
                canvas.rect({cx - width * .5f, pill.y, width, 32}, 16, colors.secondaryContainer.opacity(opacity * t));
            }
            ripple(node, pill, 16, colors.onSecondaryContainer, alpha);
            canvas.icon({cx - 12, top + 16, 24, 24}, node.icon,
                        mix(colors.onSurfaceVariant, colors.onSecondaryContainer, t).opacity(opacity));
            const Rect& glyph = node.glyphs.front();
            canvas.text({cx - glyph.x - glyph.w * .5f, top + 56 - glyph.y - glyph.h * .5f},
                        node.text, node.font,
                        mix(colors.onSurfaceVariant, colors.onSurface, t).opacity(opacity), node.weight);
        } else if (node.kind == Kind::Icon) {
            Color icon_color = node.ink.a >= 0 ? node.ink : ink;
            canvas.icon({box.x + node.mod.pad_x, box.y + node.mod.pad_y,
                         std::max(0.f, box.w - 2 * node.mod.pad_x), std::max(0.f, box.h - 2 * node.mod.pad_y)},
                        node.icon, icon_color.opacity(alpha));
        } else if (node.kind == Kind::Divider) {
            const auto color = node.mod.fill.a >= 0 ? node.mod.fill : colors.outlineVariant;
            canvas.rect({box.x + node.mod.pad_x, box.y + node.mod.pad_y,
                         std::max(0.f, box.w - 2 * node.mod.pad_x),
                         std::max(0.f, box.h - 2 * node.mod.pad_y)}, 0, color.opacity(alpha));
        } else if (node.kind == Kind::Switch) {
            float t = motion(node, node.checked ? 1.f : 0.f, dt);
            float opacity = alpha * (live ? 1.f : .38f);
            float x = box.x + (box.w - 52) / 2, y = box.y + (box.h - 32) / 2;
            Color track = mix(colors.surfaceVariant, colors.primary, t);
            canvas.rect({x, y, 52, 32}, 16, track.opacity(opacity));
            if (t < 1) canvas.stroke({x, y, 52, 32}, 16, 2, colors.outline.opacity(opacity * (1 - t)));
            float diameter = 16 + 8 * t, center = x + 16 + 20 * t;
            canvas.rect({center - diameter / 2, y + 16 - diameter / 2, diameter, diameter}, diameter / 2,
                        mix(colors.outline, colors.onPrimary, t).opacity(opacity));
            ripple(node, {x - 8, y - 8, 68, 48}, 24, colors.primary, alpha);
        } else if (node.kind == Kind::Checkbox) {
            float t = clamp(motion(node, node.checked ? 1.f : 0.f, dt), 0, 1);
            auto& fx = effects[node.id];
            if (!fx.check_set) {
                fx.check.snap(node.checked ? 1 : 0); fx.check_on = node.checked; fx.check_set = true;
            }
            float check_dt = dt;
            if (fx.check_on != node.checked) {
                fx.check_on = node.checked; check_dt = 0;
                if (node.checked) { fx.check.target(1); fx.check_off = -1; }
                else { fx.check.snap(fx.check.value()); fx.check_off = now; }
            }
            if (node.checked) moving |= fx.check.advance(check_dt);
            else if (fx.check_off >= 0) {
                // Compose retains the path while its color fades, then clears it.
                if (now - fx.check_off >= .1) { fx.check.snap(0); fx.check_off = -1; }
                else moving = true;
            }
            float fraction = clamp(static_cast<float>(fx.check.value()), 0, 1);
            float opacity = alpha * (live ? 1.f : .38f);
            Rect mark{box.x + (box.w - 20) / 2, box.y + (box.h - 20) / 2, 20, 20};
            if (t > 0) canvas.rect(mark, 2, colors.primary.opacity(opacity * t));
            canvas.stroke(mark, 2, 2, mix(colors.onSurfaceVariant, colors.primary, t).opacity(opacity));
            if (fraction > 0 && t > 0) {
                Color check = colors.onPrimary.opacity(opacity * t);
                Vec2 a{mark.x + 4, mark.y + 10}, b{mark.x + 8, mark.y + 14}, c{mark.x + 16, mark.y + 6};
                constexpr float first = 5.656854f, second = 11.313708f;
                float length = (first + second) * fraction;
                float part = std::min(1.f, length / first);
                canvas.line(a, {a.x + (b.x - a.x) * part, a.y + (b.y - a.y) * part}, 2, check);
                if (length > first) {
                    part = (length - first) / second;
                    canvas.line(b, {b.x + (c.x - b.x) * part, b.y + (c.y - b.y) * part}, 2, check);
                }
            }
            ripple(node, {box.x + (box.w - 40) / 2, box.y + (box.h - 40) / 2, 40, 40}, 20, colors.primary, alpha);
        } else if (node.kind == Kind::Radio) {
            float t = clamp(motion(node, node.checked ? 1.f : 0.f, dt), 0, 1);
            float opacity = alpha * (live ? 1.f : .38f);
            Rect mark{box.x + (box.w - 20) / 2, box.y + (box.h - 20) / 2, 20, 20};
            canvas.stroke(mark, 10, 2, mix(colors.onSurfaceVariant, colors.primary, t).opacity(opacity));
            if (t > 0) {
                float diameter = 10 * t;
                canvas.rect({mark.x + (20 - diameter) / 2, mark.y + (20 - diameter) / 2,
                             diameter, diameter}, diameter / 2, colors.primary.opacity(opacity));
            }
            ripple(node, {box.x + (box.w - 40) / 2, box.y + (box.h - 40) / 2, 40, 40},
                   20, colors.primary, alpha);
        } else if (node.kind == Kind::LinearProgress) {
            float opacity = alpha * (live ? 1.f : .38f);
            float y = box.y + box.h / 2;
            auto segment = [&](float start, float end, Color color) {
                start = clamp(start, 0, 1); end = clamp(end, start, 1);
                if (end > start) canvas.rect({box.x + box.w * start, y - 2, box.w * (end - start), 4},
                                             2, color.opacity(opacity));
            };
            float gap = std::min(1.f, 4 / std::max(1.f, box.w));
            if (node.value >= 0) {
                effects[node.id].ind_at = -1;
                float progress = clamp(motion(node, node.value, dt), 0, 1);
                segment(progress > 0 ? progress + gap : 0, 1, colors.surfaceContainerHighest);
                segment(0, progress, colors.primary);
                float dot = std::min(4.f, box.w);
                canvas.rect({box.x + box.w - dot, y - dot / 2, dot, dot}, dot / 2, colors.primary.opacity(opacity));
            } else {
                auto& fx = effects[node.id];
                if (fx.ind_at < 0) fx.ind_at = now;
                float phase = static_cast<float>(std::fmod(now - fx.ind_at, 1.75));
                auto part = [&](float delay, float duration) {
                    return Bezier(.3f, 0, .8f, .15f)(clamp((phase - delay) / duration, 0, 1));
                };
                float tail_a = part(.25f, 1), head_a = part(0, 1);
                float tail_b = part(.9f, .85f), head_b = part(.65f, .85f);
                float end = 0;
                if (head_b > tail_b) {
                    segment(0, tail_b - gap, colors.surfaceContainerHighest);
                    end = head_b + gap;
                }
                if (head_a > tail_a) {
                    segment(end, tail_a - gap, colors.surfaceContainerHighest);
                    end = std::max(end, head_a + gap);
                }
                segment(end, 1, colors.surfaceContainerHighest);
                segment(tail_a, head_a, colors.primary);
                segment(tail_b, head_b, colors.primary);
                moving = true;
            }
        } else if (node.kind == Kind::CircularProgress) {
            constexpr float pi = 3.14159265358979323846f;
            float opacity = alpha * (live ? 1.f : .38f);
            float stroke = 4;
            float start = -pi * .5f, sweep;
            auto& fx = effects[node.id];
            if (node.value >= 0) {
                if (!fx.ready || snap_fx) fx.arc.snap(node.value);
                else {
                    fx.arc.advance(dt);
                    fx.arc.aim(node.value);
                }
                fx.ready = true;
                fx.ind_at = -1;
                moving |= fx.arc.moving();
                sweep = fx.arc.value() * 2 * pi;
                float radius = std::max(1.f, (std::min(box.w, box.h) - stroke) / 2);
                float gap = sweep <= 0 ? 0 : (4 + stroke) / radius;
                float track = std::max(0.f, 2 * pi - sweep - gap * 2);
                canvas.arc(box, start + sweep + gap, track, stroke, colors.surfaceContainerHighest.opacity(opacity));
            }
            else {
                if (fx.ind_at < 0) {
                    fx.ind_at = now;
                    fx.arc.snap(0);
                    fx.ready = true;
                }
                float phase = static_cast<float>(std::fmod(now - fx.ind_at, 6.));
                float step = std::floor(phase / 1.5f);
                float turn = step + clamp((phase - step * 1.5f) / .3f, 0, 1);
                start = (phase * 180 + turn * 90) * pi / 180;
                float progress = phase <= 3 ? .1f + .77f * phase / 3 :
                    .87f - .77f * easing::standard((phase - 3) / 3);
                sweep = progress * 2 * pi;
                moving = true;
            }
            canvas.arc(box, start, sweep, stroke,
                       (node.mod.ink.a >= 0 ? node.mod.ink : colors.primary).opacity(opacity));
        } else if (node.kind == Kind::Badge) {
            Color badge = colors.error;
            float radius = box.h / 2;
            canvas.rect(box, radius, badge.opacity(alpha));
            if (!node.text.empty()) {
                auto bounds = canvas.textBounds(node.text, node.font, FontWeight::Bold);
                canvas.text({box.x + (box.w - bounds.w) / 2 - bounds.x,
                             box.y + (box.h - bounds.h) / 2 - bounds.y},
                            node.text, node.font, colors.onError.opacity(alpha), FontWeight::Bold);
            }
        } else if (node.kind == Kind::Slider) {
            float goal = (node.value - node.low) / (node.high - node.low);
            float t;
            if (pressed == node.id && slide_lock) {
                auto& fx = effects[node.id];
                t = goal;
                bool settling = false;
                if (timed && fx.slide_pts.size() >= 2 && std::abs(goal - fx.slide_raw) < .0001f) {
                    const auto& last = fx.slide_pts.back();
                    const auto& prev = fx.slide_pts[fx.slide_pts.size() - 2];
                    double target = now - .012;
                    float direction = last.y - prev.y;
                    if (target <= last.time) {
                        t = fx.slide_pts.front().y;
                        for (std::size_t i = 1; i < fx.slide_pts.size(); ++i) {
                            const auto& a = fx.slide_pts[i - 1];
                            const auto& b = fx.slide_pts[i];
                            if (target <= b.time) {
                                double part = std::max(0., (target - a.time) / (b.time - a.time));
                                t = a.y + static_cast<float>((b.y - a.y) * part);
                                direction = b.y - a.y;
                                break;
                            }
                        }
                    } else {
                        double period = last.time - prev.time;
                        if (period > 0 && period < .1)
                            t += static_cast<float>(direction / period * std::min(.008, target - last.time));
                    }
                    if (direction == 0 && fx.slide_draw >= 0) {
                        t = clamp(motion(node, goal, dt), 0, 1); settling = true;
                    } else if (fx.slide_draw >= 0) {
                        if (direction > 0) t = std::max(t, fx.slide_draw);
                        if (direction < 0) t = std::min(t, fx.slide_draw);
                    }
                }
                t = clamp(t, 0, 1);
                fx.slide_draw = t;
                if (!settling) { fx.spring.snap(t); fx.goal = t; fx.ready = true; fx.tick = now; }
                moving |= timed && now - fx.slide_at < .05;
            } else {
                t = clamp(motion(node, goal, dt), 0, 1);
            }
            float active = press_fx(node, dt);
            float opacity = alpha * (live ? 1.f : .38f);
            float left = box.x + 10, right = std::max(left, box.x + box.w - 10), mid = box.y + box.h / 2;
            float thumb = left + (right - left) * t;
            float radius = 10 + 2 * active, track = 2 + active;
            if (active > 0) canvas.rect({thumb - 24, mid - 24, 48, 48}, 24, colors.primary.opacity(opacity * .12f * active));
            canvas.rect({left, mid - track, right - left, track * 2}, track, colors.surfaceVariant.opacity(opacity));
            canvas.rect({left, mid - track, thumb - left, track * 2}, track, colors.primary.opacity(opacity));
            canvas.rect({thumb - radius, mid - radius, radius * 2, radius * 2}, radius, colors.primary.opacity(opacity));
            ripple(node, {thumb - 24, mid - 24, 48, 48}, 24, colors.primary, alpha);
        }
        if (node.kind == Kind::NavRow) tab_mark(node, dt, alpha);
        const bool transformed_visibility = node.kind == Kind::Visibility && node.visibility_scale != 1;
        if (transformed_visibility)
            canvas.push(node.visibility_scale, node.visibility_scale,
                        node.box.x + node.box.w * .5f, node.box.y + node.box.h * .5f,
                        0, 0);
        const auto children = [&] {
            for (auto& child : node.children)
                paint(child, dt, alpha, child.palette == node.palette ? ink : palettes[child.palette].onSurface,
                      clip, live);
        };
        const auto& mask = node.edge_mask;
        if (node.scatter) {
            const float age = node.scatter(now);
            moving = true;
            if (watching) watching->live = true;
            auto& fx = effects[node.id];
            if (!canvas.scatKids(box, age, density, fx.particles, fx.particle_box, children)) {
                alpha *= std::max(0.f, 1 - age / .52f);
                children();
            }
        } else if (node.clip_ink) {
            canvas.roundInk(box, clip_rads(node.mod, box), density, children);
        } else if (node.turn) {
            moving = true;
            if (watching) watching->live = true;
            if (!canvas.turnKids(box, node.turn(now), density, children)) children();
        } else if (mask.span <= 0 || std::max({mask.left, mask.top, mask.right}) <= .001f ||
            !canvas.fadeChildren(box, mask, children)) children();
        if (transformed_visibility) canvas.pop();
        if (node.kind == Kind::TabRow) tab_mark(node, dt, alpha);
        if (node.kind == Kind::Button || node.mod.click) ripple(node, box, corner, ink, alpha, outer);
        if (clipping) canvas.unclip();
    }

    Node* hit(Node& node, Vec2 point, Rect clip, std::string& scroll, Rect* bounds = nullptr) {
        if (!node.mod.input_on || !node.enabled || !node.mod.click_on || node.mod.opacity <= 0) return nullptr;
        PaintPos pos;
        if (node.mod.magnify != 1) {
            const float cx = node.box.x + node.box.w * .5f, cy = node.box.y + node.box.h * .5f;
            point.x = cx + (point.x - cx) / node.mod.magnify;
            point.y = cy + (point.y - cy) / node.mod.magnify;
            clip = {cx + (clip.x - cx) / node.mod.magnify,
                    cy + (clip.y - cy) / node.mod.magnify,
                    clip.w / node.mod.magnify, clip.h / node.mod.magnify};
            pos = {node.mod.magnify, node.mod.magnify, cx * (1 - node.mod.magnify), cy * (1 - node.mod.magnify)};
        }
        if (node.mod.clipped || node.mod.scroll || node.kind == Kind::Visibility)
            clip = intersect(clip, node.box);
        if (!clip.contains(point)) return nullptr;
        if (node.clip_ink && !in_panel(node.box, clip_rads(node.mod, node.box), point)) return nullptr;
        const bool popup = node.place == LayerPlace::Anchor && !node.split;
        if (popup && !in_panel(node.menu_hit, clip_rads(node.children.front().mod, node.menu_hit), point)) {
            if (bounds) *bounds = pos.map(intersect(node.box, clip));
            return &node;
        }
        std::string local = scroll;
        if (node.mod.scroll && node.box.contains(point)) local = node.id;
        PaintPos child_pos;
        if (node.kind == Kind::Visibility && node.visibility_scale != 1) {
            if (node.visibility_scale <= .0001f) return nullptr;
            const float cx = node.box.x + node.box.w * .5f;
            const float cy = node.box.y + node.box.h * .5f;
            point.x = cx + (point.x - cx) / node.visibility_scale;
            point.y = cy + (point.y - cy) / node.visibility_scale;
            clip = {cx + (clip.x - cx) / node.visibility_scale,
                    cy + (clip.y - cy) / node.visibility_scale,
                    clip.w / node.visibility_scale, clip.h / node.visibility_scale};
            child_pos = {node.visibility_scale, node.visibility_scale, cx * (1 - node.visibility_scale),
                         cy * (1 - node.visibility_scale)};
        } else if (node.place == LayerPlace::Anchor || node.sheet_fx) {
            if (popup) clip = intersect(clip, node.menu_hit);
            point.y -= node.menu_dy;
            clip.y -= node.menu_dy;
            child_pos.y = node.menu_dy;
        }
        for (auto it = node.children.rbegin(); it != node.children.rend(); ++it) {
            std::string child_scroll = local;
            if (auto* result = hit(*it, point, clip, child_scroll, bounds)) {
                if (bounds) *bounds = pos.map(child_pos.map(*bounds));
                scroll = child_scroll;
                return result;
            }
            if (!child_scroll.empty()) local = child_scroll;
        }
        scroll = local;
        // The animated panel moves inside a stationary outside-dismiss area.
        if (node.place == LayerPlace::Anchor || node.sheet_fx) {
            if (bounds) *bounds = pos.map(node.box);
            return &node;
        }
        if (!target(node) || !node.box.contains(point)) return nullptr;
        if (bounds) *bounds = pos.map(child_pos.map(intersect(node.box, clip)));
        return &node;
    }

    void release(bool canceled, double time) {
        if (!pressed.empty()) {
            auto found = effects.find(pressed);
            if (found != effects.end()) {
                auto& fx = found->second;
                fx.pressed = false; fx.canceled = canceled;
                fx.released = time; fx.pend_up = time < 0;
            }
        }
    }
    void slider(Node& node, Vec2 point) {
        float span = std::max(1.f, node.box.w - 20);
        float unit = clamp((point.x - node.box.x - 10) / span, 0, 1);
        float value = node.low + unit * (node.high - node.low);
        auto& fx = effects[node.id];
        if (!fx.slide_pts.empty() && event_at == fx.slide_pts.back().time) fx.slide_pts.back().y = unit;
        else fx.slide_pts.push_back({event_at, unit});
        while (fx.slide_pts.size() > 32 || event_at - fx.slide_pts.front().time > .1)
            fx.slide_pts.erase(fx.slide_pts.begin());
        fx.slide_raw = unit; fx.slide_at = event_at;
        auto change = node.change;
        if (change) change(value);
        mark_dirty(*signal);
    }

    Node* text_field(bool controls = false) {
        if (focused_text.empty()) return nullptr;
        Node* node = active_all(focused_text, !controls);
        return node && node->kind == Kind::TextField ? node : nullptr;
    }

    bool caret_on() {
        if (blink_at < 0) blink_at = now;
        double step = std::floor((now - blink_at) / blink_s);
        // Compare absolute times at the edge to avoid subtraction rounding.
        if (now >= blink_at + (step + 1) * blink_s) ++step;
        else if (step > 0 && now < blink_at + step * blink_s) --step;
        // Wake at the next edge instead of repainting the idle field at vsync.
        blink_due = blink_at + (step + 1) * blink_s;
        return std::fmod(step, 2.) == 0;
    }

    std::pair<Vec2, Vec2> handle_pos(const Node& node) {
        auto point = [&](std::size_t index, int edge) {
            bool rtl = false;
            const auto caret = field_pos(canvas, node, index, edge, &rtl);
            const auto& row = node.field_rows[caret.first];
            if (edge) tools.grip_side[edge == 1 ? 0 : 1] = rtl ? edge : -edge;
            return Vec2{node.box.x + node.mod.pad_x + caret.second - node.text_shift_x,
                        line_top(node) + row.top + row.pad + node.text_h};
        };
        if (edit.selection_start == edit.selection_end) {
            const auto caret = point(edit.selection_end, 0);
            return {caret, caret};
        }
        return {point(std::min(edit.selection_start, edit.selection_end), 1),
                point(std::max(edit.selection_start, edit.selection_end), -1)};
    }

    bool grip_on(Vec2 at) const {
        // The grip sits at the line's lower edge; check just inside the text clip.
        return text_clip.contains({at.x, at.y - 1});
    }

    bool menu_fit(const Node& field, Vec2 first, Vec2 last) {
        constexpr float edge = 8, gap = 8, height = 46;
        // root.box is already inset for the keyboard and system bars.
        float avail = root.box.w - 2 * edge;
        if (avail <= 0 || text_clip.w <= 0 || text_clip.h <= 0) return false;
        const bool range = edit.selection_start != edit.selection_end;
        const bool all = range && std::min(edit.selection_start, edit.selection_end) == 0 &&
                         std::max(edit.selection_start, edit.selection_end) == edit.value.size();
        const auto& marks = field.text_options.marks;
        const bool copy = range && !pass_field(field);
        const std::array<bool, edit_items> items{{copy, copy && !edit.read_only, !edit.read_only,
                                                 !edit.value.empty() && !all,
                                                 range && !edit.read_only && marks && (marks->toggle || marks->format)}};
        tools.mark_label = marks ? marks->label : std::string{};
        std::array<float, edit_items> widths{};
        float width = 0;
        for (std::size_t i = 0; i < items.size(); ++i) {
            if (!items[i]) continue;
            const char* label = i == 4 ? tools.mark_label.c_str() : edit_labels[i];
            widths[i] = std::max(48.f, canvas.measure(label, 14 * font_scale, FontWeight::Normal).w + 24);
            width += widths[i];
        }
        if (width <= 0) return false;
        if (width > avail) {
            for (float& cell : widths) cell *= avail / width;
            width = avail;
        }
        float top = std::max(text_clip.y, std::min(first.y, last.y) - field.text_h);
        if (has_label(field) && field.box.y >= root.box.y)
            top = std::min(top, field_box(field).y - 6);
        const float bottom = std::min(text_clip.y + text_clip.h, std::max(first.y, last.y));
        if (bottom <= top) return false;
        const float lo = root.box.x + edge, hi = root.box.x + root.box.w - edge;
        const float center = (clamp(first.x, text_clip.x, text_clip.x + text_clip.w) +
                              clamp(last.x, text_clip.x, text_clip.x + text_clip.w)) * .5f;
        float y = top - gap - height;
        bool below = y < root.box.y + edge;
        if (below) {
            y = bottom + 14 + gap;
            if (y + height > root.box.y + root.box.h - edge) return false;
        }
        tools.menu = {clamp(center - width * .5f, lo, hi - width), y, width, height};
        tools.items = items;
        tools.widths = widths;
        tools.below = below;
        return true;
    }

    static constexpr float tool_rad = 20;
    int menu_index(Vec2 point) {
        const float radius = std::min({tool_rad * tools.shown_s, tools.shown.w / 2, tools.shown.h / 2});
        if (!text_menu_on || !tools.bar_fx.shown || tools.bar_fx.value < .15f ||
            !in_panel(tools.shown, {radius, radius, radius, radius}, point) || !text_field(true)) return -1;
        float x = tools.shown.x;
        for (std::size_t i = 0; i < tools.items.size(); ++i) {
            x += tools.widths[i] * tools.shown_s;
            if (tools.items[i] && point.x < x) return static_cast<int>(i);
        }
        return -1;
    }

    void menu_down(int item, Vec2 point, double time) {
        float x = 0;
        for (int i = 0; i < item; ++i) x += tools.widths[i];
        tools.wave_box = {x, 0, tools.widths[item], tools.menu.h};
        tools.wave_at = {(point.x - tools.shown.x) / tools.shown_s,
                         (point.y - tools.shown.y) / tools.shown_s};
        tools.wave_in = time;
        tools.wave_out = -1;
    }

    void menu_wave(Rect box, const std::array<float, 4>& radii, float alpha) {
        if (tools.wave_in < 0) return;
        float age = static_cast<float>(std::max(0., now - tools.wave_in));
        const bool held = tools.wave_out < 0;
        float opacity = held ? clamp(age / .06f, 0, 1)
            : 1 - clamp(static_cast<float>((now - tools.wave_out) / .14), 0, 1);
        if (opacity <= 0 && !held) { tools.wave_in = -1; return; }
        Rect cell{box.x + tools.wave_box.x, box.y, tools.wave_box.w, box.h};
        if (tools.motion) {
            float extent = std::hypot(cell.w, cell.h);
            float radius = extent * (.18f + .82f * easing::decel(age / .18f));
            Vec2 at{box.x + tools.wave_at.x, box.y + tools.wave_at.y};
            canvas.clip(cell);
            canvas.roundRipple(box, radii, at, radius, tools.label.opacity(.12f * alpha * opacity));
            canvas.unclip();
            moving |= !held || age < .18f;
        } else if (held) {
            canvas.clip(cell);
            canvas.roundRect(box, radii, tools.label.opacity(.12f * alpha));
            canvas.unclip();
        }
    }

    int handle_at(Vec2 point) {
        Node* field = text_field(true);
        if (!field) return 0;
        if (edit.selection_start != edit.selection_end && !sel_handles) return 0;
        if (edit.selection_start == edit.selection_end && caret_deadline <= now && !text_menu_on) return 0;
        auto hit = [&](int index, float dx) {
            auto at = tools.grips[index];
            return grip_on(at) && tools.grip_fx[index].shown &&
                   std::abs(point.x - at.x - dx) <= 22 &&
                   point.y >= at.y - 4 && point.y <= at.y + 30;
        };
        if (edit.selection_start != edit.selection_end) {
            const float first_dx = 7 * tools.grip_side[0], last_dx = 7 * tools.grip_side[1];
            const bool first = hit(0, first_dx), last = hit(1, last_dx);
            if (first && last) {
                return std::hypot(point.x - tools.grips[0].x - first_dx, point.y - tools.grips[0].y) <
                       std::hypot(point.x - tools.grips[1].x - last_dx, point.y - tools.grips[1].y) ? 1 : 2;
            }
            if (first) return 1;
            if (last) return 2;
        } else if (hit(2, 0)) return 3;
        return 0;
    }

    void move_handle(Vec2 point) {
        Node* field = text_field();
        if (!field) return;
        std::size_t index = field_index(canvas, *field, {point.x + grip_off.x, point.y + grip_off.y});
        if (text_handle == 1) text_select(index, edit.selection_end);
        else if (text_handle == 2) text_select(edit.selection_start, index);
        else if (text_handle == 3) text_select(index, index);
        caret_deadline = now + 1.5;
        text_menu_on = false;
    }

    void run_text_menu(int index) {
        const auto* field = text_field();
        if (index < 0 || index >= static_cast<int>(edit_items) || !field) return;
        if ((index == 0 || index == 1) && pass_field(*field)) return;
        const std::size_t first = std::min(edit.selection_start, edit.selection_end);
        const std::size_t last = std::max(edit.selection_start, edit.selection_end);
        if (index == 3) {
            select_anchor = 0;
            text_select(0, edit.value.size());
            sel_handles = !edit.value.empty();
            text_menu_on = true;
            return;
        }
        if (index == 4) {
            const auto marks = field->text_options.marks;
            if (!edit.read_only && first < last && marks) {
                if (marks->format) {
                    const Rect cell{tools.shown.x + tools.wave_box.x * tools.shown_s, tools.shown.y,
                                    tools.wave_box.w * tools.shown_s, tools.shown.h};
                    marks->format(first, last, cell);
                } else if (marks->toggle) marks->toggle(first, last);
            }
        } else if (index == 2) {
            if (edit.read_only) return;
            text_cmd = TextCmd{TextCmdKind::Paste, {}};
        } else {
            if (first == last) return;
            TextCmdKind kind = index == 0 ? TextCmdKind::Copy : TextCmdKind::Cut;
            if (kind == TextCmdKind::Cut && edit.read_only) return;
            text_cmd = TextCmd{kind, edit.value.substr(first, last - first)};
            if (kind == TextCmdKind::Copy && reader_field(*field)) {
                clear_text_focus();
                return;
            }
            if (kind == TextCmdKind::Cut)
                replace_text(first, last, {}, false);
        }
        text_menu_on = false;
        mark_dirty(*signal);
    }

    void select_word() {
        const auto range = word_range(edit.value, edit.selection_end);
        select_anchor = range.first;
        text_select(range.first, range.second);
        word_selected = true;
        sel_handles = range.first != range.second;
        text_menu_on = true;
        caret_deadline = -1;
        tap_at = -1;
    }

    void update_text_hold(double time) {
        if (!text_pending || time < text_down + .5) return;
        text_pending = false;
        Node* field = pressed.empty() ? nullptr : active_all(pressed);
        if (field && reader_field(*field)) {
            if (!field_ink_at(*field, start)) return;
            focus_text(*field, field_index(canvas, *field, start));
        } else field = text_field();
        if (!field || pressed != field->id) return;
        select_word();
        if (reader_field(*field) && !sel_handles) {
            clear_text_focus();
            return;
        }
        text_handle = sel_handles ? 2 : 3;
        grip_off = {};
        handle_moved = false;
    }

    void paint_text_controls() {
        Node* field = text_field(true);
        if (!focused_text.empty() && !field) {
            // A modal can cover the editor while preserving IME focus.
            tools = {};
            return;
        }
        bool show_bar = false;
        std::array<bool, 3> show{};
        if (field && text_clip.w > 0 && text_clip.h > 0) {
            const auto& colors = palettes[field->palette];
            tools.ink = field->text_options.cursor_color.a >= 0 ? field->text_options.cursor_color : colors.primary;
            tools.fill = colors.surfaceContainerHigh;
            tools.dim = panel_dim(colors);
            tools.label = colors.onSurface;
            tools.shade = colors.scrim;
            tools.motion = field->text_options.motion;
            const auto ends = handle_pos(*field);
            const bool range = edit.selection_start != edit.selection_end;
            const std::array<Vec2, 3> points{{ends.first, ends.second, ends.second}};
            show = {{range && sel_handles, range && sel_handles,
                     !range && (caret_deadline > now || text_handle != 0 || text_menu_on)}};
            for (std::size_t i = 0; i < show.size(); ++i) {
                if (show[i] && grip_on(points[i])) tools.grips[i] = points[i];
                else show[i] = false;
            }
            const bool keep_menu = tools.motion && tools.wave_in >= 0 && tools.wave_out >= 0 &&
                                   now < tools.wave_out + .14;
            show_bar = text_menu_on && (keep_menu || menu_fit(*field, ends.first, ends.second));
        }
        const bool snap = snap_fx || !tools.motion;
        for (std::size_t i = 0; i < show.size(); ++i) {
            auto& fx = tools.grip_fx[i];
            moving |= fx.step(show[i], now, snap);
            if (fx.value <= 0) continue;
            const auto at = tools.grips[i];
            const float size = 14 * (.8f + .2f * fx.value);
            const auto side = tools.grip_side[i];
            const float x = at.x + (side - 1) * size / 2;
            const float rad = size / 2;
            std::array<float, 4> radii{{rad, rad, rad, rad}};
            if (side) radii[side < 0 ? 1 : 0] = 0;
            canvas.roundRect({x, at.y - 1, size, size}, radii, tools.ink.opacity(fx.value));
        }
        moving |= tools.bar_fx.step(show_bar, now, snap);
        const float alpha = tools.bar_fx.value;
        if (alpha <= 0) return;
        const Rect box = tools.menu;
        const float scale = .94f + .06f * alpha;
        const float dx = box.w * (1 - scale) * .5f;
        const float dy = (tools.below ? -1.f : 1.f) * 4 * (1 - alpha);
        const float pivot = box.y + (tools.below ? 0 : box.h);
        tools.shown = {box.x + dx, pivot + (box.y - pivot) * scale + dy,
                       box.w * scale, box.h * scale};
        tools.shown_s = scale;
        canvas.push(scale, scale, box.x + box.w * .5f, pivot, 0, dy);
        const std::array<float, 4> radii{{tool_rad, tool_rad, tool_rad, tool_rad}};
        canvas.shadow(box, radii, 2, tools.shade.opacity(.17f * alpha));
        const auto blur = panel_blur(tools.fill, tools.dim, 16, radii.front());
        constexpr float pad = 29;
        const Rect sample{box.x - pad, box.y - pad, box.w + 2 * pad, box.h + 2 * pad};
        if (!canvas.backdrop(box, sample, blur, {}, alpha))
            canvas.roundRect(box, radii, tools.fill.opacity(alpha));
        menu_wave(box, radii, alpha);
        float x = box.x;
        for (std::size_t i = 0; i < tools.items.size(); ++i) {
            if (!tools.items[i]) continue;
            const float width = tools.widths[i];
            float font = 14 * font_scale;
            const char* text = i == 4 ? tools.mark_label.c_str() : edit_labels[i];
            Size label = canvas.measure(text, font, FontWeight::Normal);
            if (label.w > width - 4) {
                font *= std::max(0.f, width - 4) / label.w;
                label = canvas.measure(text, font, FontWeight::Normal);
            }
            if (font > 0)
                canvas.text({x + (width - label.w) * .5f, box.y + (box.h - label.h) * .5f},
                            text, font, tools.label.opacity(alpha), FontWeight::Normal);
            x += width;
        }
        canvas.pop();
    }

    bool replace_text(std::size_t start, std::size_t end, std::string inserted,
                      bool composing) {
        Node* node = text_field();
        if (!node || node->text_options.read_only || !node->text_change) return false;
        start = utf8_boundary(edit.value, std::min(start, edit.value.size()));
        end = utf8_boundary(edit.value, std::min(end, edit.value.size()));
        if (end < start) std::swap(start, end);
        if (edit.single_line) inserted = single_line(std::move(inserted));
        const int limit = edit.max_chars;
        if (limit > 0) {
            const auto kept = utf8_count(edit.value.substr(0, start))
                + utf8_count(edit.value.substr(end));
            const auto room = kept < static_cast<std::size_t>(limit)
                ? static_cast<std::size_t>(limit) - kept : 0;
            inserted.resize(utf8_limit(inserted, room));
        }
        std::string next = edit.value;
        next.replace(start, end - start, inserted);
        bool changed = next != edit.value;
        edit.value = std::move(next);
        edit.selection_start = edit.selection_end = start + inserted.size();
        blink_at = -1;
        sel_handles = false;
        text_menu_on = false;
        word_selected = false;
        caret_deadline = tap_at = -1;
        if (composing) {
            edit.composing_start = start;
            edit.composing_end = start + inserted.size();
        } else {
            edit.composing_start = edit.composing_end = 0;
        }
        node->text = edit.value;
        wrap_field(canvas, *node, std::max(0.f, node->box.w - 2 * node->mod.pad_x));
        text_offset(*node);
        layout_dirty = true;
        mark_dirty(*signal);
        auto callback = node->text_change;
        const auto marks = node->text_options.marks;
        if (changed && marks && marks->replace) marks->replace(edit.value, start, end, inserted.size());
        else if (changed) callback(edit.value);
        return true;
    }

    void text_select(std::size_t start, std::size_t end) {
        edit.selection_start = utf8_boundary(edit.value, start);
        edit.selection_end = utf8_boundary(edit.value, end);
        edit.composing_start = edit.composing_end = 0;
        blink_at = -1;
        if (Node* node = text_field()) text_offset(*node);
        mark_dirty(*signal);
    }

    void focus_text(Node& node, std::size_t cursor) {
        if (!node.enabled) {
            clear_text_focus();
            return;
        }
        if (focused_text != node.id) {
            focused_text = node.id;
            edit = {};
            edit_scroll = 0;
            edit.key = node.id;
            edit.value = node.text;
            edit.selection_start = edit.selection_end = edit.value.size();
        }
        edit.max_chars = node.text_options.max_chars;
        edit.keyboard_type = node.text_options.keyboard_type;
        edit.ime_action = node.text_options.ime_action;
        edit.single_line = node.text_options.single_line;
        edit.read_only = node.text_options.read_only || !node.text_change;
        edit.show_ime = node.text_options.show_ime;
        cursor = utf8_boundary(edit.value, cursor);
        edit.selection_start = edit.selection_end = cursor;
        edit.composing_start = edit.composing_end = 0;
        blink_at = -1;
        sel_handles = false;
        word_selected = false;
        text_menu_on = false;
        caret_deadline = -1;
        mark_dirty(*signal);
        pos_dirty = true;
    }

    void clear_text_focus() {
        if (focused_text.empty()) return;
        focused_text.clear();
        edit = {};
        sel_handles = false;
        word_selected = false;
        text_menu_on = false;
        text_pending = false;
        text_down = -1;
        text_handle = 0;
        caret_deadline = tap_at = -1;
        blink_at = blink_due = -1;
        mark_dirty(*signal);
        pos_dirty = true;
    }

    void tick_vis(Node& node, MovingLayer* layer = nullptr) {
        if (node.moving_layer && node.moving_layer->window) layer = node.moving_layer.get();
        if (node.vis) {
            auto& motion = node.vis->value;
            const float height = node.visibility_height;
            const float slide = node.visibility_slide;
            const float alpha = node.visibility_alpha;
            const float scale = node.visibility_scale;
            const bool running = advance_visibility(motion, now);
            place_vis(node, motion);
            layout_dirty |= height != node.visibility_height;
            pos_dirty |= slide != node.visibility_slide;
            if (height != node.visibility_height || slide != node.visibility_slide ||
                alpha != node.visibility_alpha || scale != node.visibility_scale) {
                if (layer) layer->invalidate();
                else frames_dirty = true;
            }
            vis_live |= running;
            if (!running) {
                // Dispose exit content after its final animation sample.
                node.visibility_content = motion.target;
                if (!motion.target) mark_dirty(*signal);
                node.vis.reset();
            }
        }
        for (auto& child : node.children) tick_vis(child, layer);
    }

    float prepare(double seconds) {
        if (!std::isfinite(seconds)) throw std::invalid_argument("invalid frame time");
        now = std::max(now, seconds);
        float dt = previous < 0 ? 0 : static_cast<float>(std::min(1., now - previous));
        // A time-based animation can keep the next frame running without
        // forcing more compositions at the current frame's timestamp.
        if (now > previous && signal->recompose_on_frame) mark_dirty(*signal);
        if (now > previous && vis_live) {
            vis_live = false;
            tick_vis(root);
            for (auto& layer : overlays) tick_vis(layer);
        }
        previous = now;
        for (const auto& layer : moving_layers) {
            const auto placement = layer->sample(now);
            if (!layer->window && placement.x != layer->placement.x)
                pos_dirty = frames_dirty = true;
            layer->placement = placement;
        }
        if (signal->dirty) compose();
        task_clock->tick(now);
        update_gest(now);
        if (signal->dirty) compose();
        std::vector<Action> callbacks;
        for (auto& node : overlays) {
            if (node.place != LayerPlace::Snack || node.exiting) continue;
            auto found = snacks.find(node.id);
            if (found == snacks.end()) continue;
            auto& snack = found->second;
            if (snack.expired || snack.deadline < 0 || now < snack.deadline) continue;
            snack.expired = true;
            node.exiting = true; node.mod.input_on = false;
            if (node.click) callbacks.push_back(node.click);
        }
        for (auto& callback : callbacks) callback();
        return dt;
    }

    bool render(float dt) {
        // Event-driven hosts may have been idle since the previous frame.
        for (auto& entry : effects) {
            auto& fx = entry.second;
            if (fx.pend_down) { fx.down = now; fx.released = -1; fx.pend_down = false; }
            if (fx.pend_up) { fx.released = now; fx.pend_up = false; }
        }
        moving = false;
        layout();
        std::vector<Action> seek_ready;
        advance_seek(root, seek_ready);
        for (auto& overlay : overlays) advance_seek(overlay, seek_ready);
        if (signal->dirty) { compose(); layout(); }
        for (const auto& done : seek_ready) done();
        if (signal->dirty) { compose(); layout(); }
        update_text_hold(now);
        const bool chain_drag = advance_drag();
        const bool chain_fling = advance_fling();
        if ((chain_drag || chain_fling) && signal->dirty) compose();
        layout();
        text_clip = {};
        blink_due = -1;
        paint(root, dt, 1, displayed.onSurface, root.box);
        if (has_status && safe.top > 0) {
            const Rect area{0, 0, width / density, safe.top};
            canvas.rect(area, 0, status_fill);
            if (!status_img.empty())
                canvas.image(area, status_img, ContentScale::FillBounds, {{0, 0, 0, 0}}, {1, 1, 1, 1});
        }
        for (auto& overlay : overlays)
            paint(overlay, dt, 1, palettes[overlay.palette].onSurface,
                  overlay.place == LayerPlace::Full ? overlay.box : root.box);
        paint_text_controls();
        overlays.erase(std::remove_if(overlays.begin(), overlays.end(), [&](const Node& node) {
            if (node.place == LayerPlace::Full && node.exiting) return true;
            auto found = effects.find(node.id);
            return node.exiting && found != effects.end() &&
                (node.split || node.sheet_fx ? found->second.menu_fx.value : found->second.spring.value()) <= .001;
        }), overlays.end());
        snap_fx = false;
        bool seeking = seek_live(root);
        for (const auto& layer : overlays) seeking = seeking || seek_live(layer);
        return moving || signal->dirty || signal->recompose_on_frame || seeking || vis_live ||
            std::any_of(moving_layers.begin(), moving_layers.end(),
                        [](const auto& layer) { return layer->placement.moving; });
    }
};

Engine::Engine(Canvas& canvas) : impl(new Impl(canvas)) {}
Engine::~Engine() = default;
void Engine::setContent(Content content) {
    cancel(); impl->life.clear(impl->task_clock.get()); impl->content = std::move(content); impl->slots.clear();
    impl->effects.clear(); impl->scrolls.clear(); impl->overlays.clear(); mark_dirty(*impl->signal); impl->cache_on = false;
    impl->snacks.clear(); impl->moving_layers.clear(); impl->vis_live = false;
}
void Engine::resize(int width, int height, float density) {
    if (width < 0 || height < 0 || !std::isfinite(density) || density <= 0)
        throw std::invalid_argument("invalid viewport");
    if (impl->width == width && impl->height == height && impl->density == density) return;
    impl->canvas.setDensity(density);
    if (impl->density != density) impl->cache_on = false;
    cancel(); impl->width = width; impl->height = height; impl->density = density; invalidate();
}
void Engine::fontScale(float value) {
    if (!std::isfinite(value) || value <= 0) throw std::invalid_argument("invalid font scale");
    if (impl->font_scale == value) return;
    cancel(); impl->font_scale = value; invalidate();
}
void Engine::insets(Insets value) {
    valid(value.left, "left inset"); valid(value.top, "top inset");
    valid(value.right, "right inset"); valid(value.bottom, "bottom inset");
    const auto& old = impl->safe;
    if (old.left == value.left && old.top == value.top && old.right == value.right && old.bottom == value.bottom) return;
    cancel(); impl->safe = value; invalidate();
}
void Engine::scheme(const Scheme& value) { impl->colors = impl->displayed = value; invalidate(); }
const Scheme& Engine::scheme() const { return impl->displayed; }
void Engine::invalidate() { mark_dirty(*impl->signal); }
bool Engine::frame(double seconds) {
    if (impl->width <= 0 || impl->height <= 0) return false;
    float dt = impl->prepare(seconds);
    impl->canvas.begin(impl->width, impl->height, impl->density, impl->displayed.surface);
    try {
        bool moving = impl->render(dt);
        impl->canvas.end();
        return moving || impl->task_clock->needsFrame();
    } catch (...) { impl->canvas.end(); throw; }
}
bool Engine::draw(double seconds) {
    if (impl->width <= 0 || impl->height <= 0) return false;
    return impl->render(impl->prepare(seconds)) || impl->task_clock->needsFrame();
}
double Engine::nextWake() const {
    double deadline = impl->task_clock->needsFrame() ? impl->now : impl->task_clock->nextWake();
    for (const auto& node : impl->overlays) {
        if (node.place != LayerPlace::Snack || node.exiting) continue;
        auto found = impl->snacks.find(node.id);
        if (found == impl->snacks.end() || found->second.expired || found->second.deadline < 0) continue;
        if (deadline < 0 || found->second.deadline < deadline) deadline = found->second.deadline;
    }
    if (impl->text_pending && impl->text_down >= 0) {
        const double hold_due = impl->text_down + .5;
        if (deadline < 0 || hold_due < deadline) deadline = hold_due;
    }
    if (impl->gest_at >= 0 && impl->gest_cb.hold && !impl->gest_held) {
        const double hold_due = impl->gest_at + impl->gest_cb.hold_ms / 1000.;
        if (deadline < 0 || hold_due < deadline) deadline = hold_due;
    }
    if (impl->tap_wait.due >= 0 && (deadline < 0 || impl->tap_wait.due < deadline))
        deadline = impl->tap_wait.due;
    if (impl->caret_deadline > impl->now &&
        (deadline < 0 || impl->caret_deadline < deadline)) deadline = impl->caret_deadline;
    if (impl->blink_due > impl->now && impl->edit.selection_start == impl->edit.selection_end &&
        (deadline < 0 || impl->blink_due < deadline)) deadline = impl->blink_due;
    return deadline;
}
void Engine::pointer(Pointer phase, float x, float y, double seconds) {
    if (phase == Pointer::Cancel) { cancel(); return; }
    if (!std::isfinite(x) || !std::isfinite(y) || !std::isfinite(seconds)) return;
    auto& state = *impl;
    if (seconds >= 0 && seconds < state.event_at) return;
    double event = std::max(state.event_at, seconds >= 0 ? seconds : state.now);
    state.event_at = event;
    double stamp = seconds >= 0 ? event : -1;
    Vec2 point{x / state.density, y / state.density};
    if (phase == Pointer::Down) {
        state.end_xform(true);
        state.layout();
        int menu = state.menu_index(point);
        if (menu >= 0) {
            state.menu_press = menu;
            state.menu_down(menu, point, event);
            state.tap_at = -1;
            state.start = point;
            return;
        }
        int handle = state.handle_at(point);
        if (handle) {
            auto at = state.tools.grips[handle - 1];
            cancel();
            state.text_handle = handle < 3 && state.edit.selection_start > state.edit.selection_end
                ? 3 - handle : handle;
            state.grip_off = {at.x - point.x, at.y - state.text_field()->text_h * .5f - point.y};
            state.handle_moved = false;
            state.start = point;
            state.text_pending = false;
            state.tap_at = -1;
            return;
        }
        const auto fling = state.fling.id;
        const bool seeking = state.seek_live(state.root);
        const auto waiting = state.tap_wait;
        cancel(); state.start = point; state.dragging = false;
        state.tap_wait = waiting;
        state.timed = seconds >= 0;
        state.press_layer.reset();
        state.press_box = {};
        auto* node = state.hit_all(point, state.scroller, &state.press_box, &state.press_layer);
        auto* gesture = node && node->kind != Kind::TextField ? state.gest_for(node->id) : nullptr;
        const auto* scroll = state.scroller.empty() ? nullptr : state.active_all(state.scroller);
        const bool keep_focus = (node && node->mod.preserve_focus) || (scroll && scroll->mod.preserve_focus);
        if (state.press_layer == LayerPlace::Anchor && scroll && !scroll->lazy &&
            state.scroll_max(*scroll) == 0 && !scroll->mod.pre_scroll && !scroll->mod.post_scroll &&
            !scroll->mod.scroll_chain && !scroll->mod.scroll_stop) {
            state.scroller.clear();
            scroll = nullptr;
        }
        Action on_focus;
        state.press_block = node ? block_at(*node, point) : std::nullopt;
        if (state.press_block) {
            state.tap_at = -1;
        } else if (node && reader_field(*node)) {
            if (state.focused_text != node->id) state.clear_text_focus();
            state.text_pending = true;
            state.text_down = event;
        } else if (node && node->kind == Kind::TextField) {
            state.was_focus = state.focused_text == node->id;
            state.double_tap = state.was_focus && state.tap_at >= 0 && event - state.tap_at <= .3 &&
                               std::hypot(point.x - state.tap_pos.x, point.y - state.tap_pos.y) <= 24;
            state.tap_at = -1;
            state.focus_text(*node, field_index(state.canvas, *node, point));
            if (state.focused_text == node->id)
                state.edit.focus_request = ++state.text_focus_request;
            on_focus = node->text_options.on_focus;
            state.text_pending = true;
            state.text_down = event;
            state.word_selected = false;
            state.text_menu_on = false;
            state.sel_handles = false;
        } else if (!keep_focus) {
            state.clear_text_focus();
            state.text_pending = false;
            state.text_down = -1;
            state.text_menu_on = false;
            state.sel_handles = false;
            state.word_selected = false;
        } else {
            state.text_pending = false;
            state.text_down = -1;
            state.text_menu_on = false;
            state.sel_handles = false;
            state.word_selected = false;
        }
        if (state.text_pending && node && node->kind == Kind::TextField) state.select_anchor = state.edit.selection_end;
        // A scroll in the covered scene cannot consume a tap on a popup's list.
        state.block_tap = !state.scroller.empty() && (state.scroller == fling ||
            ((!fling.empty() || seeking) && state.find(state.root, state.scroller)));
        state.drag_horizontal = scroll && (scroll->lazy ? scroll->lazy->horizontal : scroll->mod.scroll_horizontal);
        state.drag_reverse = scroll && scroll->lazy && scroll->lazy->reverse;
        state.sample(state.axis_value(point), state.drag_horizontal ? point.x : point.y, event);
        if (!state.scroller.empty()) {
            state.scroll_at = state.scrolls[state.scroller]; state.drag_raw = state.scroll_at;
        }
        if (node && !state.block_tap) {
            state.pressed = node->id;
            auto& fx = state.effects[node->id];
            fx.origin = point; fx.down = stamp; fx.released = -1; fx.pressed = true;
            fx.pend_down = stamp < 0; fx.pend_up = false; fx.canceled = false;
            if (reader_field(*node) && node->mod.gesture.press) {
                state.gest_cb.press = node->mod.gesture.press;
                state.gest_cb.press(true);
            }
            if (node->kind == Kind::Slider) {
                fx.slide_at = -1; fx.slide_draw = -1; fx.slide_pts.clear();
                state.slider(*node, point);
            }
        }
        Action early_tap;
        if (gesture && state.block_tap && scroll) {
            // Start above the touched row when the down stops a fling. Its parent pager stays available.
            auto events = state.gest_mix(scroll->id, scroll, state.drag_owner);
            if (events.drag) {
                state.gest_id = state.drag_owner;
                state.copy_drag(state.gest_cb, events);
            }
        } else if (gesture) {
            state.gest_id = gesture->id;
            state.gest_cb = state.gest_mix(gesture->id, node, state.drag_owner);
            state.gest_world = gesture->box;
            state.gest_box = gesture == node && (state.press_layer == LayerPlace::Anchor ||
                state.press_layer == LayerPlace::Full) ? state.press_box : gesture->box;
            state.gest_at = event;
            if (state.tap_wait.due >= 0) {
                const bool same = state.tap_wait.id == state.gest_id && event <= state.tap_wait.due;
                state.gest_skip = same && event < state.tap_wait.due - .3 + .04;
                if (state.gest_skip) { state.gest_at = -1; state.gest_cb.press = {}; state.gest_cb.release = {}; }
                else {
                    state.gest_twice = same;
                    if (!same) early_tap = state.tap_wait.click;
                    state.tap_wait = {};
                }
            }
            if (state.gest_cb.track) {
                const auto track = state.track_cb =
                    std::make_shared<decltype(Gestures::track)>(std::move(state.gest_cb.track));
                state.release(true, stamp);
                state.pressed.clear();
                state.scroller.clear();
                state.samples.clear();
                state.gest_at = -1;
                (*track)(phase, {state.gest_box, point, event});
            } else if (!state.gest_skip) {
                if (state.gest_cb.press) state.gest_cb.press(true);
                if (state.gest_cb.press_at) state.gest_cb.press_at({state.gest_box, point, event});
            }
        } else if (state.tap_wait.due >= 0) {
            early_tap = state.tap_wait.click;
            state.tap_wait = {};
        }
        if (state.gest_cb.drag_fling || std::any_of(state.drag_opts.begin(), state.drag_opts.end(),
            [](const auto& row) { return bool(row.events.drag_fling); }))
            state.add_sample(state.flick_pts, state.flick_x, state.flick_y, point.x, point.y, event);
        if (on_focus) on_focus();
        if (early_tap) { early_tap(); mark_dirty(*state.signal); }
        return;
    }
    if (state.menu_press >= 0) {
        if (phase == Pointer::Move && state.menu_index(point) != state.menu_press && state.tools.wave_out < 0)
            state.tools.wave_out = state.now;
        if (phase == Pointer::Up) {
            const int selected = state.menu_index(point);
            if (state.tools.wave_out < 0) {
                state.tools.wave_out = event;
                if (selected == state.menu_press) state.run_text_menu(selected);
            }
            state.menu_press = -1;
        }
        return;
    }
    if (const auto track = state.track_cb) {
        const TouchAt touch{state.gest_box, point, event};
        if (phase == Pointer::Up) state.end_gest(false);
        (*track)(phase, touch);
        return;
    }
    if (state.gest_skip) {
        if (phase == Pointer::Up) {
            state.end_gest(false);
            state.release(true, stamp);
            state.pressed.clear(); state.scroller.clear(); state.samples.clear();
        }
        return;
    }
    const float drift = std::hypot(point.x - state.start.x, point.y - state.start.y);
    const float slop = state.press_tol();
    const float tap_tol = state.gest_cb.twice ? tap_slop : slop;
    // A held drag can win at its deadline before a later move is rendered.
    if (drift <= tap_tol || state.gest_cb.hold_move) state.update_gest(event);
    if (drift > tap_tol) state.gest_at = -1;
    if (state.gest_held) {
        if (phase == Pointer::Move && state.gest_cb.hold_move) {
            const auto move = state.gest_cb.hold_move;
            move({state.gest_box, point, event});
        }
        if (phase == Pointer::Up) {
            const auto end = state.gest_cb.hold_up;
            const auto box = state.gest_box;
            state.end_gest(false);
            state.release(true, stamp);
            state.pressed.clear(); state.scroller.clear(); state.block_tap = false;
            state.samples.clear();
            if (end) end({box, point, event});
        }
        return;
    }
    if (!state.gest_id.empty() && !state.dragging) {
        const float dx = point.x - state.start.x, dy = point.y - state.start.y;
        if (!state.flick_pts.empty())
            state.add_sample(state.flick_pts, state.flick_x, state.flick_y, point.x, point.y, event);
        const bool scroll_x = state.drag_horizontal && !state.scroller.empty();
        const bool at_start = scroll_x && state.scroll_at <= .01f && !state.drag_reverse;
        const auto accepts = [&](const Gestures& g) {
            if (g.drag_when && scroll_x && !(at_start && dx > 0)) return false;
            if (phase == Pointer::Up && g.drag_fling && g.drag_fling(state.flick_speed())) return true;
            if (g.drag_when && !g.drag_when({dx, dy})) return false;
            return (g.pan && drift > g.pan_slop.value_or(tap_slop) && (!g.pan_y || std::abs(dy) > std::abs(dx))) ||
                (g.drag && std::abs(dx) > slop && std::abs(dx) > std::abs(dy));
        };
        bool take = !state.gest_drag && accepts(state.gest_cb);
        if (!take && !state.gest_drag && state.gest_cb.drag_when) {
            const auto found = std::find_if(state.drag_opts.rbegin(), state.drag_opts.rend(),
                [&](const auto& option) { return accepts(option.events); });
            if (found != state.drag_opts.rend()) {
                state.copy_drag(state.gest_cb, found->events);
                state.drag_owner = found->owner;
                take = true;
            }
        }
        if (take) {
            state.gest_drag = true;
            // A virtualized row under the finger can disappear during its parent's drag.
            if (!state.drag_owner.empty()) state.gest_id = state.drag_owner;
            state.gest_at = -1;
            state.block_tap = true;
            state.release(true, stamp);
            const auto down_at = state.samples.empty() ? event : state.samples.front().time;
            state.pressed.clear(); state.scroller.clear(); state.samples.clear();
            if (state.gest_cb.pan_end) {
                const float axis = state.gest_cb.pan_y ? state.start.y : state.start.x;
                state.sample(axis, axis, down_at);
            }
        }
        if (state.gest_drag) {
            if (state.gest_cb.drag) state.gest_cb.drag(dx);
            if (state.gest_cb.pan) state.gest_cb.pan({dx, dy});
            if (state.gest_cb.pan_end) {
                const float axis = state.gest_cb.pan_y ? point.y : point.x;
                state.sample(axis, axis, event);
            }
            mark_dirty(*state.signal);
            if (phase == Pointer::Up) {
                state.end_gest(false);
                state.block_tap = false;
            }
            return;
        }
        if (state.gest_cb.drag_when && drift > tap_tol) state.block_tap = true;
    }
    if (phase == Pointer::Up && std::hypot(point.x - state.start.x, point.y - state.start.y) <= 8)
        state.update_text_hold(event);
    if (state.text_handle) {
        if (phase == Pointer::Move && std::hypot(point.x - state.start.x, point.y - state.start.y) > 3)
            state.handle_moved = true;
        if ((phase == Pointer::Move && state.handle_moved) ||
            (phase == Pointer::Up && state.handle_moved)) state.move_handle(point);
        if (phase == Pointer::Up) {
            state.release(false, stamp);
            state.text_handle = 0;
            state.handle_moved = false;
            state.sel_handles = state.edit.selection_start != state.edit.selection_end;
            state.word_selected = state.sel_handles;
            state.text_menu_on = true;
            state.text_pending = false;
            state.text_down = -1;
            state.pressed.clear();
            state.scroller.clear();
            state.dragging = false;
            state.block_tap = false;
            state.samples.clear();
            state.end_gest(false);
        }
        return;
    }
    auto* node = state.pressed.empty() ? nullptr : state.active_all(state.pressed);
    if (phase == Pointer::Move || phase == Pointer::Up) {
        float sample = state.axis_value(point);
        float dx = point.x - state.start.x, dy = point.y - state.start.y;
        if (state.text_pending && std::hypot(dx, dy) > 8) {
            state.text_pending = false;
            state.text_down = -1;
            state.word_selected = false;
        }
        if (node && node->kind == Kind::Slider && std::abs(dx) > 8 && std::abs(dx) > std::abs(dy))
            state.slide_lock = true;
        if (node && node->kind == Kind::TextField && !reader_field(*node) && state.focused_text == node->id &&
            !state.text_pending && !state.press_block) {
            state.text_select(state.select_anchor, field_index(state.canvas, *node, point));
            state.sel_handles = state.edit.selection_start != state.edit.selection_end;
            state.caret_deadline = event + 1.5;
            state.text_menu_on = state.word_selected && state.sel_handles;
        }
        float main_delta = state.drag_horizontal ? dx : dy;
        if (state.drag_reverse) main_delta = -main_delta;
        float cross_delta = state.drag_horizontal ? dy : dx;
        const bool outer_drag = state.drag_horizontal && state.gest_cb.drag_when && main_delta > 0 &&
            state.scroll_at <= .01f && !state.drag_reverse;
        if (!outer_drag && !state.dragging && !state.scroller.empty() && !state.slide_lock &&
            std::abs(main_delta) > slop && std::abs(main_delta) > std::abs(cross_delta)) {
            state.dragging = true;
            if (auto* scroll = state.active_all(state.scroller); scroll && scroll->mod.scroll_chain && !state.drag_horizontal) {
                if (auto* child = state.chain_child(*scroll)) {
                    state.scroller = child->id;
                    state.scroll_at = state.drag_raw = state.scrolls[child->id];
                }
            }
            state.drag_bias = std::copysign(slop, main_delta);
            state.nest_last = state.axis_value(state.start) + state.drag_bias;
            state.nest_sum = 0;
            state.end_gest(true);
            state.release(true, stamp); state.pressed.clear(); node = nullptr;
        }
        if (state.dragging) {
            state.nest_used = false;
            auto* scroll_node = state.active_all(state.scroller);
            if (scroll_node && !scroll_node->mod.scroll_chain &&
                (scroll_node->mod.pre_scroll || scroll_node->mod.post_scroll)) {
                const float point_at = sample;
                const float available = point_at - state.nest_last;
                state.nest_last = point_at;
                const float pre = state.consume(scroll_node->mod.pre_scroll, available);
                const float previous = state.drag_raw;
                const float position = clamp(previous - available + pre, 0, state.scroll_max(*scroll_node));
                state.scroll_to(*scroll_node, position);
                const float post = state.consume(scroll_node->mod.post_scroll, available - pre - (previous - position));
                state.nest_sum += pre + post;
                state.nest_used = pre != 0 || post != 0;
                // Resample the child's motion after the parent stops consuming the drag.
                sample -= state.nest_sum;
                state.drag_step = position - previous;
                state.drag_raw = position;
            } else {
                float position = state.scroll_at - main_delta + state.drag_bias;
                state.drag_step = position - state.drag_raw;
                state.drag_raw = position;
            }
        } else if (node && node->kind == Kind::Slider && phase == Pointer::Move) state.slider(*node, point);
        else if (node && node->kind != Kind::TextField && !state.press_at(*node, point)) {
            state.release(true, stamp); state.pressed.clear(); node = nullptr;
        }
        state.sample(sample, state.drag_horizontal ? point.x : point.y, event);
        if (phase == Pointer::Move) return;
    }
    if (phase == Pointer::Up) {
        state.release(false, stamp);
        Action click;
        const auto block = std::exchange(state.press_block, std::nullopt);
        if (block && !state.dragging && !state.block_tap && node && node->id == state.pressed &&
            std::hypot(point.x - state.start.x, point.y - state.start.y) <= tap_slop && block_at(*node, point) == block) {
            click = [tap = node->text_options.marks->block_tap, at = *block] { tap(at); };
        }
        if (state.text_pending && node && node->kind == Kind::TextField &&
            node->box.contains(point) && std::hypot(point.x - state.start.x, point.y - state.start.y) <= 8) {
            if (reader_field(*node)) {
                if (state.focused_text == node->id) state.clear_text_focus();
                else if (auto tap = node->mod.gesture.tap) {
                    const TouchAt touch{node->box, point, event};
                    click = [tap, touch] { tap(touch); };
                }
            } else {
                state.focus_text(*node, field_index(state.canvas, *node, point));
                state.select_anchor = state.edit.selection_end;
                if (state.double_tap && !state.edit.value.empty()) state.select_word();
                else {
                    if (state.was_focus) state.caret_deadline = event + 1.5;
                    state.tap_at = event;
                    state.tap_pos = point;
                }
            }
        }
        if (!click && !state.dragging && !state.block_tap && node && node->enabled && state.press_at(*node, point)) {
            if (node->mod.click) click = node->mod.click;
            else if (node->kind == Kind::Button || node->kind == Kind::IconBtn || node->kind == Kind::NavItem ||
                     node->kind == Kind::Overlay) click = node->click;
            else if (node->kind == Kind::Switch || node->kind == Kind::Checkbox) {
                auto change = node->toggle; bool value = !node->checked;
                if (change) click = [change, value] { change(value); };
            } else if (node->kind == Kind::Radio) click = node->click;
            else if (node->kind == Kind::Slider) {
                auto change = node->change;
                float value = node->low + clamp((point.x - node->box.x - 10) / std::max(1.f, node->box.w - 20), 0, 1) * (node->high - node->low);
                if (change) click = [change, value] { change(value); };
            }
        }
        if (!state.dragging && !state.block_tap && node && node->id == state.gest_id && drift <= tap_tol) {
            const auto events = state.gest_cb;
            const TouchAt touch{state.gest_box, point, event};
            if (state.gest_twice && events.twice) {
                click = [events, touch] { events.twice(touch); };
            } else if (events.tap) {
                click = [events, touch] { events.tap(touch); };
                if (events.twice) {
                    state.tap_wait = {state.gest_id, click, point, event + .3};
                    click = {};
                }
            } else if (events.twice) {
                state.tap_wait = {state.gest_id, {}, point, event + .3};
                click = {};
            }
        }
        if (state.dragging) {
            if (auto* scroll_node = state.active_all(state.scroller)) state.fling_stop = scroll_node->mod.scroll_stop;
            state.start_fling(stamp);
            if (state.fling.id.empty()) {
                if (auto* scroll_node = state.active_all(state.scroller)) {
                    if (scroll_node->lazy && scroll_node->lazy->scrolling) {
                        scroll_node->lazy->scrolling = false;
                        list_notify(scroll_node->lazy->scrolling_observers);
                    }
                }
                const auto stop = std::exchange(state.fling_stop, {});
                if (stop) stop();
            }
            state.end_scroll(false);
        }
        state.text_pending = false;
        state.text_down = -1;
        if (!block && node && node->kind == Kind::TextField &&
            state.edit.selection_start != state.edit.selection_end) {
            state.sel_handles = true;
            state.word_selected = state.word_selected || std::hypot(point.x - state.start.x,
                                                                     point.y - state.start.y) <= 8;
            state.text_menu_on = true;
        }
        state.text_handle = 0;
        state.pressed.clear(); state.scroller.clear(); state.dragging = false; state.block_tap = false;
        state.samples.clear(); state.slide_lock = false; state.drag_shown = false; state.timed = false;
        state.end_gest(false);
        if (click) { click(); mark_dirty(*state.signal); }
    }
}
bool Engine::zoom(float factor, float x, float y, Vec2 delta) {
    if (!std::isfinite(factor) || factor <= 0 || !std::isfinite(x) || !std::isfinite(y) ||
        !std::isfinite(delta.x) || !std::isfinite(delta.y)) return false;
    auto& state = *impl;
    const Vec2 point{x / state.density, y / state.density};
    const Vec2 move{delta.x / state.density, delta.y / state.density};
    if (state.zoom_move) {
        state.zoom_move(factor, point, move);
        mark_dirty(*state.signal);
        return true;
    }
    if (state.signal->dirty) state.compose();
    state.layout();
    std::string scroll;
    const auto* node = state.hit_all(point, scroll);
    const auto* gesture = node ? state.gest_for(node->id, true) : nullptr;
    if (!gesture || !gesture->mod.gesture.zoom) return false;
    const auto zoom = gesture->mod.gesture.zoom;
    const auto done = gesture->mod.gesture.zoom_end;
    // A valid zoom target takes over an outstanding one-finger gesture.
    if (!state.pressed.empty() || !state.gest_id.empty() || state.dragging) cancel();
    if (done) {
        state.zoom_move = zoom;
        state.zoom_done = done;
    }
    zoom(factor, point, move);
    mark_dirty(*state.signal);
    return true;
}
void Engine::zoomEnd(bool canceled) {
    auto done = std::exchange(impl->zoom_done, {});
    impl->zoom_move = {};
    if (done) done(canceled);
}

bool Engine::startTransform(Vec2 center) {
    auto& state = *impl;
    if (!std::isfinite(center.x) || !std::isfinite(center.y) || state.xform_cb) return false;
    if (state.signal->dirty) state.compose();
    if (!state.gest_cb.transform || !state.active_all(state.gest_id)) return false;
    auto id = state.gest_id;
    auto callback = state.gest_cb.transform;
    TransformAt event{{center.x / state.density, center.y / state.density}, {}};
    event.box = state.gest_world;
    // Take a snapshot before sending Cancel to the original pan or handle.
    callback(Pointer::Down, event);
    cancel();
    state.xform_id = std::move(id);
    state.xform_cb = std::move(callback);
    state.xform_at = event;
    mark_dirty(*state.signal);
    return true;
}

void Engine::transform(TransformAt value) {
    auto& state = *impl;
    if (!state.xform_cb || !std::isfinite(value.at.x) || !std::isfinite(value.at.y) ||
        !std::isfinite(value.shift.x) || !std::isfinite(value.shift.y) || !std::isfinite(value.radians) ||
        !std::isfinite(value.scale) || value.scale <= 0 || (value.fingers != 1 && value.fingers != 2)) return;
    value.at = {value.at.x / state.density, value.at.y / state.density};
    value.shift = {value.shift.x / state.density, value.shift.y / state.density};
    value.box = state.xform_at.box;
    state.xform_at = value;
    state.xform_cb(Pointer::Move, value);
    mark_dirty(*state.signal);
}

void Engine::endTransform(bool canceled) { impl->end_xform(canceled); }

std::optional<EditState> Engine::textInput() const {
    if (!impl->text_field()) return std::nullopt;
    return impl->edit;
}
bool Engine::focused(const std::string& key) const {
    const auto* field = impl->text_field();
    return field && field->mod.tag == key;
}
std::optional<TextCmd> Engine::take_text_cmd() {
    auto result = std::move(impl->text_cmd);
    impl->text_cmd.reset();
    return result;
}
bool Engine::setTextInput(EditState value) {
    Node* field = impl->text_field();
    if (!field || value.key != impl->focused_text || impl->edit.read_only) return false;
    if (value.single_line) value.value = single_line(std::move(value.value));
    if (impl->edit.max_chars > 0) {
        std::size_t end = utf8_limit(value.value, static_cast<std::size_t>(impl->edit.max_chars));
        value.value.resize(end);
    }
    const auto marks = field->text_options.marks;
    bool changed = value.value != impl->edit.value;
    struct TextSwap { std::size_t start, end, bytes; };
    std::optional<TextSwap> swap;
    if (changed && marks && marks->replace && value.selection_start == value.selection_end) {
        const auto& old = impl->edit.value;
        const auto& next = value.value;
        const auto match = [&](std::size_t start, std::size_t end) {
            const auto kept = old.size() - (end - start);
            if (swap || next.size() < kept) return;
            const auto bytes = next.size() - kept;
            if (start + bytes == value.selection_end &&
                start == utf8_boundary(old, start) && end == utf8_boundary(old, end) &&
                start + bytes == utf8_boundary(next, start + bytes) &&
                old.compare(0, start, next, 0, start) == 0 &&
                old.compare(end, old.size() - end, next, start + bytes, next.size() - start - bytes) == 0)
                swap = TextSwap{start, end, bytes};
        };
        const auto& edit = impl->edit;
        const auto low = std::min(edit.selection_start, edit.selection_end);
        const auto high = std::max(edit.selection_start, edit.selection_end);
        if (edit.composing_start < edit.composing_end && edit.composing_end <= old.size())
            match(edit.composing_start, edit.composing_end);
        match(low, high);
        if (!swap && low == high && old.size() > next.size()) {
            const auto lost = old.size() - next.size();
            if (lost <= low) match(low - lost, low);
            if (lost <= old.size() - low) match(low, low + lost);
        }
    }
    const auto old_start = impl->edit.selection_start;
    const auto old_end = impl->edit.selection_end;
    impl->edit.value = std::move(value.value);
    impl->edit.selection_start = utf8_boundary(impl->edit.value, value.selection_start);
    impl->edit.selection_end = utf8_boundary(impl->edit.value, value.selection_end);
    if (changed || old_start != impl->edit.selection_start || old_end != impl->edit.selection_end)
        impl->blink_at = -1;
    impl->edit.composing_start = utf8_boundary(impl->edit.value, value.composing_start);
    impl->edit.composing_end = utf8_boundary(impl->edit.value, value.composing_end);
    impl->select_anchor = impl->edit.selection_start;
    impl->sel_handles = false;
    impl->word_selected = false;
    impl->text_menu_on = false;
    if (changed) impl->caret_deadline = impl->tap_at = -1;
    field->text = impl->edit.value;
    wrap_field(impl->canvas, *field, std::max(0.f, field->box.w - 2 * field->mod.pad_x));
    impl->text_offset(*field);
    impl->layout_dirty = true;
    mark_dirty(*impl->signal);
    if (swap) marks->replace(field->text, swap->start, swap->end, swap->bytes);
    else if (changed && field->text_change) field->text_change(field->text);
    return true;
}
bool Engine::commitText(const std::string& text) {
    Node* field = impl->text_field();
    if (!field || impl->edit.read_only) return false;
    std::size_t start = impl->edit.selection_start;
    std::size_t end = impl->edit.selection_end;
    if (impl->edit.composing_end > impl->edit.composing_start) {
        start = impl->edit.composing_start;
        end = impl->edit.composing_end;
    }
    return impl->replace_text(start, end, text, false);
}
bool Engine::setComposingText(const std::string& text) {
    Node* field = impl->text_field();
    if (!field || impl->edit.read_only) return false;
    std::size_t start = impl->edit.selection_start;
    std::size_t end = impl->edit.selection_end;
    if (impl->edit.composing_end > impl->edit.composing_start) {
        start = impl->edit.composing_start;
        end = impl->edit.composing_end;
    }
    return impl->replace_text(start, end, text, true);
}
bool Engine::finishComposingText() {
    if (!impl->text_field()) return false;
    if (impl->edit.composing_start == impl->edit.composing_end) return true;
    impl->edit.composing_start = impl->edit.composing_end = 0;
    mark_dirty(*impl->signal);
    return true;
}
bool Engine::deleteSurroundingText(std::size_t before, std::size_t after) {
    const auto* field = impl->text_field();
    if (!field || impl->edit.read_only) return false;
    if (before && !after && impl->edit.value.empty() && empty_deletes(1)) return true;
    std::size_t start = std::min(impl->edit.selection_start, impl->edit.selection_end);
    std::size_t end = std::max(impl->edit.selection_start, impl->edit.selection_end);
    if (start == end) {
        start = end = impl->edit.selection_end;
        while (before-- && start > 0) start = prev_utf8(impl->edit.value, start);
        while (after-- && end < impl->edit.value.size()) end = next_utf8(impl->edit.value, end);
    }
    return impl->replace_text(start, end, {}, false);
}
bool Engine::empty_deletes(int count) {
    const auto* field = impl->text_field();
    if (!field || impl->edit.read_only || !field->text_options.on_empty_delete || count <= 0) return false;
    const auto erase = field->text_options.on_empty_delete;
    for (int i = 0; i < count; ++i) erase();
    return true;
}
bool Engine::textKey(TextKey key, bool extend) {
    Node* field = impl->text_field();
    if (!field) return false;
    std::size_t start = std::min(impl->edit.selection_start, impl->edit.selection_end);
    std::size_t end = std::max(impl->edit.selection_start, impl->edit.selection_end);
    std::size_t cursor = impl->edit.selection_end;
    auto move = [&](std::size_t position) {
        if (extend) {
            if (start == end) impl->select_anchor = impl->edit.selection_end;
            impl->text_select(impl->select_anchor, position);
        } else {
            impl->select_anchor = position;
            impl->text_select(position, position);
        }
        impl->sel_handles = impl->edit.selection_start != impl->edit.selection_end;
        impl->text_menu_on = false;
        impl->word_selected = false;
    };
    switch (key) {
    case TextKey::Backspace:
        if (impl->edit.read_only) return false;
        if (impl->edit.value.empty() && empty_deletes(1)) return true;
        if (start == end) start = detail::glyph_prev(impl->edit.value, cursor);
        return impl->replace_text(start, end, {}, false);
    case TextKey::Delete:
        if (impl->edit.read_only) return false;
        if (start == end) end = detail::glyph_end(impl->edit.value, cursor);
        return impl->replace_text(start, end, {}, false);
    case TextKey::Left:
    case TextKey::Right: {
        const bool left = key == TextKey::Left;
        if (!extend && start != end) {
            const auto first = field_pos(impl->canvas, *field, start, 1);
            const auto last = field_pos(impl->canvas, *field, end, -1);
            cursor = (first <= last) == left ? start : end;
        } else {
            const auto next = field_step(impl->canvas, *field, cursor, left);
            cursor = field_edge(*field, next, next >= cursor);
        }
        move(cursor);
        return true;
    }
    case TextKey::Home:
    case TextKey::End: {
        auto at = field_pos(impl->canvas, *field, cursor);
        std::size_t line_start = field->line_starts[at.first];
        const auto& line = field->lines[at.first];
        const auto length = at.first + 1 < field->lines.size() ? line_ink(line) : field_len(*field, at.first);
        const auto line_end = line_start + length;
        move(key == TextKey::Home ? line_start : line_end);
        return true;
    }
    case TextKey::Up:
    case TextKey::Down: {
        if (impl->edit.single_line) return true;
        auto at = field_pos(impl->canvas, *field, cursor);
        if ((key == TextKey::Up && at.first == 0) ||
            (key == TextKey::Down && at.first + 1 >= field->lines.size())) return true;
        std::size_t line = key == TextKey::Up ? at.first - 1 : at.first + 1;
        const auto& row = field->field_rows[line];
        Vec2 point{field->box.x + field->mod.pad_x + at.second - field->text_shift_x,
                   line_top(*field) + row.top + row.height * .5f};
        move(field_index(impl->canvas, *field, point));
        return true;
    }
    case TextKey::SelectAll:
        impl->select_anchor = 0;
        impl->text_select(0, impl->edit.value.size());
        impl->sel_handles = impl->edit.selection_start != impl->edit.selection_end;
        impl->text_menu_on = impl->sel_handles;
        impl->word_selected = false;
        impl->caret_deadline = impl->now + 1.5;
        return true;
    case TextKey::Copy:
        impl->run_text_menu(0);
        return true;
    case TextKey::Cut:
        impl->run_text_menu(1);
        return true;
    case TextKey::Paste:
        impl->run_text_menu(2);
        return true;
    case TextKey::Enter:
        if (!impl->edit.single_line) return commitText("\n");
        if (field->text_options.ime_action == ImeAction::Next) focusNext();
        if (field->text_options.on_ime_action)
            field->text_options.on_ime_action(field->text_options.ime_action);
        finishComposingText();
        return true;
    }
    return false;
}
bool Engine::requestFocus(const std::string& key, bool reopen_ime) {
    if (impl->signal->dirty) impl->compose();
    Node* field = impl->find_all(key, true);
    if (!field || impl->active_all(field->id, true) != field ||
        field->kind != Kind::TextField || !field->enabled) return false;
    if (!reopen_ime || impl->focused_text != field->id) {
        impl->layout();
        impl->focus_text(*field, field->text.size());
    }
    if (reopen_ime) impl->edit.focus_request = ++impl->text_focus_request;
    return true;
}
bool Engine::focusNext(bool reverse) {
    if (impl->signal->dirty) impl->compose();
    impl->layout();
    std::vector<Node*> fields;
    auto collect = [&](auto&& self, Node& node) -> void {
        if (!node.mod.input_on || node.mod.opacity <= 0) return;
        if (node.kind == Kind::TextField && node.enabled) fields.push_back(&node);
        for (auto& child : node.children) self(self, child);
    };
    for (auto it = impl->overlays.rbegin(); it != impl->overlays.rend(); ++it) {
        if (it->passive) continue;
        collect(collect, *it);
        if (it->place != LayerPlace::Snack) break;
    }
    if (fields.empty()) collect(collect, impl->root);
    if (fields.empty()) return false;
    auto found = std::find_if(fields.begin(), fields.end(),
        [&](Node* node) { return node->id == impl->focused_text; });
    std::size_t index = found == fields.end() ? (reverse ? 0 : fields.size() - 1)
                                               : static_cast<std::size_t>(found - fields.begin());
    index = reverse ? (index + fields.size() - 1) % fields.size()
                    : (index + 1) % fields.size();
    impl->focus_text(*fields[index], fields[index]->text.size());
    return true;
}
void Engine::clearFocus() { impl->clear_text_focus(); }
void Engine::cancel() {
    zoomEnd(true);
    endTransform(true);
    Action scroll_stop;
    if (impl->dragging && !impl->scroller.empty()) {
        if (const auto* node = impl->active_all(impl->scroller)) scroll_stop = node->mod.scroll_stop;
        impl->end_scroll(true);
    }
    const auto fling_stop = std::exchange(impl->fling_stop, {});
    impl->stop_seek(impl->root);
    for (auto& layer : impl->overlays) impl->stop_seek(layer);
    impl->end_gest(true);
    impl->tap_wait = {};
    const auto& scroll_id = impl->scroller.empty() ? impl->fling.id : impl->scroller;
    if (!scroll_id.empty()) {
        if (auto* node = impl->active_all(scroll_id)) {
            if (node->lazy && node->lazy->scrolling) {
                node->lazy->scrolling = false;
                list_notify(node->lazy->scrolling_observers);
            }
        }
    }
    if (!impl->pressed.empty()) {
        auto found = impl->effects.find(impl->pressed);
        if (found != impl->effects.end()) {
            auto& fx = found->second;
            fx.down = -1; fx.released = -1; fx.pressed = false; fx.pend_down = false; fx.pend_up = false;
        }
    }
    impl->pressed.clear(); impl->scroller.clear(); impl->dragging = false;
    impl->fling.id.clear(); impl->samples.clear(); impl->block_tap = false; impl->slide_lock = false;
    impl->drag_shown = false; impl->timed = false; impl->nest_used = false;
    impl->drag_step = 0; impl->drag_dir = 0; impl->drag_time = -1;
    impl->text_pending = false;
    impl->press_block.reset();
    impl->text_down = -1;
    impl->text_handle = 0;
    impl->handle_moved = false;
    if (impl->menu_press >= 0 && impl->tools.wave_out < 0) impl->tools.wave_out = impl->now;
    impl->menu_press = -1;
    if (scroll_stop) scroll_stop();
    if (fling_stop) fling_stop();
}
void Engine::settle() {
    cancel();
    impl->blink_at = impl->blink_due = -1;
    impl->settling = true;
    impl->snap_fx = true;
    impl->previous = -1;
    invalidate();
}
bool Engine::back() {
    if (auto* field = impl->text_field(true); field && reader_field(*field)) {
        impl->clear_text_focus();
        return true;
    }
    for (auto it = impl->overlays.rbegin(); it != impl->overlays.rend(); ++it) {
        if (it->place == LayerPlace::Snack || it->passive) continue;
        Action dismiss = it->layer_back ? it->layer_back : it->click;
        if (!it->exiting && dismiss) { dismiss(); invalidate(); }
        return true;
    }
    if (impl->life.back()) { invalidate(); return true; }
    return false;
}
bool Engine::modal() const {
    return std::any_of(impl->overlays.begin(), impl->overlays.end(), [](const Node& layer) {
        return !layer.passive && layer.place != LayerPlace::Snack;
    });
}
bool Engine::fullscreenAbove(const std::string& layer_key) const {
    bool full = false;
    for (auto it = impl->overlays.rbegin(); it != impl->overlays.rend(); ++it) {
        if (it->passive || it->exiting) continue;
        if (it->children.front().mod.tag == layer_key) return full;
        if (it->place == LayerPlace::Full) full = true;
    }
    return false;
}
bool Engine::localBack() const {
    if (const auto* field = impl->text_field(true); field && reader_field(*field)) return true;
    return modal() || std::any_of(impl->life.back_handlers.begin(), impl->life.back_handlers.end(),
        [](const auto& entry) { return entry.enabled; });
}
bool Engine::lightStatusBarIcons() const {
    auto linear = [](float value) {
        return value <= .04045f ? value / 12.92f : std::pow((value + .055f) / 1.055f, 2.4f);
    };
    auto fill = impl->status_fill;
    for (const auto& layer : impl->overlays) {
        if (layer.place == LayerPlace::Anchor || layer.place == LayerPlace::Snack || layer.place == LayerPlace::Full) continue;
        auto found = impl->effects.find(layer.id);
        float phase = found == impl->effects.end() ? 0 : clamp(static_cast<float>(found->second.spring.value()), 0, 1);
        fill = mix(fill, impl->palettes[layer.palette].scrim, .32f * phase * layer.mod.opacity);
    }
    float luminance = .2126f * linear(fill.r) + .7152f * linear(fill.g) + .0722f * linear(fill.b);
    return luminance < .179f;
}
Rect Engine::bounds(const std::string& key) const {
    if (auto* node = impl->find_all(key, true)) return node->box;
    return {};
}
float Engine::scrollY(const std::string& key) const {
    auto* node = impl->find_all(key, true);
    if (!node || !node->mod.scroll) return 0;
    auto found = impl->scrolls.find(node->id);
    return found == impl->scrolls.end() ? 0 : found->second;
}

} // namespace m3
