#include <m3/rec_cam.hpp>

#include <m3/components.hpp>
#include <algorithm>
#include <cmath>
#include <cstdio>

namespace m3 {
namespace {
const auto white = Color::hex(0xffffff), black = Color::hex(0x000000);
const auto red = Color::hex(0xe83357);
constexpr float pi = 3.14159265f;
constexpr TextOptions line{1, false, TextAlign::Start, TextOverflow::Ellipsis};

std::string rec_time(int seconds) {
    char text[32];
    if (seconds >= 3600) std::snprintf(text, sizeof(text), "%d:%02d:%02d", seconds / 3600, seconds / 60 % 60, seconds % 60);
    else std::snprintf(text, sizeof(text), "%d:%02d", seconds / 60, seconds % 60);
    return text;
}

void RecPane(const RecUi& rec, const RecArt& art, Rect preview, Insets safe, float camera, float enter, const State<float>& pull) {
    const auto hold = remember<bool>("rec_hold", false);
    const auto locked = remember<bool>("rec_lock", false);
    const auto turn = remember<float>("rec_turn", 0.f);
    const float flip = animateFloatAsState(turn.get(), "rec_flip_turn", tween(310, Easing::QuinticOut));
    const Action flip_do = [turn, change = rec.flip] { if (change) { turn.set(turn.get() + pi); change(); } };
    const auto aim = remember<std::optional<TouchAt>>("rec_aim", {});
    const auto stamp = remember<double>("rec_sec", 0.);
    const bool recording = rec.running;
    if (recording) LaunchedEffect("rec_time", [stamp](const TaskContext& time) {
        stamp.set(time.elapsed);
        return TaskStep::delay(.1);
    });
    else if (stamp.get() != 0) SideEffect([stamp] { stamp.set(0); });
    if (const auto point = aim.get())
        LaunchedEffect("rec_focus_" + std::to_string(point->time), [aim](const TaskContext& time) {
            if (time.elapsed < .55) return TaskStep::delay(.55 - time.elapsed);
            aim.set({});
            return TaskStep::done();
        });

    const float cx = preview.w / 2, spread = std::min(135.f, preview.w * .35f);
    const float bottom = std::max(0.f, preview.h - 50);
    const bool input = rec.open && enter > .94f;
    const bool idle = input && !rec.busy && !recording;
    const float mode = animateFloatAsState(rec.video ? 1.f : 0.f, "rec_mode", tween(320, Easing::QuinticOut));
    const int total = col_count(rec.layout);
    const int filled = int(std::count_if(rec.cells.begin(), rec.cells.end(), [](const ColCell& cell) { return cell.id != 0; }));
    const bool full = total > 0 && filled == total;
    Gestures view;
    if (idle && !full && !rec.col_menu) {
        if (rec.browse) {
            view.pan = [pull](Vec2 by) { pull.set(std::max(0.f, -by.y)); };
            view.drag_end = [pull, browse = rec.browse](bool cancel) {
                const bool open = !cancel && pull.get() >= 52;
                pull.set(0);
                if (open && browse) browse();
            };
        }
        if (rec.ready) {
            view.tap = [rec, aim](TouchAt at) {
                const auto image = rec.frame ? rec.frame() : ImageBitmap{};
                if (!rec.focus || image.empty() || at.box.w <= 0 || at.box.h <= 0) return;
                aim.set(at);
                const float scale = std::max(at.box.w / image.width(), at.box.h / image.height());
                const float w = scale * image.width(), h = scale * image.height();
                rec.focus(.5f + (at.at.x - at.box.x - at.box.w / 2) / w,
                          .5f + (at.at.y - at.box.y - at.box.h / 2) / h);
            };
            if (rec.flip) view.twice = [flip_do](TouchAt) { flip_do(); };
        }
    }
    if (rec.ready && input && !full && !rec.col_menu && rec.zoom)
        view.zoom = [zoom = rec.zoom](float scale, Vec2, Vec2) { if (zoom) zoom(scale); };
    auto ops = rec.col_ops;
    ops.camera = std::move(view);
    if (!idle) {
        ops.swap = {};
        ops.retake = {};
        ops.remove = {};
        ops.volume = {};
    }
    Box(Modifier{}.offset(preview.x, preview.y).size(preview.w, preview.h + 48).alpha(camera)
        .key("rec_pane"), [&] {
        Box(Modifier{}.size(preview.w, preview.h).radius(12).clip().background(black)
            .key("rec_camera"), [&] {
            CollageView(rec.layout, rec.cells, rec.frame, ops, input && !rec.busy && !rec.col_menu, safe);
            if (const auto at = aim.get())
                Box(Modifier{}.size(44, 44).offset(at->at.x - preview.x - 22, at->at.y - preview.y - 22)
                    .radius(22).border(white.opacity(.85f), 1).input(false), {});
            if (rec.col_menu && input) Box(Modifier{}.fillMaxSize().hitBlock().clickable(rec.col_close), {});
        });
        if (!rec.issue.empty() && idle)
            Column(Modifier{}.width(std::min(preview.w - 36, 240.f)).offset(
                (preview.w - std::min(preview.w - 36, 240.f)) / 2, preview.h * .34f).center(), [&] {
                Text(rec.issue, {3, true, TextAlign::Center, TextOverflow::Ellipsis}, 16, {}, white);
                if (rec.denied && rec.retry)
                    TextButton(rec.retry, Modifier{}.key("rec_camera_access"), [] { Text("Allow camera access", 14, {}, white); });
            }, 8, Arrangement::Start, Alignment::CenterHorizontally);
        if (enter > .5f) {
            const auto tool = Modifier{}.size(56, 56).radius(28);
            const float top = std::max(0.f, safe.top - preview.y);
            if (!rec.col_menu) IconButton(IconName::Back, rec.exit, tool.offset(0, top)
                .contentColor(white).input(input).key("rec_back"));
            if (!recording && rec.col_toggle) {
                CollagePicker(rec.col_menu, rec.layout, rec.col_pick,
                    Modifier{}.offset(0, top).width(std::max(1.f, preview.w - 53))
                        .input(idle).key("rec_col_strip"));
                CollageButton(rec.col_menu ? ColSpec{2, 2, 2} : rec.preset, total > 0, rec.col_menu,
                    rec.col_menu ? rec.col_flat : rec.col_toggle,
                    tool.offset(preview.w - 56, top).input(idle)
                        .key(rec.col_menu ? "rec_col_flat" : "rec_collage"));
            }
            if (rec.flash && !recording && !full && !rec.col_menu)
                CanvasDraw(tool.offset(preview.w - (rec.col_toggle ? 102 : 56), top)
                    .input(idle).clickable(rec.lamp_act).key("rec_flash"),
                    [icon = art.flash[std::clamp(rec.lamp, 0, 2)]](Canvas& c, Rect b, float a) {
                        c.image({b.x + (b.w - 24) / 2, b.y + (b.h - 24) / 2, 24, 24}, icon,
                            ContentScale::Fit, {}, white.opacity(a));
                    }, {}, DrawTime::Content);
        }
        if (recording) Row(Modifier{}.offset(0, std::max(0.f, safe.top - preview.y) + 13)
            .fillMaxWidth().input(false), [&] {
                Box(Modifier{}.radius(16).background(red).padding(9, 4), [&] {
                    Text(rec_time(int(stamp.get())), 14, {}, white, FontWeight::Medium);
                });
            }, 0, Arrangement::Center);

        const float check = animateFloatAsState(full ? 1.f : 0.f, "rec_check", tween(320, Easing::QuinticOut));
        const auto ctl = Modifier{}.size(56, 56).radius(28).input(idle && !full).alpha(1 - check);
        if (!recording && check < 1) {
            Box(ctl.offset(cx - spread - 28, bottom - 28).clickable(rec.browse).key("rec_gallery"), [&] {
                Box(Modifier{}.size(40, 40).radius(6).clip().background(Color::hex(0x2e2e2f)).input(false), [&] {
                    if (rec.cover.empty()) Icon(IconName::Photo, 24, {}, white.opacity(.30f));
                    else Image(rec.cover, Modifier{}.fillMaxSize().input(false), ContentScale::Crop);
                }, Alignment::Center);
            }, Alignment::Center);
            CanvasDraw(ctl.offset(cx + spread - 28, bottom - 28).clickable(flip_do, rec.ready).key("rec_flip"),
                [flip, icon = art.flip](Canvas& c, Rect b, float a) {
                    c.rect({b.x + 6, b.y + 6, 44, 44}, 22, black.opacity(.36f * a));
                    c.imageTurn({b.x + 14, b.y + 14, 28, 28}, icon, flip, a);
                }, {}, DrawTime::Content);
        }
        if (hold.get())
            Box(Modifier{}.size(44, 44).offset(cx - spread - 22, bottom - 22).radius(22)
                .background(locked.get() ? white : black.opacity(.36f)).input(false), [locked] {
                    Icon(IconName::Lock, 22, {}, locked.get() ? black : white);
                }, Alignment::Center);
        const float stop = animateFloatAsState(recording ? 1.f : 0.f, "rec_stop", tween(320, Easing::QuinticOut));
        Gestures shot;
        if (input && !rec.col_menu && (recording || (!rec.busy && (full || rec.ready)))) {
            shot.tap = [rec, recording, full](TouchAt) {
                if (recording) rec.end(true);
                else if (full) rec.col_next();
                else if (rec.video && rec.record) rec.record();
                else if (rec.snap) rec.snap();
            };
            if (!recording && !full && rec.record && rec.end) {
                shot.hold = [hold, locked, start = rec.record](TouchAt) {
                    hold.set(true);
                    locked.set(false);
                    start();
                };
                shot.hold_move = [locked, spread, zoom = rec.zoom_to, span = windowSize().h / 2](TouchAt at) {
                    locked.set(at.at.x <= at.box.x + at.box.w / 2 - spread + 30);
                    if (zoom && span > 0) zoom(std::clamp((at.box.y + at.box.h / 2 - 48 - at.at.y) / span, 0.f, 1.f));
                };
                shot.release = [hold, locked, end = rec.end](bool cancel) {
                    if (!hold.get()) return;
                    hold.set(false);
                    if (cancel || !locked.get()) end(!cancel);
                    locked.set(false);
                };
            }
        }
        const float fill = animateFloatAsState(total ? float(filled) / total : 0.f,
            "rec_col_fill", tween(320, Easing::QuinticOut));
        const float rim = animateFloatAsState(filled ? 1.f : 0.f, "rec_col_rim", tween(320, Easing::QuinticOut)) * (1 - stop);
        CanvasDraw(Modifier{}.size(100, 100).radius(50).offset(cx - 50, bottom - 50)
            .gestures(std::move(shot)).key("rec_shutter"), [=, progress = stamp.get() / 60.](Canvas& c, Rect b, float a) {
            const float x = b.x + b.w / 2, y = b.y + b.h / 2;
            const float r = 29 - stop * 17, cr = 32 - stop * 25;
            const float width = 3 + rim, outer = (33.5f + 5 * rim) * (1 - check) + (r - width - 4) * check;
            const Rect ring{x - outer, y - outer, 2 * outer, 2 * outer};
            c.arc(ring, 0, 2 * pi, width, white.opacity((1 - .7f * rim) * (1 - check) * a));
            if (rim > 0 && fill > 0 && check < 1)
                c.arc(ring, -pi / 2, fill * 2 * pi, width, white.opacity(rim * (1 - check) * a));
            if (stop > 0 && progress > 0)
                c.arc({x - 33.5f, y - 33.5f, 67, 67}, -pi / 2, float(std::min(1., progress)) * 2 * pi, 3, red.opacity(a));
            const float tint = std::max(stop, mode) * (1 - check);
            c.rect({x - r, y - r, 2 * r, 2 * r}, cr,
                Color{1 + (red.r - 1) * tint, 1 + (red.g - 1) * tint, 1 + (red.b - 1) * tint, a});
            if (check > 0) {
                const Vec2 first{x - 29.f / 3, y + 7.f / 3}, bend{x - 8.5f / 3, y + 26.f / 3},
                    last{x + 29.f / 3, y - 11.f / 3};
                const auto draw = [&](Vec2 from, Vec2 to, float part) {
                    c.line(from, {from.x + (to.x - from.x) * part, from.y + (to.y - from.y) * part}, 4, black.opacity(a));
                };
                draw(first, bend, std::min(1.f, check / .3f));
                if (check > .3f) draw(bend, last, (check - .3f) / .7f);
            }
        }, {}, DrawTime::Content);
        if (full && rec.busy)
            CircularProgressIndicator(-1, Modifier{}.size(82, 82).offset(cx - 41, bottom - 41).contentColor(white)
                .input(false).key("rec_col_work"));

        if (!recording && check < 1) {
            if (rec.mode) {
                Gestures modes;
                modes.drag = [change = rec.mode, video = rec.video](float by) {
                    if (change && ((video && by > 22) || (!video && by < -22))) change();
                };
                const float tab_w = std::min(88.f, preview.w / 3);
                const auto move = tab_w * .5f * (1 - 2 * mode);
                Row(Modifier{}.fillMaxWidth().height(48).offset(move, preview.h + check * 16).alpha(1 - check)
                    .gestures(std::move(modes)).input(idle && !full && !rec.col_menu)
                    .key("rec_modes"), [&] {
                    for (int i = 0; i < 2; ++i)
                        Box(Modifier{}.size(tab_w, 44).radius(22).clickable(rec.mode, rec.video != bool(i))
                            .key(i ? "rec_video" : "rec_photo"), [=] {
                                const auto ink = white.opacity(.48f + .52f * (i ? mode : 1 - mode));
                                Text(i ? "VIDEO" : "PHOTO", 13, {}, ink, FontWeight::Bold);
                            }, Alignment::Center);
                }, 0, Arrangement::Center, Alignment::CenterVertically);
            } else {
                Box(Modifier{}.fillMaxWidth().height(48).offset(0, preview.h).alpha(1 - check).input(false), [] {
                    Text("PHOTO", 13, {}, white, FontWeight::Bold);
                }, Alignment::Center);
            }
        }
        if (check > 0)
            Box(Modifier{}.fillMaxWidth().height(48).offset(0, preview.h + 16 * (1 - check)).alpha(check)
                .input(false).key("rec_col_hint"), [] {
                    Text("You can drag a tile to reorder", line, 14, {}, white.opacity(.6f));
                }, Alignment::Center);
    });
}

} // namespace

void RecCamera(const RecUi& rec, const RecArt& art, Insets safe) {
    const auto shown = remember<bool>("rec_shown", false);
    if (rec.open && !shown.get()) LaunchedEffect("rec_open", [shown](const TaskContext&) {
        shown.set(true);
        return TaskStep::done();
    });
    const auto enter = animateFloatAsState(rec.open && shown.get() ? 1.f : 0.f, "rec_level",
        tween(rec.reduced ? 0 : 300, FastOutSlowInEasing));
    const auto pull = remember<float>("rec_pull", 0.f);
    if (!rec.open && enter <= .001f) {
        if (rec.closed) SideEffect(rec.closed);
        return;
    }
    Fullscreen(rec.col_menu ? rec.col_close : rec.exit, Modifier{}.fillMaxSize().key("rec_window"), [&] {
        const auto root = windowSize();
        const float width = std::max(1.f, root.w - safe.left - safe.right);
        const float tall = std::ceil(width * 16 / 9);
        const bool fits = tall + 48 <= root.h - safe.bottom;
        const bool under = fits && tall + 48 > root.h - safe.bottom - safe.top;
        const float h = fits ? tall : std::max(1.f, root.h - safe.bottom - safe.top - 48);
        const float w = fits ? width : std::ceil(h * 9 / 16);
        const float top = under ? 0 : safe.top;
        const Rect preview{safe.left + (width - w) / 2,
            top + std::max(0.f, root.h - top - safe.bottom - h - 48) / 2, w, h};
        Box(Modifier{}.fillMaxSize().background(black.opacity(enter)), [&] {
            const float y = root.h + (preview.y - root.h) * enter;
            RecPane(rec, art, {preview.x, y, preview.w, preview.h}, safe, enter, enter, pull);
            if (safe.top > 0) Box(Modifier{}.fillMaxWidth().height(safe.top).input(false)
                .background(black.opacity(.65f * enter)), [] { StatusTone(); });
        });
    });
}

} // namespace m3
