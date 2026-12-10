#include <m3/cut_view.hpp>

#include <m3/components.hpp>
#include <algorithm>
#include <array>
#include <cmath>

namespace m3 {
namespace {
enum class Tool { Pick, Erase, Restore, Outline };
enum class Scan { Idle, Waiting, Ready, Empty, Failed };

struct CutScan {
    std::vector<CutPart> parts;
    ImageBitmap edges;
    Action cancel;
    Scan phase = Scan::Idle;
    unsigned seq = 0;
};

ImageBitmap cut_guide(const ImageBitmap& source, const std::vector<CutPart>& parts) {
    const int w = source.width(), h = source.height();
    std::vector<std::uint8_t> rgba(std::size_t(w) * h * 4, 0);
    for (const auto& p : parts) {
        const auto pixel = [&](int x, int y) {
            return x < 0 || y < 0 || x >= p.w || y >= p.h ? 0 : int(p.alpha[y * p.w + x]);
        };
        for (int y = 0; y < p.h; ++y) for (int x = 0; x < p.w; ++x) {
            const int a = pixel(x, y);
            if (!a) continue;
            const int near = std::min({pixel(x-2,y), pixel(x+2,y), pixel(x,y-2), pixel(x,y+2)});
            auto* q = &rgba[4 * ((y+p.y)*w + x+p.x)];
            q[0] = q[1] = q[2] = 255;
            q[3] = std::max<int>(q[3], std::max(a / 15, a - near));
        }
    }
    return {w,h,std::move(rgba)};
}

Vec2 cut_pixel(const ImageBitmap& source, const CropPose& pose, TouchAt at) {
    const auto box = maker_box(source, pose, at.box);
    return {(at.at.x - box.x) * source.width() / box.w, (at.at.y - box.y) * source.height() / box.h};
}
}

void CutView(const std::shared_ptr<CutMask>& edit, const CropPose& frame, bool reopen, bool active,
             Insets safe, const CutOps& ops, const Action& close, const Action& apply) {
    const auto& source = edit->source();
    const auto mode = remember<Tool>("cut_tool", reopen ? Tool::Outline : Tool::Pick);
    const auto pose = remember<CropPose>("cut_pose", frame);
    const auto radius = remember<float>("cut_radius", .025f);
    const auto rev = remember<unsigned>("cut_rev", 0);
    const auto scan = rememberLazy<std::shared_ptr<CutScan>>("cut_scan", [] { return std::make_shared<CutScan>(); }).get();
    const auto invalidate = [rev] { rev.set(rev.get()+1); };
    rev.get();
    const auto detect = [scan,detect=ops.subjects,source,invalidate] {
        const auto seq = ++scan->seq;
        if (auto cancel = std::move(scan->cancel)) cancel();
        scan->phase = detect ? Scan::Waiting : Scan::Failed;
        invalidate();
        if (!detect) return;
        scan->cancel = detect(source, [=](std::vector<CutPart> parts, const std::string& issue) {
            if (seq != scan->seq) return;
            const bool valid = std::all_of(parts.begin(), parts.end(), [&](const CutPart& p) {
                return p.fits(source.width(), source.height());
            });
            if (!issue.empty() || !valid) scan->phase = Scan::Failed;
            else if (parts.empty()) scan->phase = Scan::Empty;
            else {
                scan->phase = Scan::Ready;
                scan->edges = cut_guide(source, parts);
                scan->parts = std::move(parts);
            }
            invalidate();
        });
    };
    DisposableEffect("cut_job", {}, [scan] {
        ++scan->seq;
        if (scan->cancel) scan->cancel();
        scan->cancel = {};
    });
    if (active && mode.get() == Tool::Pick && scan->phase == Scan::Idle)
        LaunchedEffect("cut_load", [detect](const TaskContext&) { detect(); return TaskStep::done(); });
    const auto& scheme = colorScheme();
    const auto size = windowSize();
    const float w = std::max(1.f, size.w-safe.left-safe.right), h = std::max(1.f, size.h-safe.top-safe.bottom);
    const float head = std::min(52.f,h*.22f), foot = std::min(112.f,h*.38f);
    const float side = std::max(1.f,std::min(w-24, h-head-foot-8));
    const float top = safe.top + head + (h-head-foot-side)*.5f;
    const auto tool = mode.get();
    const bool pick = tool == Tool::Pick;
    const float unit = std::max(source.width(), source.height());
    const auto& result = edit->image();
    Gestures input;
    if (pick) {
        input.tap = [=](TouchAt at) {
            const auto i = cut_hit(scan->parts, cut_pixel(source, pose.get(), at));
            if (i >= 0 && edit->select(scan->parts[i])) { mode.set(Tool::Outline); invalidate(); }
        };
    } else if (tool == Tool::Erase || tool == Tool::Restore) {
        const auto stroke = remember<std::shared_ptr<std::optional<Vec2>>>("cut_stroke",
            [] { return std::make_shared<std::optional<Vec2>>(); }).get();
        input.track = [=](Pointer event, TouchAt at) {
            if (event == Pointer::Cancel) {
                edit->end(true);
                stroke->reset();
            } else {
                const auto pt = cut_pixel(source, pose.get(), at);
                if (event == Pointer::Down) { edit->begin(); *stroke = pt; }
                if (!*stroke) return;
                edit->paint(**stroke, pt, std::max(.75f,radius.get()*unit), tool == Tool::Restore);
                *stroke = pt;
                if (event == Pointer::Up) { edit->end(false); stroke->reset(); }
            }
            invalidate();
        };
    }
    const float guide = animateFloatAsState(pick && scan->phase == Scan::Ready ? 1.f : 0.f,
        "cut_hint", tween(ops.reduced ? 0 : 240, Easing::QuintOut));
    Box(Modifier{}.fillMaxSize().hitBlock().key("cut_editor"), [&] {
        Row(Modifier{}.size(w,head).offset(safe.left,safe.top).padding(4,0), [&] {
            IconButton(IconName::Back, close, Modifier{}.size(48,48).key("cut_cancel"), active);
            Text("Cut out", 20, Modifier{}.weight(1), scheme.onSurface, FontWeight::Medium);
            TextButton([=] { edit->undo(); invalidate(); }, Modifier{}.height(48).key("cut_undo"),
                [] { Text("Undo",14); }, active && edit->can_undo());
            IconButton(IconName::Check, apply, Modifier{}.size(48,48).key("cut_done"), active && edit->visible());
        }, 2, Arrangement::Start, Alignment::CenterVertically);
        Box(Modifier{}.size(side,side).offset(safe.left+(w-side)/2,top).key("cut_board"), [&] {
            MakerCanvas(pick ? source : result, pose, side, active, 1, std::move(input));
            if (guide > .001f && !scan->edges.empty()) {
                ClipBox(Modifier{}.fillMaxSize().radius(side/7).input(false), [&] {
                    CanvasDraw(Modifier{}.fillMaxSize().input(false), [edges=scan->edges,source,view=pose.get(),guide]
                        (Canvas& cv, Rect r, float alpha) {
                            cv.image(maker_box(source,view,r),edges,ContentScale::FillBounds,{},{1,1,1,guide*alpha});
                        });
                });
            }
        });
        Column(Modifier{}.size(w,foot).offset(safe.left,safe.top+h-foot).padding(8,0), [&] {
            Row(Modifier{}.fillMaxWidth().height(foot*.44f), [&] {
                if (pick) {
                    if (scan->phase == Scan::Waiting) CircularProgressIndicator(-1,Modifier{}.size(18,18));
                    const char* label = scan->phase == Scan::Empty ? "No subject found. Use Erase to cut by hand." :
                        scan->phase == Scan::Failed ? "Subject detection unavailable" :
                        scan->phase == Scan::Ready ? "Tap a subject to cut it out" : "Finding subjects…";
                    Text(label,14,{},scheme.onSurfaceVariant);
                    if (scan->phase == Scan::Failed && ops.subjects)
                        TextButton(detect, Modifier{}.key("cut_retry"), [] { Text("Retry",14); }, active);
                } else {
                    const bool outline = tool == Tool::Outline;
                    Text(outline ? "Outline" : "Brush size",14,{},scheme.onSurfaceVariant);
                    Slider(outline ? edit->outline()/unit : radius.get(), [=](float val) {
                        if (outline) { edit->outline(unit*val); invalidate(); } else radius.set(val);
                    }, Modifier{}.weight(1).key("cut_size"), outline ? 0.f : .004f, outline ? .06f : .12f, active);
                }
            },8,Arrangement::Center,Alignment::CenterVertically);
            constexpr std::array<const char*,4> titles{"Cut out","Erase","Restore","Outline"};
            constexpr std::array<const char*,4> icons{"cut_magic","cut_erase","cut_back","cut_edge"};
            Row(Modifier{}.fillMaxWidth().weight(1), [&] {
                for (int i=0;i<4;++i) {
                    const auto next = static_cast<Tool>(i);
                    const bool sel = tool == next;
                    const auto ink = sel ? scheme.onSurface : scheme.onSurfaceVariant;
                    Column(Modifier{}.weight(1).fillMaxHeight().radius(10).clip()
                        .background(sel ? scheme.surfaceContainerHigh : Color{0,0,0,0})
                        .clickable([=] { mode.set(next); },active).key(icons[i]), [&,i] {
                        Image(ops.icons[i], Modifier{}.size(22, 22).input(false), ContentScale::Fit, ink);
                        Text(titles[i],12,{},ink);
                    },2,Arrangement::Center,Alignment::CenterHorizontally);
                }
            },4);
        });
    });
}
}
