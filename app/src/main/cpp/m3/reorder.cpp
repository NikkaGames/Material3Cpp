#include <m3/reorder.hpp>
#include <m3/text_mark.hpp>

namespace m3 {
namespace {

struct TaskDrag {
    int id, from;
    float down, finger, scroll;
    bool held;

    float top(float offset, float height, int count) const {
        return std::clamp(from * height + finger - down + offset - scroll, 0.f, (count - 1) * height);
    }
};

void TaskGrip(const Modifier& mod, Color ink) {
    Box(mod, [&] {
        CanvasDraw(Modifier{}.size(24, 24), [ink](Canvas& canvas, Rect box, float alpha) {
            for (int line = -1; line <= 1; ++line) {
                const Rect bar{box.x + 4.25f, box.y + 11.25f + line * (14.f / 3), 15.5f, 1.5f};
                canvas.roundRect(bar, {.75f, .75f, .75f, .75f}, ink.opacity(alpha));
            }
        }, {}, DrawTime::Content);
    }, Alignment::Center);
}

} // namespace

void SortList(const std::vector<int>& ids, const Modifier& mod,
              std::function<void(int, int)> move, const std::function<void(int)>& row, bool reduced) {
    const auto scroll = rememberScrollState("sort_scroll");
    const auto port = remember("sort_port", [] { return std::make_shared<Rect>(); }).get();
    const auto drag = remember<std::optional<TaskDrag>>("sort_drag", {});
    const auto held = drag.get();
    const int count = static_cast<int>(ids.size());
    const float height = std::max(52.f, std::ceil(24 + 24 * fontScale()));
    const bool enabled = count > 1 && bool(move);
    const bool moving = held && held->held && enabled && held->from < count && ids[held->from] == held->id;
    const float offset = scroll.value();
    const int dest = moving ? int(std::lround(held->top(offset, height, count) / height)) : -1;
    const auto edge = [port](float y) {
        const float band = std::min(32.f, port->h * .25f);
        return std::clamp(y - (port->y + port->h - band), 0.f, band) -
               std::clamp(port->y + band - y, 0.f, band);
    };
    if (moving && edge(held->finger) != 0) LaunchedEffect("sort_edge", [=](const TaskContext& tick) {
        const auto current = drag.get();
        if (!current || !current->held) return TaskStep::done();
        const float speed = edge(current->finger) * 9;
        const float top = current->top(scroll.value(), height, count);
        if (!speed || (speed < 0 && top <= 0) || (speed > 0 && top >= (count - 1) * height))
            return TaskStep::done();
        if (tick.delta > 0 && !scroll.scrollBy(speed * std::min(.04f, float(tick.delta))))
            return TaskStep::done();
        return TaskStep::nextFrame();
    });
    if (held && held->held && !moving) SideEffect([drag] { drag.set({}); });
    if (held && !held->held) LaunchedEffect("sort_land", [=](const TaskContext& tick) {
        if (!reduced && tick.elapsed < .35) return TaskStep::delay(.35 - tick.elapsed);
        if (drag.get() && !drag.get()->held) drag.set({});
        return TaskStep::done();
    });

    const auto theme = colorScheme();
    Column(mod.verticalScroll(scroll, true).preserveFocus(), [&] {
        TrackBox([port](Rect box) { *port = box; });
        Box(Modifier{}.fillMaxWidth().height(height * count), [&] {
            const auto paint = [&](int i) {
                const int id = ids[i];
                const auto tag = std::to_string(id);
                const bool picked = held && id == held->id;
                key("sort_row_" + tag, [&] {
                    int slot = i;
                    if (moving && held->from < i && i <= dest) --slot;
                    if (moving && dest <= i && i < held->from) ++slot;
                    const float top = moving && picked ? held->top(offset, height, count) : slot * height;
                    const auto spec = tween(reduced || (moving && picked) ? 0 : 350, Easing::QuintOut);
                    const float y = animateFloatAsState(top, "sort_y", spec);
                    const float tint = animateFloatAsState(moving && picked ? 1.f : 0.f, "sort_ink",
                                                           tween(reduced ? 0 : 150));
                    Gestures touch;
                    if (enabled) {
                        touch.hold = [=](TouchAt at) {
                            drag.set(TaskDrag{id, i, at.at.y, at.at.y, scroll.value(), true});
                        };
                        touch.hold_move = [drag, id](TouchAt at) {
                            auto next = drag.get();
                            if (!next || !next->held || next->id != id) return;
                            next->finger = at.at.y;
                            drag.set(next);
                        };
                        touch.hold_up = [=](TouchAt at) {
                            auto next = drag.get();
                            if (!next || !next->held || next->id != id || next->from != i) return;
                            next->finger = at.at.y;
                            next->held = false;
                            drag.set(next);
                            const int to = int(std::lround(next->top(scroll.value(), height, count) / height));
                            if (to != i) move(i, to);
                        };
                        touch.release = [drag, id](bool cancel) {
                            if (cancel && drag.get() && drag.get()->id == id) drag.set({});
                        };
                    }
                    Box(Modifier{}.fillMaxWidth().height(height).offset(0, y)
                        .background(theme.surfaceContainerHighest.opacity(tint)), [&] {
                        Row(Modifier{}.fillMaxSize().padding(6, 0), [&] {
                            TaskGrip(Modifier{}.size(48, 48).gestures(std::move(touch)).preserveFocus()
                                     .key("sort_grip_" + tag), theme.onSurfaceVariant);
                            row(id);
                        }, 4, Arrangement::Start, Alignment::CenterVertically);
                        if (i + 1 < count) Row(Modifier{}.fillMaxWidth().align(Alignment::BottomStart), [] {
                            Spacer(Modifier{}.width(58));
                            Divider(Modifier{}.weight(1));
                        });
                    });
                });
            };
            int raised = -1;
            for (int i = 0; i < count; ++i) {
                if (held && ids[i] == held->id) raised = i;
                else paint(i);
            }
            if (raised >= 0) paint(raised);
        });
    });
}

} // namespace m3
