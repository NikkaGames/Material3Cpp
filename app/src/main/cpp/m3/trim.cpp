#include <m3/trim.hpp>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <string>

namespace m3 {
namespace {

enum class Grip { First, Last };

struct Grab {
    bool held = false;
    Grip grip = Grip::First;
    int press = 0, first = 0, last = 0;
    float tip = 0;
    Action stop;
};

struct RailDims {
    float px;
    int w, h;

    int dp(float value) const { return int(std::ceil(value * px)); }
    int span() const { return w - dp(24); }
    int edge(int at, int ms) const { return int(std::int64_t(span()) * at / ms) + dp(12); }
};

ImageBitmap crop_cell(const ImageBitmap& image, int left, int top, int width, int height) {
    const auto& rgba = image.pixels();
    std::vector<std::uint8_t> crop;
    crop.reserve(std::size_t(width) * height * 4);
    for (int y = top; y < top + height; ++y) {
        const auto at = rgba.begin() + (std::size_t(y) * image.width() + left) * 4;
        crop.insert(crop.end(), at, at + width * 4);
    }
    return {width, height, std::move(crop)};
}

struct EndCell {
    std::uint64_t id = 0;
    int width = 0;
    ImageBitmap image;
};

void paint_film(Canvas& c, Rect box, const RailDims& d, const std::vector<ImageBitmap>& cells,
                EndCell& tail, int first, int last, Color gray, float alpha) {
    if (cells.empty()) return;
    const int high = std::min(d.h, d.dp(32));
    if (high < 1) return;
    const int tile = d.dp(28), step = d.dp(56) / 2;
    const int count = std::max(1, int(std::ceil((d.w - d.dp(16)) / float(step))));
    const int full = std::max(1, std::min(count + 1, (d.w + step - 1) / step));
    const float radius = d.dp(7) / d.px;
    const Rect film{box.x, box.y + ((d.h - high) / 2) / d.px, d.w / d.px, high / d.px};
    if ((full - 1) * step + tile < d.w ||
        std::any_of(cells.begin(), cells.end(), [](const ImageBitmap& image) { return image.empty(); }))
        c.rect(film, radius, gray.opacity(alpha));
    for (int i = 0; i < full; ++i) {
        const auto at = std::size_t(i) * cells.size() / full;
        const auto& image = cells[at];
        if (image.empty()) continue;
        const int x = i * step;
        const int width = std::min(tile, d.w - x);
        const bool end = x + width == d.w;
        const std::array<float, 4> corners{i == 0 ? radius : 0, end ? radius : 0,
            end ? radius : 0, i == 0 ? radius : 0};
        const auto* pic = &image;
        if (width < tile && !image.gpu_tex()) {
            const int cut = std::max(1, int(std::lround(image.width() * width / float(tile))));
            if (tail.id != image.identity() || tail.width != cut)
                tail = {image.identity(), cut, crop_cell(image, 0, 0, cut, image.height())};
            pic = &tail.image;
        }
        c.image({film.x + x / d.px, film.y, width / d.px, film.h}, *pic, ContentScale::FillBounds,
            corners, Color::hex(0xffffff).opacity(alpha));
    }

    const auto shade = Color::hex(0).opacity(alpha * (127 / 255.f));
    for (const Rect edge : {Rect{film.x, film.y, first / d.px, film.h},
                            Rect{film.x + last / d.px, film.y, (d.w - last) / d.px, film.h}}) {
        if (edge.w <= 0) continue;
        c.clip(edge);
        c.rect(film, radius, shade);
        c.unclip();
    }

    const float grip_h = (high - 2 * d.dp(10)) / d.px + 2;
    if (grip_h <= 0) return;
    for (const int x : {first - d.dp(4), last + d.dp(4)})
        c.rect({film.x + x / d.px - 1, film.y + (film.h - grip_h) / 2, 2, grip_h}, 1,
            Color::hex(0xffffff).opacity(alpha));
}

void paint_tip(Canvas& c, Rect box, const RailDims& d, const ImageBitmap& arrow, int seconds, float x, float scale, float alpha) {
    if (scale <= 0) return;
    const auto label = std::to_string(seconds / 60) + (seconds % 60 < 10 ? ":0" : ":") +
        std::to_string(seconds % 60);
    const auto family = FontFamily::Roboto;
    const auto weight = FontWeight::Normal;
    const float font = d.dp(14) / d.px;
    const float text_h = c.textLine(font, weight, family);
    const float text_w = std::floor(c.measureFace(label, font, weight, family).w * d.px) / d.px;
    const float arrow_w = std::round(14 * d.px) / d.px;
    const float arrow_h = std::round((19 / 3.f) * d.px) / d.px;
    const float body_w = (text_w + 2 * d.dp(8) / d.px) * scale;
    const float body_h = (text_h + d.dp(4) / d.px) * scale;
    const float down = box.y - d.dp(8) / d.px - arrow_h * scale;
    const float y = down - body_h;
    const float tint = alpha * std::min(1.f, scale * 2.f);
    const auto bg = Color::hex(0x1f2b38).opacity(tint * (226 / 255.f));
    c.image({x - arrow_w * scale / 2, down, arrow_w * scale, arrow_h * scale}, arrow,
        ContentScale::FillBounds, {}, bg);
    c.rect({x - body_w / 2, y, body_w, body_h}, d.dp(5) / d.px * scale, bg);
    c.textFace({x - text_w * scale / 2, y + scale}, label, font * scale,
        Color::hex(0xffffff).opacity(tint), weight, family);
}
} // namespace

void NoteTimeline(const m3::Modifier& mod, const NoteRail& rail, bool enabled) {
        const int ms = std::max(1, rail.ms);
    const int first = std::clamp(rail.first, 0, ms);
    const int last = std::clamp(rail.last > 0 ? rail.last : ms, first, ms);
    const auto grab = remember<Grab>("note_grab", {});
    const auto release = [grab] {
        auto next = grab.get();
        if (!next.held) return;
        next.held = false;
        auto stop = std::move(next.stop);
        grab.set(std::move(next));
        if (stop) stop();
    };
    const auto cells = remember("note_frames", [frames = rail.frames] {
        auto result = std::make_shared<std::vector<ImageBitmap>>();
        if (frames) for (const auto& frame : *frames) {
            const int side = std::min(frame.width(), frame.height()) / 2;
            result->push_back(side < 1 || frame.gpu_tex() ? frame : crop_cell(frame,
                (frame.width() - side) / 2, (frame.height() - side) / 2, side, side));
        }
        return result;
    }, rail.frames).get();
    const auto tail = remember<std::shared_ptr<EndCell>>("note_edge", [] {
        return std::make_shared<EndCell>();
    }).get();
    const bool input = enabled && rail.ms > 0 && bool(rail.change) && !cells->empty();
    if (!input && grab.get().held) SideEffect(release);
    DisposableEffect("note_grab", {}, release);
    const float show = animateFloatAsState(grab.get().held && input ? 1.f : 0.f, "note_tip", tween(139, Easing::Linear));
    const float px = density();
    Gestures touch;
    if (input) touch.track = [=, drag = rail.drag, change = rail.change](Pointer phase, TouchAt at) {
        if (phase == Pointer::Up || phase == Pointer::Cancel) { release(); return; }
        const RailDims d{px, int(std::lround(at.box.w * px)), int(std::lround(at.box.h * px))};
        if (d.span() <= 0) return;
        const float x = (at.at.x - at.box.x) * px;
        auto next = grab.get();
        if (phase == Pointer::Down) {
            const int left = d.edge(first, ms), right = d.edge(last, ms);
            const bool begin = std::abs(x - left) <= d.dp(24);
            if (!begin && std::abs(x - right) > d.dp(24)) return;
            const int edge = begin ? left : right;
            grab.set({true, begin ? Grip::First : Grip::Last, int(x - edge), first, last,
                float(edge + d.dp(4) * (begin ? 1 : -1)), drag ? Action([drag] { drag(false); }) : Action{}});
            if (drag) drag(true);
            return;
        }
        if (!next.held) return;
        const int offset = std::clamp(int(x - next.press) - d.dp(16), 0, d.span());
        const int pick = int(std::int64_t(ms) * offset / d.span());
        const int least = std::min(ms, note_trim_min);
        const bool begin = next.grip == Grip::First;
        if (begin) next.first = std::min(pick, std::max(0, next.last - least));
        else next.last = std::max(pick, std::min(ms, next.first + least));
        const int seek = begin ? next.first : next.last;
        next.tip = (float(seek) / ms * d.span()) + 12 * d.px + d.dp(4) * (begin ? -1 : 1);
        grab.set(next);
        change(next.first, next.last, seek);
    };

    const auto bg = colorScheme().background;
    const auto gray = Color::hex(bg.r + bg.g + bg.b < 1.5f ? 0 : 0xf1f1f3);
    const auto hint = grab.get();
    CanvasDraw(mod.input(input).gestures(std::move(touch)).preserveFocus().key("round_timeline"),
        [=](Canvas& c, Rect box, float alpha) {
            const RailDims d{px, int(std::lround(box.w * px)), int(std::lround(box.h * px))};
            if (d.span() <= 0) return;
            paint_film(c, box, d, *cells, *tail, d.edge(first, ms), d.edge(last, ms), gray, alpha);
            const int time = hint.grip == Grip::First ? hint.first : hint.last;
            paint_tip(c, box, d, rail.arrow, time / 1000, box.x + hint.tip / px, show, alpha);
        }, {}, DrawTime::Content);
}

} // namespace m3
