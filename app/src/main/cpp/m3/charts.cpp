#include <m3/charts.hpp>
#include <m3/card.hpp>
#include <m3/components.hpp>

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <ctime>
#include <limits>
#include <memory>
#include <optional>
#include <utility>

namespace m3 {
namespace {

using Span = std::pair<int, int>;
constexpr TextOptions single{1, false, TextAlign::Start, TextOverflow::Ellipsis};
constexpr TextOptions wrap{3, true, TextAlign::Start, TextOverflow::Ellipsis};

const PlotKeys week_key{"week_day_", {{"Monday", Color::hex(0x438ecb)}, {"Tuesday", Color::hex(0x4aa87b)},
    {"Wednesday", Color::hex(0xdc8a37)}, {"Thursday", Color::hex(0x9266c7)}, {"Friday", Color::hex(0xd56078)},
    {"Saturday", Color::hex(0x389eab)}, {"Sunday", Color::hex(0xb57550)}}};
struct StatBands {
    PlotKeys keys;
    std::vector<StatView> days;
    unsigned mask;
    std::array<float, 16> fade{};
};

struct CountSpan {
    std::int64_t low, high;
};

CountSpan band_span(const StatBands& bands, Span range) {
    CountSpan span{std::numeric_limits<std::int64_t>::max(), 0};
    for (int day = range.first; day <= range.second; ++day) {
        for (std::size_t i = 0; i < bands.keys.rows.size(); ++i) {
            if (!(bands.mask & (1u << i))) continue;
            span.low = std::min(span.low, bands.days[day].counts[i]);
            span.high = std::max(span.high, bands.days[day].counts[i]);
        }
    }
    return span;
}

struct AxisBase {
    std::int64_t value = 0;
    double shift = 0;

    double above(std::int64_t count) const {
        // Subtract in integer precision even when adjacent counts exceed the float range of exact integers.
        if (value > 0 && count >= 0) return static_cast<double>(count - value) - shift;
        return static_cast<double>(count) - value - shift;
    }
};

AxisBase axis_base(std::int64_t value, const char* key) {
    const auto target = static_cast<float>(value);
    return {value, static_cast<double>(animateFloatAsState(target, key, tween(400))) - target};
}

void draw_bars(Canvas& canvas, const StatBands& stack, int day, Rect box, double scale, float alpha) {
    for (std::size_t i = 0; i < stack.keys.rows.size(); ++i) {
        const auto count = stack.days[day].counts[i];
        const float height = std::min(box.h, static_cast<float>(static_cast<double>(count) * scale * stack.fade[i]));
        if (height <= 0) continue;
        box.y -= height;
        box.h -= height;
        canvas.rect({box.x, box.y, box.w, height}, 0, stack.keys.rows[i].ink.opacity(alpha));
    }
}

void draw_move(Canvas& canvas, const StatBands& bands, int day, Rect cell, double peak,
               bool connect, bool dot, float alpha, AxisBase base = {}) {
    const float x = cell.x + cell.w * .5f, floor = cell.y + cell.h;
    for (std::size_t i = 0; i < bands.keys.rows.size(); ++i) {
        if (bands.fade[i] <= 0) continue;
        const auto ink = bands.keys.rows[i].ink.opacity(alpha * bands.fade[i]);
        const auto y = [&](int d) { return floor - static_cast<float>(base.above(bands.days[d].counts[i]) / peak) * cell.h; };
        const Vec2 point{x, y(day)};
        if (connect) canvas.line({x - cell.w, y(day - 1)}, point, 2, ink);
        if (dot) canvas.rect({x - 3, point.y - 3, 6, 6}, 3, ink);
    }
}

std::string stat_time(std::int64_t time, const char* format) {
    const auto stamp = static_cast<std::time_t>(time);
    std::tm date{};
    char label[52];
    return gmtime_r(&stamp, &date) && std::strftime(label, sizeof(label), format, &date) ? label : "";
}

std::string axis_num(double value) {
    if (value < 1.e3) return std::to_string(static_cast<std::int64_t>(value));
    const double unit = value >= 1.e12 ? 1.e12 : value >= 1.e9 ? 1.e9 : value >= 1.e6 ? 1.e6 : 1.e3;
    const char* suffix = unit == 1.e12 ? "T" : unit == 1.e9 ? "B" : unit == 1.e6 ? "M" : "K";
    char label[32];
    std::snprintf(label, sizeof(label), "%.3g%s", value / unit, suffix);
    return label;
}

double axis_step(std::int64_t maximum) {
    const double raw = std::max(1., static_cast<double>(maximum) / 4);
    const double power = std::pow(10., std::floor(std::log10(raw)));
    const double choose = raw / power;
    return power * (choose <= 1 ? 1 : choose <= 2 ? 2 : choose <= 5 ? 5 : 10);
}

struct StatGrid {
    double step;
    int lines;
    float alpha = 1;
    std::int64_t base = 0;

    double top() const { return step * lines; }
    // The same marks retain their animation when the chart retargets mid-transition.
    bool operator==(const StatGrid& rhs) const { return step == rhs.step && lines == rhs.lines && base == rhs.base; }
};

StatGrid act_grid(CountSpan span) {
    const auto diff = span.high - span.low;
    if (diff == 0) return {1, 2, 1, span.low - 1};
    if (diff < 6) return {1, static_cast<int>(diff), 1, span.low};
    if (diff < 12) return {2, static_cast<int>((diff + 1) / 2), 1, span.low};
    return {static_cast<double>(diff) / 5, 5, 1, span.low};
}

std::vector<StatGrid> axis_grids(StatGrid goal, bool stacked) {
    if (!stacked) return {goal};
    const auto kept = remember<std::vector<StatGrid>>("view_grids", {goal});
    auto grids = kept.get();
    const bool added = std::find(grids.begin(), grids.end(), goal) == grids.end();
    if (added) grids.push_back(goal);
    for (auto& grid : grids) {
        // Mount new marks at zero. The next composition fades them in at their data coordinates.
        const bool active = grid == goal;
        const auto key = "view_ticks_" + std::to_string(grid.step) + "_" + std::to_string(grid.lines) +
            "_" + std::to_string(grid.base);
        grid.alpha = animateFloatAsState(active && !added ? 1.f : 0.f, key, tween(400));
    }
    grids.erase(std::remove_if(grids.begin(), grids.end(), [&](const StatGrid& grid) {
        return !(grid == goal) && grid.alpha <= 0;
    }), grids.end());
    if (grids != kept.get()) kept.set(grids);
    return grids;
}

float plot_x(TouchAt at) { return std::clamp(at.at.x - at.box.x, 0.f, std::max(0.f, at.box.w)); }

Gestures pick_hit(const State<Span>& span, const State<int>& sel, int count, int min_gap,
                  std::int64_t first_day, bool detail = false) {
    struct RangeDrag {
        Span before, anchor;
        int selected, edge;
        float x;
    };
    const auto drag = remember<std::optional<RangeDrag>>("picker_drag", {}, first_day, count, min_gap, detail);
    const auto set = [=](Span next) {
        if (next == span.get()) return;
        span.set(next);
        if (detail || sel.get() < next.first || sel.get() > next.second) sel.set(-1);
    };
    Gestures move;
    move.track = [=](Pointer phase, TouchAt at) {
        const float step = std::max(1.f, at.box.w) / count, x = plot_x(at);
        if (phase == Pointer::Down) {
            auto range = span.get();
            const auto before = range;
            const int selected = sel.get();
            const float left = range.first * step, right = (range.second + 1) * step;
            const float dl = std::abs(x - left), dr = std::abs(x - right);
            const int edge = std::min(dl, dr) < 13 ? (dl <= dr ? -1 : 1) : 0;
            if (edge == 0 && (x < left || x > right)) {
                const int width = range.second - range.first;
                const int first = std::clamp(static_cast<int>(x / step) - width / 2, 0, count - width - 1);
                range = {first, first + width};
                set(range);
            }
            drag.set(RangeDrag{before, range, selected, edge, x});
        } else if (const auto touch = drag.get()) {
            if (phase != Pointer::Move) {
                if (phase == Pointer::Cancel) {
                    span.set(touch->before);
                    sel.set(touch->selected);
                }
                drag.set({});
                return;
            }
            const auto range = touch->anchor;
            const int shift = static_cast<int>(std::round((x - touch->x) / step));
            if (touch->edge < 0) set({std::clamp(range.first + shift, 0, range.second - min_gap), range.second});
            else if (touch->edge > 0) set({range.first, std::clamp(range.second + shift, range.first + min_gap, count - 1)});
            else {
                const int delta = std::clamp(shift, -range.first, count - range.second - 1);
                set({range.first + delta, range.second + delta});
            }
        }
    };
    return move;
}

void pick_box(Canvas& canvas, Rect box, int count, Span range, Color color, Color handle, float alpha) {
    const float step = box.w / count;
    const float left = box.x + range.first * step, right = box.x + (range.second + 1) * step;
    const Rect window{left + 1, box.y + 1, std::max(0.f, right - left - 2), box.h - 2};
    canvas.stroke(window, 7, 1.5f, color.opacity(alpha));
    for (const float edge : {left + 4, right - 4}) {
        canvas.rect({edge - 3, box.y + 2, 6, box.h - 4}, 3, color.opacity(alpha));
        canvas.line({edge, box.y + 14}, {edge, box.y + box.h - 14}, 1.3f, handle.opacity(alpha));
    }
}

void StatPick(const std::vector<StatPt>& days, const StatPlot& plot, const State<Span>& span,
              const State<int>& sel, const std::shared_ptr<const StatBands>& stack) {
    const int count = static_cast<int>(days.size());
    const auto move = pick_hit(span, sel, count, 1, days.front().day);
    const auto scheme = colorScheme();
    const auto range = span.get();
    const auto color = plot.ink;
    std::int64_t maximum = 1;
    for (const auto& day : days) maximum = std::max(maximum, day.value);
    AxisBase base;
    double extent = static_cast<double>(maximum);
    if (plot.fit_min && stack->mask) {
        const auto limits = band_span(*stack, {0, count - 1});
        const bool flat = limits.low == limits.high;
        base = axis_base(limits.low - int(flat), "act_picker_min");
        extent = flat ? 2 : static_cast<double>(limits.high - limits.low);
    }
    const double peak = stack ? std::max(1.f, animateFloatAsState(static_cast<float>(extent),
        "view_picker_max", tween(400))) : extent;
    CanvasDraw(Modifier{}.fillMaxWidth().height(40).gestures(move).key(plot.range),
        [=](Canvas& canvas, Rect box, float alpha) {
            const float step = box.w / count;
            const float floor = box.y + box.h - 5;
            if (plot.line_pick) canvas.clip(box);
            for (int i = 0; i < count; ++i) {
                const float shade = alpha * (i < range.first || i > range.second ? .25f : .75f);
                if (plot.line_pick) {
                    const Rect cell{box.x + i * step, box.y + 5, step, box.h - 10};
                    if (stack) draw_move(canvas, *stack, i, cell, peak, i > 0, false, shade, base);
                    else if (i > 0) {
                        const auto y = [&](int day) { return floor - static_cast<float>(days[day].value / peak) * cell.h; };
                        canvas.line({cell.x - step * .5f, y(i-1)}, {cell.x + step * .5f, y(i)}, 2, color.opacity(shade));
                    }
                    continue;
                }
                if (stack) {
                    draw_bars(canvas, *stack, i, {box.x + i * step, floor, step * .96f, box.h - 10},
                        (box.h - 10) / peak, shade);
                    continue;
                }
                const float height = static_cast<float>(days[i].value) / maximum * (box.h - 10);
                if (height > 0) canvas.rect({box.x + i * step, floor - height, step * .82f, height}, 1,
                    color.opacity(alpha * (i < range.first || i > range.second ? .25f : .55f)));
            }
            if (plot.line_pick) canvas.unclip();
            pick_box(canvas, box, count, range, color, scheme.onPrimary, alpha);
        });
}

void StatLegend(Canvas& canvas, Rect box, float x, float font, float alpha, const StatBands& stack,
                int day, const Scheme& scheme) {
    const auto date = stat_time(stack.days[day].day, "%b %d, %Y");
    float card = canvas.measure(date, font, FontWeight::Bold).w + 20;
    int rows = 0;
    std::vector<std::string> values(stack.keys.rows.size());
    for (std::size_t i = 0; i < stack.keys.rows.size(); ++i) {
        if (!(stack.mask & (1u << i))) continue;
        ++rows;
        values[i] = std::to_string(stack.days[day].counts[i]);
        card = std::max(card, canvas.measure(stack.keys.rows[i].label, font).w +
            canvas.measure(values[i], font, FontWeight::Bold).w + 34);
    }
    card = std::min(card, box.w);
    const float left = std::clamp(x - card / 2, box.x, box.x + std::max(0.f, box.w - card));
    const float line = font + 6;
    canvas.rect({left, box.y + 4, card, (rows + 1) * line + 12}, 10, scheme.surfaceBright.opacity(alpha));
    float y = box.y + 10;
    canvas.text({left + 10, y}, date, font, scheme.onSurface.opacity(alpha), FontWeight::Bold);
    for (std::size_t i = 0; i < values.size(); ++i) {
        if (values[i].empty()) continue;
        y += line;
        canvas.rect({left + 10, y + (font - 5) / 2, 5, 5}, 2.5f, stack.keys.rows[i].ink.opacity(alpha));
        canvas.text({left + 20, y}, stack.keys.rows[i].label, font, scheme.onSurfaceVariant.opacity(alpha));
        canvas.text({left + card - 10 - canvas.measure(values[i], font, FontWeight::Bold).w, y},
            values[i], font, scheme.onSurface.opacity(alpha), FontWeight::Bold);
    }
}

void StatChip(const State<unsigned>& shown, const PlotKeys& keys, std::size_t i, float width, bool enabled) {
    const auto bit = 1u << i;
    const auto id = keys.prefix + std::to_string(i);
    const auto check = animateFloatAsState((shown.get() & bit) ? 1.f : 0.f,
        id + "_check", tween(300, Easing::SineInOut));
    const auto shake = remember<float>(id + "_shake", 0.f);
    const auto motion = rememberCoroutineScope(id + "_motion");
    const auto job = remember<Job>(id + "_job", {});
    Gestures hit;
    hit.tap = [=](TouchAt) {
        const auto next = shown.get() ^ bit;
        if (next) {
            shown.set(next);
            return;
        }
        job.get().cancel();
        job.set(motion.launch([shake](const TaskContext& tick) {
            constexpr float pi = 3.14159265f;
            const float t = std::min(1.f, static_cast<float>(tick.elapsed / .3));
            const float x = .5f - .5f * std::cos(pi * t);
            shake.set(16.f * x * (1.f - x) * std::sin(4.f * pi * x));
            return t >= 1 ? TaskStep::done() : TaskStep::nextFrame();
        }));
    };
    hit.hold = [shown, bit](TouchAt) { shown.set(bit); };
    const auto white = Color::hex(0xffffff);
    const auto face = card_fill();
    const auto fill = mix(keys.rows[i].ink, Color::hex(0), .33f);
    const auto ink = !enabled ? colorScheme().outline :
        luma(face) < .5f ? mix(keys.rows[i].ink, white, .18f) : fill;
    const float slide = std::min(1.f, check * 2);
    const float mark = std::max(0.f, check * 2 - 1);
    Box(Modifier{}.size(width, 39).gestures(enabled ? hit : Gestures{}).padding(3.5f), [&] {
        Box(Modifier{}.fillMaxSize().offset(shake.get(), 0).radius(17.5f)
                .background(mix(face, fill, slide)).border(mix(ink, fill, slide), 1.5f).key(id), [&] {
            Text(keys.rows[i].label, single, 14, Modifier{}.offset(8 * slide, 0),
                mix(ink, white, slide), FontWeight::Medium);
            if (mark > 0) CanvasDraw(Modifier{}.fillMaxSize().input(false),
                [mark, white](Canvas& canvas, Rect box, float alpha) {
                    const Vec2 pivot{box.x + 14.3f, box.y + box.h / 2 + 3.6f};
                    canvas.line(pivot, {pivot.x - 3.6f * mark, pivot.y - 3.6f * mark}, 1.8f, white.opacity(alpha));
                    canvas.line(pivot, {pivot.x + 7.2f * mark, pivot.y - 7.2f * mark}, 1.8f, white.opacity(alpha));
                });
        }, Alignment::Center);
    });
}

void StatKey(const State<unsigned>& shown, const PlotKeys& keys, unsigned avail = ~0u) {
    const auto n = keys.rows.size();
    const float space = std::max(1.f, windowSize().w - 2 * (card_gap + 14));
    std::vector<std::size_t> items;
    std::vector<float> widths(n);
    for (std::size_t i = 0; i < n; ++i) {
        if (keys.used_only && !(avail & (1u << i))) continue;
        items.push_back(i);
        widths[i] = std::min(space, std::ceil(textSize(keys.rows[i].label, 14, FontWeight::Medium).w) + 51);
    }
    Column(Modifier{}.fillMaxWidth(), [&] {
        std::size_t first = 0;
        while (first < items.size()) {
            auto end = first + 1;
            float used = widths[items[first]];
            while (end < items.size() && used + widths[items[end]] <= space) {
                used += widths[items[end]];
                ++end;
            }
            Row(Modifier{}.fillMaxWidth(), [&] {
                for (auto slot = first; slot < end; ++slot) {
                    const auto i = items[slot];
                    StatChip(shown, keys, i, widths[i], avail & (1u << i));
                }
            });
            first = end;
        }
    });
}

void chart_body(std::vector<StatPt> days, const StatPlot& plot,
                const std::vector<StatView>& views, const PlotKeys& keys) {
    const auto scheme = colorScheme();
    const auto color = plot.ink;
    const std::string prefix = std::string(plot.plot) + "_";
    const float font = 12 * fontScale();
    auto avail = (1u << keys.rows.size()) - 1;
    int rows = 0;
    if (!views.empty()) {
        for (std::size_t i = 0; i < keys.rows.size(); ++i) {
            if (views.front().counts[i] < 0 || (keys.used_only && std::none_of(views.begin(), views.end(),
                [i](const StatView& day) { return day.counts[i] > 0; }))) avail &= ~(1u << i);
            else ++rows;
        }
    }
    const auto shown = remember<unsigned>(prefix + "shown", avail, avail);
    std::shared_ptr<StatBands> stack;
    if (!views.empty()) {
        const auto mask = shown.get();
        stack = std::make_shared<StatBands>(StatBands{keys, views, mask});
        days.reserve(views.size());
        for (const auto& day : views) {
            std::int64_t total = 0;
            for (std::size_t i = 0; i < keys.rows.size(); ++i)
                if (mask & (1u << i))
                    total = plot.line ? std::max(total, day.counts[i]) : total + std::min(day.counts[i], INT64_MAX - total);
            days.push_back({day.day, total});
        }
    }
    const auto key = std::to_string(days.front().day) + ":" + std::to_string(days.size());
    const auto span = remember<Span>(prefix + "span", Span{0, static_cast<int>(days.size()) - 1}, key);
    const auto sel = remember<int>(prefix + "sel", -1, key);
    const auto drag = remember<float>(prefix + "drag", 0.f);
    const auto width = remember<float>(prefix + "width", 1.f);
    const auto range = span.get();
    const int count = range.second - range.first + 1;
    const int picked = sel.get();
    if (stack) {
        for (std::size_t i = 0; i < keys.rows.size(); ++i) {
            if (avail & (1u << i))
                stack->fade[i] = animateFloatAsState((stack->mask & (1u << i)) ? 1.f : 0.f,
                    keys.prefix + std::to_string(i), tween(400));
        }
    }
    std::int64_t maximum = 1;
    for (int i = range.first; i <= range.second; ++i) maximum = std::max(maximum, days[i].value);
    const double step = axis_step(maximum);
    const auto goal = plot.fit_min && avail ? act_grid(band_span(*stack, range)) :
        StatGrid{step, static_cast<int>(std::ceil(static_cast<double>(maximum) / step))};
    const auto base = plot.fit_min ? axis_base(goal.base, "act_plot_min") : AxisBase{};
    const auto grids = axis_grids(goal, bool(stack));
    const double peak = stack ? std::max(1.f, animateFloatAsState(static_cast<float>(goal.top()),
        "view_plot_max", tween(400))) : goal.top();
    const auto select = [=](float x, float w) {
        sel.set(range.first + std::clamp(static_cast<int>(x / std::max(1.f, w) * count), 0, count - 1));
    };
    Gestures touch;
    touch.tap = [=](TouchAt at) {
        const auto previous = sel.get();
        select(plot_x(at), at.box.w);
        if (sel.get() == previous) sel.set(-1);
    };
    touch.press_at = [=](TouchAt at) { drag.set(plot_x(at)); width.set(at.box.w); };
    // Horizontal selection leaves vertical scrolling to the page.
    touch.drag = [=](float delta) { select(drag.get() + delta, width.get()); };

    Column(card_face().padding(14, 12).key(plot.card), [&] {
        Row(Modifier{}.fillMaxWidth(), [&] {
            Text(plot.title, 17, Modifier{}.weight(1), scheme.onSurface, FontWeight::Medium);
            auto date = stat_time(days[range.first].day, plot.hourly ? "%H:%M" : "%b %d");
            if (count > 1) date += " – " + stat_time(days[range.second].day, plot.hourly ? "%H:%M" : "%b %d");
            Text(date, single, 12, {}, scheme.onSurfaceVariant);
        }, 6, Arrangement::Start, Alignment::CenterVertically);
        if (!plot.note.empty()) Text(plot.note, wrap, 12, {}, scheme.onSurfaceVariant);
        const float plot_h = stack ? std::max(204.f, (rows + 1) * (font + 6) + 24) : 160.f;
        CanvasDraw(Modifier{}.fillMaxWidth().height(plot_h).gestures(touch).key(plot.plot),
            [=](Canvas& canvas, Rect box, float alpha) {
                const float floor = box.y + box.h - font - 8, height = box.h - 2 * font - 13;
                const float cell = box.w / count;
                canvas.line({box.x, floor}, {box.x + box.w, floor}, 1, scheme.outline.opacity(alpha * .32f));
                for (const auto& grid : grids) {
                    if (grid.alpha <= 0) continue;
                    const float spacing = static_cast<float>(grid.step / peak * height);
                    for (int line = plot.fit_min ? 0 : 1; line <= grid.lines; ++line) {
                        const double mark = std::floor(line * grid.step);
                        const float y = plot.fit_min ? floor - static_cast<float>((base.above(grid.base) + mark) / peak * height) :
                            floor - line * spacing;
                        if (y < floor - height - .01f) break;
                        if (y > floor + .01f) continue;
                        canvas.line({box.x, y}, {box.x + box.w, y}, 1, scheme.outline.opacity(alpha * grid.alpha * .32f));
                        if (spacing >= font + 2) {
                            auto label = axis_num(grid.base + mark);
                            if (plot.fit_min && grid.base > 0 && grid.step < grid.base * .001)
                                label = std::to_string(static_cast<std::uint64_t>(grid.base) + static_cast<std::uint64_t>(mark));
                            canvas.text({box.x, y - font - 2}, label, font, scheme.onSurfaceVariant.opacity(alpha * grid.alpha));
                        }
                    }
                }
                Vec2 last{};
                if (plot.line && stack) canvas.clip({box.x, floor - height - 3, box.w, height + 6});
                for (int i = range.first; i <= range.second; ++i) {
                    const float x = box.x + (i - range.first + .5f) * cell;
                    const float value = static_cast<float>(static_cast<double>(days[i].value) / peak);
                    const Vec2 point{x, floor - value * height};
                    if (plot.line && stack) {
                        draw_move(canvas, *stack, i, {x - cell / 2, floor - height, cell, height}, peak,
                            i > range.first, count == 1 || i == picked, alpha, base);
                    } else if (plot.line) {
                        if (i > range.first) canvas.line(last, point, 2, color.opacity(alpha));
                        if (count == 1 || i == picked) canvas.rect({x - 3, point.y - 3, 6, 6}, 3, color.opacity(alpha));
                    } else if (stack) {
                        const float bar = cell * .94f;
                        draw_bars(canvas, *stack, i, {x - bar / 2, floor, bar, height}, height / peak,
                            alpha * (picked < 0 || i == picked ? 1.f : .42f));
                    } else if (value > 0) {
                        const float bar = std::min(36.f, cell * .68f);
                        canvas.rect({x - bar / 2, point.y, bar, value * height}, 3,
                            color.opacity(alpha * (picked < 0 || i == picked ? 1.f : .42f)));
                    }
                    last = point;
                }
                if (plot.line && stack) canvas.unclip();
                const auto from = stat_time(days[range.first].day, plot.hourly ? "%H:%M" : "%b %d");
                canvas.text({box.x, floor + 4}, from, font, scheme.onSurfaceVariant.opacity(alpha));
                if (count > 1) {
                    const auto to = stat_time(days[range.second].day, plot.hourly ? "%H:%M" : "%b %d");
                    canvas.text({box.x + box.w - canvas.measure(to, font).w, floor + 4}, to, font,
                        scheme.onSurfaceVariant.opacity(alpha));
                }
                if (picked < range.first || picked > range.second) return;
                const float x = box.x + (picked - range.first + .5f) * cell;
                if (stack) {
                    StatLegend(canvas, box, x, font, alpha, *stack, picked, scheme);
                    return;
                }
                canvas.line({x, box.y + 1}, {x, floor}, 1, color.opacity(alpha * .62f));
                const auto date = stat_time(days[picked].day, plot.hourly ? "%H:%M UTC" : "%b %d, %Y");
                const auto amount = std::to_string(days[picked].value);
                const float card = std::max(canvas.measure(date, font).w, canvas.measure(amount, font, FontWeight::Bold).w) + 22;
                const float left = std::clamp(x - card / 2, box.x, box.x + std::max(0.f, box.w - card));
                canvas.rect({left, box.y + 4, std::min(card, box.w), font * 2 + 16}, 10,
                    scheme.surfaceBright.opacity(alpha));
                canvas.text({left + 11, box.y + 9}, date, font, scheme.onSurfaceVariant.opacity(alpha));
                canvas.text({left + 11, box.y + 12 + font}, amount, font, scheme.onSurface.opacity(alpha), FontWeight::Bold);
            });
        if (days.size() > 2) StatPick(days, plot, span, sel, stack);
        if (stack) StatKey(shown, keys, avail);
    }, 8);
}

std::string number_label(std::int64_t count, const char* single, const char* many) {
    return std::to_string(count) + " " + (count == 1 ? single : many);
}

using WeekBins = std::array<std::int64_t, 7>;
using Shares = std::array<float, 7>;

struct StatWeek {
    std::int64_t first, last;
    WeekBins counts{};
};

std::vector<StatWeek> by_week(const std::vector<StatPt>& days) {
    std::vector<StatWeek> weeks;
    for (const auto& point : days) {
        // Unix day zero was Thursday. The wire dates are consecutive UTC midnights.
        const auto index = static_cast<unsigned>(((point.day / 86400 + 3) % 7 + 7) % 7);
        if (weeks.empty() || point.day - static_cast<std::int64_t>(index) * 86400 > weeks.back().last) weeks.push_back({point.day, point.day});
        weeks.back().last = point.day;
        weeks.back().counts[index] = point.value;
    }
    return weeks;
}

std::string week_span(const std::vector<StatWeek>& weeks, Span span) {
    const auto from = weeks[span.first].first, to = weeks[span.second].last;
    const auto end = stat_time(to, "%b %d, %Y");
    if (from == to) return end + " UTC";
    const bool same = stat_time(from, "%Y") == stat_time(to, "%Y");
    return stat_time(from, same ? "%b %d" : "%b %d, %Y") + " – " + end + " UTC";
}

template<class Bins>
Shares portions(const Bins& counts, const Shares& fade) {
    double sum = 0;
    for (std::size_t i = 0; i < counts.size(); ++i) sum += static_cast<double>(counts[i]) * fade[i];
    Shares parts{};
    if (sum > 0) for (std::size_t i = 0; i < counts.size(); ++i)
        parts[i] = static_cast<float>(static_cast<double>(counts[i]) * fade[i] / sum);
    return parts;
}

void week_area(Canvas& canvas, Rect box, const std::vector<Shares>& cols, Span span, float alpha) {
    const int count = span.second - span.first + 1;
    const float step = box.w / count, floor = box.y + box.h;
    for (int n = 0; n <= count; ++n) {
        const auto& a = cols[std::max(span.first, span.first + n - 1)];
        const auto& b = cols[std::min(span.second, span.first + n)];
        const float x = box.x + std::max(0.f, n - .5f) * step;
        const float end = box.x + std::min(static_cast<float>(count), n + .5f) * step;
        float left = floor, right = floor;
        for (std::size_t i = 0; i < a.size(); ++i) {
            if (a[i] == 0 && b[i] == 0) continue;
            const float top = left - box.h * a[i], far = right - box.h * b[i];
            const Vec2 rim[] = {{x, left}, {x, top}, {end, far}, {end, right}};
            const auto ink = week_key.rows[i].ink.opacity(alpha);
            if (left == right && top == far)
                canvas.rect({x, top, end - x, left - top}, 0, ink);
            else if (!canvas.fillFan({(x + end) / 2, (left + right + top + far) / 4}, rim, 4, ink)) {
                // Canvas implementations without polygon fills can sample the same linear boundaries.
                const int strips = std::max(1, static_cast<int>(std::ceil(end - x)));
                const float width = (end - x) / strips;
                for (int j = 0; j < strips; ++j) {
                    const float t = (j + .5f) / strips, y = top + t * (far - top);
                    canvas.rect({x + j * width, y, width, left + t * (right - left) - y}, 0, ink);
                }
            }
            left = top;
            right = far;
        }
    }
}

constexpr float tau = 6.28318530718f;

float pie_rad(Rect box) { return .45f * std::min(box.w, box.h); }

int pie_day(TouchAt at, const Shares& parts) {
    const float dx = at.at.x - at.box.x - at.box.w / 2, dy = at.at.y - at.box.y - at.box.h / 2;
    if (std::hypot(dx, dy) > pie_rad(at.box)) return -1;
    const float turn = std::fmod(std::atan2(dy, dx) / tau + 1.25f, 1.f);
    float end = 0;
    for (int i = 0; i < static_cast<int>(parts.size()); ++i) {
        end += parts[i];
        if (turn < end && parts[i] > 0) return i;
    }
    return -1;
}

void week_pie(Canvas& canvas, Rect box, const Shares& parts, const Shares& raised, float font, float alpha) {
    const float r = pie_rad(box);
    float angle = -tau / 4;
    for (std::size_t i = 0; i < parts.size(); ++i) {
        const float part = parts[i];
        if (part <= 0) continue;
        const float sweep = part * tau, mid = angle + sweep / 2;
        const float dx = std::cos(mid), dy = std::sin(mid);
        const float x = box.x + box.w / 2 + 8 * raised[i] * dx, y = box.y + box.h / 2 + 8 * raised[i] * dy;
        const auto ink = week_key.rows[i].ink.opacity(alpha);
        canvas.annular({x - r, y - r, 2 * r, 2 * r}, angle, sweep, r + 1, r, ink, ink);
        if (part >= .02f) {
            const auto text = std::to_string(std::lround(100 * part)) + "%";
            const float size = font * std::max(11.f, r / 13 + part * r / 7);
            const auto bounds = canvas.measure(text, size, FontWeight::Bold);
            const float dist = .84f * r * std::sqrt(std::max(0.f, 1 - part));
            if (part >= .5f || (bounds.w + 3 < 2 * dist * std::sin(sweep / 2))) {
                const auto label = Color::hex(luma(week_key.rows[i].ink) > .179f ? 0x000000 : 0xffffff);
                canvas.text({x + dist * dx - bounds.w / 2, y + dist * dy - bounds.h / 2},
                    text, size, label.opacity(alpha), FontWeight::Bold);
            }
        }
        angle += sweep;
    }
}

void week_plot(const std::vector<StatPt>& days, const std::string& title, const std::string& unit, const std::string& plural) {
    const auto weeks = by_week(days);
    const int last = static_cast<int>(weeks.size()) - 1;
    const Span all{0, last};
    const auto detail = remember<bool>("week_detail", true);
    const auto chart = remember<Span>("week_chart", all, days.front().day, last);
    const auto focus = remember<Span>("week_focus", Span{last, last}, days.front().day, last);
    const auto pick = remember<int>("week_pick", -1, days.front().day, last);
    const auto slice = remember<int>("week_slice", -1, days.front().day, last);
    const auto shown = remember<unsigned>("week_shown", 127);
    const bool zoom = detail.get();
    const auto span = zoom ? focus : chart;
    const auto range = span.get(), view = chart.get();
    const int picked = pick.get(), sector = slice.get();
    const auto mask = shown.get();
    const auto transition = animateFloatAsState(zoom ? 1.f : 0.f, "week_zooming", tween(400, FastOutSlowInEasing));
    const auto scheme = colorScheme();
    const auto font = fontScale();
    Shares fade{}, raised{};
    WeekBins bins{};
    for (std::size_t i = 0; i < bins.size(); ++i) {
        fade[i] = animateFloatAsState(mask & (1u << i) ? 1.f : 0.f, "week_fade_" + std::to_string(i), tween(400));
        raised[i] = animateFloatAsState(sector == static_cast<int>(i) ? 1.f : 0.f,
            "week_lift_" + std::to_string(i), tween(160));
        for (int n = focus.get().first; n <= focus.get().second; ++n) bins[i] += std::min(weeks[n].counts[i], INT64_MAX - bins[i]);
    }
    std::vector<Shares> cols;
    for (const auto& week : weeks) cols.push_back(portions(week.counts, fade));
    Shares full{};
    full.fill(1);
    auto drawn = portions(bins, full);
    for (std::size_t i = 0; i < drawn.size(); ++i)
        drawn[i] = animateFloatAsState(drawn[i], "week_part_" + std::to_string(i), tween(400, FastOutSlowInEasing));
    const auto parts = portions(drawn, fade);
    const auto counts = zoom ? bins : weeks[picked >= 0 ? picked : range.first].counts;
    std::int64_t total = 0;
    for (std::size_t i = 0; i < counts.size(); ++i) if (mask & (1u << i)) total += std::min(counts[i], INT64_MAX - total);
    const auto open = [=] {
        focus.set({picked, picked}); slice.set(-1); detail.set(true);
    };
    const auto select = [=](float x, float w) {
        const int n = view.second - view.first + 1;
        pick.set(view.first + std::clamp(static_cast<int>((x - 33) / std::max(1.f, w - 33) * n), 0, n - 1));
    };
    Gestures input;
    const auto origin = remember<Vec2>("week_drag", {});
    if (zoom) input.tap = [=](TouchAt at) {
        const int day = pie_day(at, parts);
        slice.set(day == slice.get() || day < 0 || !bins[day] || !(mask & (1u << day)) ? -1 : day);
    };
    else {
        input.tap = [=](TouchAt at) { select(plot_x(at), at.box.w); };
        input.press_at = [=](TouchAt at) { origin.set({plot_x(at), at.box.w}); };
        input.drag = [=](float delta) { select(origin.get().x + delta, origin.get().y); };
    }
    Column(card_face().padding(14, 12).key("group_week"), [&] {
        Row(Modifier{}.fillMaxWidth(), [&] {
            Text(title, 17, Modifier{}.weight(1).key("week_title"), scheme.onSurface, FontWeight::Medium);
            if (zoom && last > 0) TextButton([=] {
                detail.set(false); pick.set(-1); slice.set(-1);
            }, Modifier{}.key("week_zoom"), [] { Text("Zoom out", 14); });
        }, 6, Arrangement::Start, Alignment::CenterVertically);
        const auto date = week_span(weeks, !zoom && picked >= 0 ? Span{picked, picked} : range);
        Text(date, single, 12, Modifier{}.key("week_dates"), scheme.onSurfaceVariant);
        Box(Modifier{}.fillMaxWidth().height(182), [&] {
            CanvasDraw(Modifier{}.fillMaxSize().gestures(input).key(zoom ? "week_pie" : "week_area"),
                [=](Canvas& canvas, Rect box, float alpha) {
                    if (transition < 1) {
                        const float ink = alpha * (1 - transition);
                        const Rect field{box.x + 33, box.y + 8, std::max(1.f, box.w - 33), box.h - 33};
                        week_area(canvas, field, cols, view, ink);
                        for (int p = 0; p <= 100; p += 25) {
                            const float y = field.y + (100 - p) * field.h / 100;
                            canvas.line({field.x, y}, {field.x + field.w, y}, 1, scheme.outline.opacity(ink * .33f));
                            canvas.text({box.x, y - 6 * font}, std::to_string(p) + "%", 11 * font,
                                scheme.onSurfaceVariant.opacity(ink));
                        }
                        canvas.text({field.x, field.y + field.h + 4}, stat_time(weeks[view.first].first, "%b %d"),
                            12 * font, scheme.onSurfaceVariant.opacity(ink));
                        if (view.first != view.second) {
                            const auto end = stat_time(weeks[view.second].last, "%b %d");
                            canvas.text({field.x + field.w - canvas.measure(end, 12 * font).w, field.y + field.h + 4},
                                end, 12 * font, scheme.onSurfaceVariant.opacity(ink));
                        }
                        if (picked >= view.first && picked <= view.second) {
                            const float x = field.x + (picked - view.first + .5f) * field.w / (view.second - view.first + 1);
                            canvas.line({x, field.y}, {x, field.y + field.h}, 2, scheme.onSurface.opacity(ink * .8f));
                        }
                    }
                    if (transition > 0) week_pie(canvas, box, parts, raised, font, alpha * transition);
                });
            if (!zoom && picked >= 0) {
                const bool right = picked - view.first < (view.second - view.first + 1) / 2.f;
                Column(Modifier{}.align(right ? Alignment::TopEnd : Alignment::TopStart).radius(8)
                        .background(scheme.surfaceBright).clickable(open).padding(8, 5).key("week_legend"), [&] {
                    for (std::size_t i = 0; i < counts.size(); ++i) {
                        if (!(mask & (1u << i))) continue;
                        const auto pct = total ? std::lround(100. * counts[i] / total) : 0;
                        Row({}, [&] {
                            Spacer(Modifier{}.size(6, 6).radius(3).background(week_key.rows[i].ink));
                            Text(week_key.rows[i].label, single, 11, {}, scheme.onSurface);
                            Text(std::to_string(counts[i]) + " · " + std::to_string(pct) + "%", single, 11,
                                {}, scheme.onSurface, FontWeight::Bold);
                        }, 5, Arrangement::Start, Alignment::CenterVertically);
                    }
                }, 2);
            }
            if (zoom && total == 0) Text("No " + plural, 15, Modifier{}.input(false).key("week_empty"), scheme.onSurfaceVariant);
        }, Alignment::Center);
        if (zoom) {
            std::string value = number_label(total, unit.c_str(), plural.c_str());
            if (sector >= 0 && (mask & (1u << sector)) && counts[sector] > 0) {
                const auto pct = std::lround(static_cast<double>(counts[sector]) / total * 100);
                value = std::string(week_key.rows[sector].label) + " · " + number_label(counts[sector], unit.c_str(), plural.c_str()) +
                    " · " + std::to_string(pct) + "%";
            }
            Text(value, wrap, 14, Modifier{}.key("week_value"), scheme.onSurface);
        } else if (picked >= 0) {
            Row(Modifier{}.fillMaxWidth(), [&] {
                Text(number_label(total, unit.c_str(), plural.c_str()), 14, Modifier{}.weight(1), scheme.onSurface);
                TextButton(open, Modifier{}.key("week_open"), [] { Text("View week", 14); });
            }, 6, Arrangement::Start, Alignment::CenterVertically);
        }
        if (last > 0) {
            const auto hit = pick_hit(span, zoom ? slice : pick, last + 1, zoom ? 0 : 1, days.front().day, zoom);
            CanvasDraw(Modifier{}.fillMaxWidth().height(40).gestures(hit).key("week_range"),
                [=](Canvas& canvas, Rect box, float alpha) {
                    const Rect field{box.x, box.y + 5, box.w, box.h - 10};
                    week_area(canvas, field, cols, all, alpha);
                    const float step = box.w / (last + 1);
                    const float x = field.x + range.first * step, end = field.x + (range.second + 1) * step;
                    const auto veil = scheme.surface.opacity(alpha * .68f);
                    canvas.rect({field.x, field.y, x - field.x, field.h}, 0, veil);
                    canvas.rect({end, field.y, std::max(0.f, field.x + field.w - end), field.h}, 0, veil);
                    pick_box(canvas, box, last + 1, range, scheme.primary, scheme.onPrimary, alpha);
                });
        }
        StatKey(shown, week_key);
    }, 6);
}

} // namespace

void StatChart(std::vector<StatPt> days, const StatPlot& plot) {
    if (days.empty()) return;
    auto shape = plot;
    shape.fit_min = false;
    key(plot.card, [&] { chart_body(std::move(days), shape, {}, {}); });
}

void StatChart(const std::vector<StatView>& days, const StatPlot& plot, const PlotKeys& keys) {
    if (days.empty() || keys.rows.empty()) return;
    if (keys.rows.size() > days.front().counts.size())
        throw std::invalid_argument("too many chart series");
    key(plot.card, [&] { chart_body({}, plot, days, keys); });
}

void WeekPlot(const std::vector<StatPt>& days, const std::string& title, const std::string& unit,
              const std::string& plural) {
    if (days.empty()) return;
    key(title, [&] { week_plot(days, title, unit, plural); });
}

} // namespace m3
