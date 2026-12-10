#include <m3/figure.hpp>

namespace m3 {
namespace {

constexpr float pi = 3.14159265359f;
constexpr float star_tip = -.1f * pi;
constexpr float grip_min = 7.f;
constexpr float head_ratio = .4330127f;
constexpr float head_drag = 5.5f * head_ratio;

Vec2 operator+(Vec2 a, Vec2 b) { return {a.x + b.x, a.y + b.y}; }
Vec2 operator-(Vec2 a, Vec2 b) { return {a.x - b.x, a.y - b.y}; }
Vec2 operator*(Vec2 v, float f) { return {v.x * f, v.y * f}; }
float dot(Vec2 a, Vec2 b) { return a.x * b.x + a.y * b.y; }
float length(Vec2 v) { return std::hypot(v.x, v.y); }
Vec2 unit(Vec2 v) {
    const auto len = length(v);
    return len > .01f ? v * (1.f / len) : Vec2{0.f, 1.f};
}

Vec2 turn(Vec2 v, float angle) {
    const auto c = std::cos(angle), s = std::sin(angle);
    return {v.x * c - v.y * s, v.x * s + v.y * c};
}

Vec2 pos(Rect rect, Vec2 at) { return {rect.x + at.x * rect.w, rect.y + at.y * rect.h}; }
Vec2 span(Rect rect, Vec2 d) { return {d.x * rect.w, d.y * rect.h}; }
Vec2 norm(Rect rect, Vec2 at) { return {(at.x - rect.x) / rect.w, (at.y - rect.y) / rect.h}; }
float edge(Rect rect) { return std::min(rect.w, rect.h); }

float line_gap(Vec2 point, Vec2 a, Vec2 b) {
    const auto ab = b - a;
    const float ratio = std::clamp(dot(point - a, ab) / std::max(.0001f, dot(ab, ab)), 0.f, 1.f);
    return length(point - (a + ab * ratio));
}

struct Knob { FigGrip role; Vec2 at; };
struct Knobs {
    std::array<Knob, 6> data{};
    std::size_t count = 0;
    void push(FigGrip role, Vec2 at) { data[count++] = {role, at}; }
    const Knob* begin() const { return data.data(); }
    const Knob* end() const { return data.data() + count; }
};

constexpr std::array<std::pair<FigGrip, Vec2>, 4> corners{{
    {FigGrip::TL, {-1, -1}}, {FigGrip::TR, {1, -1}},
    {FigGrip::BR, {1, 1}}, {FigGrip::BL, {-1, 1}}
}};

Knobs knobs(const InkGeom& shape, Rect photo) {
    const auto center = pos(photo, shape.center);
    const auto radius = span(photo, shape.radius);
    Knobs result;
    switch (shape.kind) {
        case InkFig::Circle:
            result.push(FigGrip::Radius, center + Vec2{radius.x, 0});
            break;
        case InkFig::Star:
            result.push(FigGrip::Radius, center + turn({radius.x, 0}, shape.angle + star_tip));
            break;
        case InkFig::Rect:
        case InkFig::Bubble:
            for (const auto& [role, sign] : corners)
                result.push(role, center + turn({sign.x * radius.x, sign.y * radius.y}, shape.angle));
            result.push(FigGrip::Rotate, center + turn({0, -radius.y}, shape.angle));
            if (shape.kind == InkFig::Bubble) result.push(FigGrip::Tail, pos(photo, shape.tail));
            break;
        case InkFig::Arrow: {
            const auto joint = pos(photo, shape.joint);
            const auto head = shape.head * edge(photo) / head_drag;
            result.push(FigGrip::Tip, center);
            result.push(FigGrip::Head, center + unit(joint - center) * head);
            result.push(FigGrip::Bend, joint);
            result.push(FigGrip::Tail, pos(photo, shape.tail));
            break;
        }
    }
    return result;
}

float fig_gap(const InkGeom& shape, Rect photo, Vec2 at) {
    const auto center = pos(photo, shape.center);
    const auto radius = span(photo, shape.radius);
    switch (shape.kind) {
        case InkFig::Circle:
        case InkFig::Star:
            return length(at - center) - std::min(radius.x, radius.y);
        case InkFig::Rect:
        case InkFig::Bubble: {
            const auto local = turn(at - center, -shape.angle);
            const auto gap = length({std::max(0.f, std::abs(local.x) - radius.x),
                                     std::max(0.f, std::abs(local.y) - radius.y)});
            return shape.kind == InkFig::Bubble ? std::min(gap, line_gap(at, center, pos(photo, shape.tail))) : gap;
        }
        case InkFig::Arrow:
            const auto joint = pos(photo, shape.joint), tail = pos(photo, shape.tail);
            auto previous = center;
            float gap = length(at - center);
            constexpr int steps = 16;
            for (int i = 1; i <= steps; ++i) {
                const float t = float(i) / steps, u = 1 - t;
                const auto next = center * (u * u) + joint * (2 * u * t) + tail * (t * t);
                gap = std::min(gap, line_gap(at, previous, next));
                previous = next;
            }
            return gap;
    }
    return 0;
}

Vec2 tail_pos(Vec2 target, Vec2 center, Vec2 radius, float angle) {
    auto p = turn(target - center, -angle);
    if (std::abs(p.x) > radius.x || std::abs(p.y) > radius.y) return target;
    if (radius.x - std::abs(p.x) < radius.y - std::abs(p.y)) p.x = std::copysign(radius.x, p.x);
    else p.y = std::copysign(radius.y, p.y);
    return center + turn(p, angle);
}

void dash(Canvas& c, Vec2 a, Vec2 b, float alpha) {
    const auto len = length(b - a);
    if (len <= .1f) return;
    const auto dir = (b - a) * (1.f / len);
    for (float i = 0; i < len; i += 16) {
        const auto start = a + dir * i, end = a + dir * std::min(i + 8, len);
        c.line(start + Vec2{0, 1}, end + Vec2{0, 1}, 1.2f, Color::hex(0).opacity(alpha * .28f));
        c.line(start, end, .8f, Color::hex(0xffffff).opacity(alpha * .88f));
    }
}

ImageBitmap icon_bitmap(InkFig kind, bool fill) {
    constexpr int px = 72;
    static std::array<std::array<ImageBitmap, 2>, 5> icons;
    auto& image = icons[static_cast<std::size_t>(kind)][fill];
    if (!image.empty()) return image;
    auto shape = new_fig(kind, {px, px}, 2.8f, fill);
    shape.radius = {.30f, .30f};
    shape.round = .075f;
    if (kind == InkFig::Bubble) {
        shape.center = {.5f, .44f};
        shape.radius.y = .23f;
        shape.tail = {.38f, .79f};
    }
    if (kind == InkFig::Arrow) {
        shape.center = {.75f, .27f};
        shape.joint = {.5f, .5f};
        shape.tail = {.25f, .74f};
        shape.head = .25f;
    }
    StoryInk ink;
    ink.paths.push_back({InkTool::Pen, Color::hex(0xffffff), .065f, {}, shape});
    image = flatten_ink(ImageBitmap(px, px, std::vector<std::uint8_t>(px * px * 4)), ink, {});
    return image;
}

} // namespace

InkGeom new_fig(InkFig kind, Size photo, float density, bool fill) {
    const auto short_px = std::min(photo.w, photo.h);
    const Vec2 radius{short_px / (5.f * photo.w), short_px / (5.f * photo.h)};
    InkGeom shape{kind, {.5f, .5f}, radius, {}, {}, 0, 32.f * density / 1080.f, 0, fill};
    if (kind == InkFig::Bubble) shape.tail = {.5f + radius.x * .8f, .5f + radius.y * 1.3f};
    if (kind == InkFig::Arrow) {
        shape.center = {.5f, 1.f / 3};
        shape.joint = {.5f, .5f};
        shape.tail = {.5f, 2.f / 3};
        shape.head = photo.h / (6.f * short_px) * head_ratio;
    }
    return shape;
}

std::optional<FigDrag> grab_fig(const InkGeom& shape, Rect photo, Vec2 at, float width) {
    if (photo.w <= 0 || photo.h <= 0) return {};
    Knob best{FigGrip::Move, {}};
    float limit = std::clamp(.075f * edge(photo), 8.f, 22.f);
    for (const auto& knob : knobs(shape, photo)) {
        const auto dist = length(at - knob.at);
        if (dist >= limit) continue;
        best = knob;
        limit = dist;
    }
    if (best.role == FigGrip::Move) {
        const auto margin = shape.kind == InkFig::Arrow ? .10f * edge(photo) : 22.f;
        if (fig_gap(shape, photo, at) > margin + width * edge(photo) * .5f) return {};
        best.at = at;
    }
    return FigDrag{shape, best.role, best.at - at, at};
}

void move_fig(InkGeom& shape, const FigDrag& drag, Rect photo, Vec2 at) {
    const auto& base = drag.from;
    auto target = norm(photo, at + drag.offset);
    target = {std::clamp(target.x, -1.f, 2.f), std::clamp(target.y, -1.f, 2.f)};
    const auto center = pos(photo, base.center), point = pos(photo, target);
    const auto radius = span(photo, base.radius);
    const auto delta = point - center;
    auto next = base;
    switch (drag.grip) {
        case FigGrip::Move: {
            const auto requested = base.center + target - norm(photo, drag.start);
            const Vec2 inset{std::min(.5f, 5 / photo.w), std::min(.5f, 5 / photo.h)};
            next.center = {std::clamp(requested.x, inset.x, 1 - inset.x),
                           std::clamp(requested.y, inset.y, 1 - inset.y)};
            const auto shift = next.center - base.center;
            if (base.kind == InkFig::Arrow) next.joint = base.joint + shift;
            if (base.kind == InkFig::Arrow || base.kind == InkFig::Bubble) next.tail = base.tail + shift;
            break;
        }
        case FigGrip::Radius: {
            const auto size = std::clamp(length(delta), grip_min, std::max(grip_min, edge(photo) * 1.5f));
            next.radius = {size / photo.w, size / photo.h};
            if (base.kind == InkFig::Star && length(delta) > grip_min)
                next.angle = std::atan2(delta.y, delta.x) - star_tip;
            break;
        }
        case FigGrip::Rotate:
            if (length(delta) > grip_min) next.angle = std::atan2(delta.y, delta.x) + pi * .5f;
            break;
        case FigGrip::TL:
        case FigGrip::TR:
        case FigGrip::BR:
        case FigGrip::BL: {
            const auto corner = std::find_if(corners.begin(), corners.end(),
                [&](const auto& entry) { return entry.first == drag.grip; });
            const auto sign = corner->second;
            const auto opposite = center - turn({sign.x * radius.x, sign.y * radius.y}, base.angle);
            const auto along = turn(point - opposite, -base.angle);
            const Vec2 full{sign.x * std::max(grip_min * 2, sign.x * along.x),
                            sign.y * std::max(grip_min * 2, sign.y * along.y)};
            next.center = norm(photo, opposite + turn(full * .5f, base.angle));
            next.radius = {std::abs(full.x) / (2 * photo.w), std::abs(full.y) / (2 * photo.h)};
            if (base.kind == InkFig::Bubble) next.tail = norm(photo, tail_pos(
                pos(photo, base.tail), pos(photo, next.center), span(photo, next.radius), base.angle));
            break;
        }
        case FigGrip::Tip: next.center = target; break;
        case FigGrip::Bend: next.joint = target; break;
        case FigGrip::Tail:
            next.tail = base.kind == InkFig::Bubble ? norm(photo, tail_pos(point, center, radius, base.angle)) : target;
            break;
        case FigGrip::Head: {
            const auto v = pos(photo, base.joint) - center;
            const auto min = .04f * edge(photo);
            const auto limit = std::max(min, length(v) * head_drag * .5f);
            next.head = std::clamp(dot(delta, unit(v)) * head_drag, min, limit) / edge(photo);
            break;
        }
    }
    // Paint color, weight and fill are independent of the geometric grab.
    next.fill = shape.fill;
    shape = next;
}

void fig_dots(Canvas& c, const InkGeom& shape, Rect photo, float alpha) {
    if (shape.kind == InkFig::Arrow) {
        const auto bend = pos(photo, shape.joint);
        dash(c, pos(photo, shape.center), bend, alpha);
        dash(c, bend, pos(photo, shape.tail), alpha);
    }
    for (const auto& knob : knobs(shape, photo)) {
        const auto rgb = knob.role == FigGrip::Tip || knob.role == FigGrip::Rotate ? 0x2cd058 : 0x007aff;
        const Rect dot{knob.at.x - 5, knob.at.y - 5, 10, 10};
        c.rect(dot, 5, Color::hex(rgb).opacity(alpha));
        c.stroke(dot, 5, 1, Color::hex(0xffffff).opacity(alpha));
    }
}

void fig_icon(Canvas& c, Rect box, InkFig kind, float fill, Color color) {
    if (fill < .999f) c.image(box, icon_bitmap(kind, false), ContentScale::Fit, {}, color);
    if (fill > .001f) {
        const Vec2 center{box.x + box.w * .5f, box.y + box.h * .5f};
        const float radius = std::hypot(box.w, box.h) * .5f * fill;
        c.image_fx(box, icon_bitmap(kind, true), ContentScale::Fit, {}, color, {center, radius});
    }
}

} // namespace m3
