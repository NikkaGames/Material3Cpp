#include "screens.hpp"

#include <m3/album.hpp>
#include <m3/collage.hpp>
#include <m3/components.hpp>
#include <m3/cut_view.hpp>
#include <m3/haze.hpp>
#include <m3/palette.hpp>
#include <m3/ink.hpp>
#include <m3/play_bar.hpp>
#include <m3/rec_cam.hpp>
#include <m3/trim.hpp>

namespace demo {
namespace {
using namespace m3;

using Photos = std::array<ImageBitmap, 3>;

struct PickForm {
    bool busy;
    std::string issue;
    std::function<void(PickKind, PickDone)> open;
};

PickForm pick_form(const PickFile& pick) {
    const auto wait = remember<bool>("pick_wait", false);
    const auto issue = remember<std::string>("pick_err", {});
    const auto cancel = remember("pick_job", [] { return std::make_shared<Action>(); }).get();
    DisposableEffect("pick_exit", {}, [cancel, wait] {
        if (auto close = std::move(*cancel)) {
            close();
            wait.set(false);
        }
    });
    return {wait.get(), issue.get(), [=](PickKind kind, PickDone apply) {
        if (!pick || wait.get()) return;
        wait.set(true);
        issue.set({});
        *cancel = pick(kind, [=](PickReply reply) {
            *cancel = {};
            wait.set(false);
            if (!reply.issue.empty()) issue.set(std::move(reply.issue));
            else if (!reply.photo.empty() || !reply.uri.empty()) apply(std::move(reply));
        });
    }};
}

void PickNote(const PickForm& form) {
    if (!form.issue.empty()) Text(form.issue, 14, {}, colorScheme().error);
}

void Album(const std::vector<ImageBitmap>& photos) {
    const auto view = windowSize();
    const float px = density();
    const int width = std::max(1, int(std::lround((view.w - 32) * px)));
    album::RevView scene{width, int(std::lround(view.w * px)), int(std::lround(view.h * px)), px, 12};
    std::vector<float> ratios;
    for (const auto& img : photos) ratios.push_back(float(img.width()) / img.height());
    const auto grid = album::review_grid(ratios, scene);
    const auto frame = album::review_box(scene, grid.w, grid.h);
    CanvasDraw(Modifier{}.fillMaxWidth().height(frame.face.h / px).key("album_art"),
        [=](Canvas& cv, Rect area, float alpha) {
            for (std::size_t i = 0; i < photos.size(); ++i) {
                const auto& tile = grid.tiles[i];
                const auto box = album::review_tile(frame, tile.rect, tile.edge);
                std::array<float, 4> corners;
                for (std::size_t j = 0; j < corners.size(); ++j) corners[j] = tile.rad[j] / px;
                cv.image({area.x + box.x / px, area.y + box.y / px, box.w / px, box.h / px},
                         photos[i], ContentScale::Crop, corners, {1, 1, 1, alpha});
            }
        }, {}, DrawTime::Content);
}

void PlayFile(const ClipSrc& src, const ClipOps& clip, const AssetRead& read);

struct ColPic {
    int id = 0;
    ImageBitmap photo;
    std::optional<ClipSrc> video;
    bool operator==(const ColPic& next) const { return id == next.id; }
};

void Collages(const Photos& photos, const AssetRead& read, Insets safe, bool reduced, const MediaOps& media) {
    const auto layout = remember<ColSpec>("layout", {2, 1, 0});
    const auto preset = remember<ColSpec>("preset", layout.get());
    const auto picker = remember<bool>("layouts", false);
    const bool samples = !media.pick && !media.camera.open;
    const auto picks = remember("picks", [&] {
        std::array<ColPic, col_max> initial{};
        if (samples) {
            for (std::size_t i = 0; i < photos.size(); ++i) initial[i] = {int(i + 1), photos[i], {}};
        }
        return initial;
    });
    const auto serial = remember<int>("photo_seq", 3);
    const auto& shots = picks.get();
    const int count = std::max(1, col_count(layout.get()));
    const bool room = std::any_of(shots.begin(), shots.begin() + count, [](const ColPic& shot) { return !shot.id; });
    const auto preview = photos[serial.get() % photos.size()];
    const auto add = [=](CamShot photo) {
        auto next = picks.get();
        const auto limit = next.begin() + std::max(1, col_count(layout.get()));
        const auto cell = std::find_if(next.begin(), limit, [](const ColPic& shot) { return !shot.id; });
        if (cell == limit || photo.image.empty()) return;
        serial.set(serial.get() + 1);
        *cell = {serial.get(), std::move(photo.image), std::move(photo.video)};
        picks.set(std::move(next));
    };
    const auto set_col = [layout, preset, picks](ColSpec spec) {
        const int count = col_count(spec);
        auto next = picks.get();
        std::fill(next.begin() + count, next.end(), ColPic{});
        picks.set(std::move(next));
        layout.set(spec);
        if (count) preset.set(spec);
    };
    const auto form = pick_form(media.pick);
    const auto choose = [form, add] {
        form.open(PickKind::Photo, [add](PickReply reply) { add({std::move(reply.photo), {}}); });
    };
    const auto open = remember<bool>("rec_show", false);
    const auto mounted = remember<bool>("rec_mount", false);
    const auto menu = remember<bool>("rec_menu", false);
    const auto front = remember<bool>("cam_face", false);
    const auto movie = remember<bool>("cam_movie", false);
    const auto cam_seq = remember<unsigned>("cam_seq", 0);
    const bool live = media.camera.open && mounted.get() && room && !form.busy;
    const auto cam = remember<CamView>("cam_info", {}, front.get(), live, cam_seq.get());
    const auto busy = remember<bool>("cam_busy", false);
    const auto taking = remember<bool>("cam_take", false);
    const auto note = remember<std::string>("cam_note", {}, front.get(), live);
    const auto zoom = remember<float>("cam_zoom", 1, front.get(), live, cam_seq.get());
    const auto lamp = remember<int>("cam_lamp", 0, front.get(), live, cam_seq.get());
    const auto review = remember<std::optional<ClipSrc>>("rec_clip", {});
    if (live) key("camera_" + std::to_string(cam_seq.get()) + (front.get() ? "_front" : "_rear"), [&] {
        const auto pipe = remember("cam_pipe", [] { return std::make_shared<Action>(); }).get();
        DisposableEffect("cam_open", [=] {
            *pipe = media.camera.open(front.get(), [cam](const CamView& view) { cam.set(view); });
        }, [pipe] {
            if (auto close = std::exchange(*pipe, {})) close();
        });
    });
    const auto close = [open, menu] { open.set(false); menu.set(false); };
    const auto capture = [=](bool video) {
        const auto take = video ? media.camera.record : media.camera.snap;
        if (!cam.get().ready || busy.get() || !take) return;
        busy.set(true);
        taking.set(video);
        note.set({});
        const ShotDone done = [=](CamShot item, const std::string& issue) {
            busy.set(false);
            taking.set(false);
            note.set(issue);
            if (!open.get() || item.image.empty()) return;
            add(std::move(item));
            if (!col_count(layout.get())) close();
        };
        if (!take(done)) done({}, video ? "Could not start recording." : "Could not take a photo.");
    };
    ColOps ops;
    ops.swap = [picks](int from, int to) {
        auto next = picks.get();
        std::swap(next.at(from), next.at(to));
        picks.set(std::move(next));
    };
    ops.retake = [picks](int i) {
        auto next = picks.get();
        next.at(i) = {};
        picks.set(std::move(next));
    };
    ops.remove = [picks, layout, set_col](int i) {
        auto next = picks.get();
        const int count = col_count(layout.get());
        for (int n = i; n + 1 < count; ++n) next[n] = std::move(next[n + 1]);
        picks.set(std::move(next));
        set_col(col_delete(layout.get(), i));
    };
    ColCells cells{};
    std::vector<ImageBitmap> album;
    std::vector<ClipSrc> videos;
    for (int i = 0; i < count; ++i) {
        if (const auto& shot = shots[i]; shot.id) {
            cells[i].id = shot.id;
            cells[i].frame = [img = shot.photo] { return img; };
            album.push_back(shot.photo);
            if (shot.video) videos.push_back(*shot.video);
        }
    }

    if (!mounted.get()) {
        if (media.pick || media.camera.open) {
            Row(Modifier{}.fillMaxWidth(), [&] {
                if (media.camera.open)
                    FilledTonalButton([open, mounted, cam_seq] {
                        cam_seq.set(cam_seq.get() + 1);
                        mounted.set(true);
                        open.set(true);
                    }, Modifier{}.key("cam_open"), [] { Text("Camera", 14); }, !form.busy);
                if (media.pick)
                    OutlinedButton(choose, Modifier{}.key("add_pic"),
                        [wait = form.busy] { Text(wait ? "Opening…" : "Add photo", 14); }, room && !form.busy);
                if (!album.empty())
                    TextButton([picks] { picks.set({}); }, Modifier{}.key("new_col"),
                               [] { Text("New collage", 14); }, !form.busy);
            }, 8);
            PickNote(form);
        }
        if (col_count(layout.get())) {
            auto inline_ops = ops;
            inline_ops.camera.tap = [=](TouchAt) {
                if (media.pick) choose();
                else if (samples) add({preview, {}});
            };
            Box(Modifier{}.fillMaxWidth().height(224).clip(), [&] {
                CollageView(layout.get(), cells, [preview, samples] { return samples ? preview : ImageBitmap{}; },
                            inline_ops, true, safe);
            });
        }
        Row(Modifier{}.fillMaxWidth().height(52).background(Color::hex(0x222226)), [&] {
            CollageButton(preset.get(), picker.get(), false, [picker] { picker.set(!picker.get()); },
                          Modifier{}.size(48, 52).key("layout_btn"));
            Box(Modifier{}.weight(1).fillMaxHeight(), [&] {
                CollagePicker(picker.get(), layout.get(), [set_col, picker](ColSpec spec) {
                    set_col(spec);
                    picker.set(false);
                }, Modifier{}.size(std::max(1.f, windowSize().w - 80), 52));
            });
        });
        if (!album.empty()) {
            Text("Album preview", 18, {}, inherit, FontWeight::Medium);
            if (media.clip.open) for (std::size_t i = 0; i < videos.size(); ++i)
                TextButton([review, clip = videos[i]] { review.set(clip); }, Modifier{}.key("col_play_" + std::to_string(i)),
                    [label = videos.size() == 1 ? std::string("Play video") : "Play video " + std::to_string(i + 1)] {
                        Text(label, 14);
                    });
            Album(album);
        }
    }

    if (mounted.get()) {
        const auto art = remember("rec_icons", [&] {
            return RecArt{read_art(read, "media/rec_flip.rgba"),
                {read_art(read, "media/rec_flash_off.rgba"), read_art(read, "media/rec_flash_auto.rgba"),
                 read_art(read, "media/rec_flash_on.rgba")}};
        }).get();
        RecUi rec;
        const auto& camera = cam.get();
        rec.open = open.get();
        rec.ready = camera.ready;
        rec.running = camera.running;
        rec.busy = form.busy || busy.get();
        rec.video = movie.get();
        rec.denied = camera.denied;
        rec.flash = media.camera.lamp ? camera.flash : 0;
        rec.lamp = lamp.get();
        rec.reduced = reduced;
        rec.issue = !camera.issue.empty() ? camera.issue : !note.get().empty() ? note.get() : form.issue;
        rec.frame = media.camera.frame;
        rec.cover = album.empty() ? ImageBitmap{} : album.back();
        rec.layout = layout.get();
        rec.preset = preset.get();
        rec.col_menu = menu.get();
        rec.cells = cells;
        rec.col_ops = ops;
        rec.exit = [close, taking, end = media.camera.end] {
            if (taking.get() && end) end(false);
            else close();
        };
        rec.closed = [mounted, menu] { mounted.set(false); menu.set(false); };
        if (media.pick) rec.browse = choose;
        rec.retry = [cam_seq] { cam_seq.set(cam_seq.get() + 1); };
        rec.flip = [front] { front.set(!front.get()); };
        rec.lamp_act = [lamp, cam, movie, set = media.camera.lamp] {
            const int current = lamp.get();
            const int next = cam.get().flash == 2 && !movie.get() ? (current + 1) % 3 : current == 2 ? 0 : 2;
            lamp.set(next);
            if (set) set(next);
        };
        if (media.camera.zoom) {
            const auto set_zoom = [zoom, cam, set = media.camera.zoom](float ratio) {
                if (!std::isfinite(ratio)) return;
                const float next = std::clamp(ratio, 1.f, std::max(1.f, cam.get().max_zoom));
                if (next != zoom.get()) { zoom.set(next); set(next); }
            };
            rec.zoom = [zoom, set_zoom](float scale) { if (scale > 0) set_zoom(zoom.get() * scale); };
            rec.zoom_to = [cam, set_zoom](float unit) { set_zoom(1 + unit * (cam.get().max_zoom - 1)); };
        }
        rec.focus = media.camera.focus;
        rec.snap = [capture] { capture(false); };
        if (media.camera.record && media.camera.end) {
            rec.mode = [movie, lamp, set = media.camera.lamp] {
                movie.set(!movie.get());
                if (movie.get() && lamp.get() == 1) {
                    lamp.set(0);
                    if (set) set(0);
                }
            };
            rec.record = [capture] { capture(true); };
            rec.end = media.camera.end;
        }
        rec.col_toggle = [menu, layout, preset, set_col] {
            if (!col_count(layout.get())) set_col(preset.get());
            menu.set(true);
        };
        rec.col_close = [menu] { menu.set(false); };
        rec.col_flat = [menu, set_col] { menu.set(false); set_col({}); };
        rec.col_pick = set_col;
        rec.col_next = close;
        RecCamera(rec, art, safe);
    }
    if (const auto& src = review.get()) {
        const auto exit = [review] { review.set({}); };
        Fullscreen(exit, Modifier{}.background(colorScheme().background).key("rec_review"), [&] {
            SafeArea(safe, Modifier{}.fillMaxSize().background(colorScheme().background), [&] {
                Column(Modifier{}.fillMaxSize().padding(16, 12), [&] {
                    IconButton(IconName::Back, exit, Modifier{}.key("rec_play_back"));
                    PlayFile(*src, media.clip, read);
                }, 12);
            });
        });
    }
}

void CropPane(const ImageBitmap& photo, const AssetRead& read, Insets safe, bool reduced, const FindCut& subjects) {
    const auto pose = remember<CropPose>("crop_pos", {});
    const auto kept = remember<std::shared_ptr<CutMask>>("cut_kept", {});
    const auto edit = remember<std::shared_ptr<CutMask>>("cut_edit", {});
    const float side = std::max(1.f, std::min(320.f, windowSize().w - 32));
    Row(Modifier{}.fillMaxWidth(), [&] {
        FilledTonalButton([=] {
            edit.set(kept.get() ? std::make_shared<CutMask>(*kept.get()) : std::make_shared<CutMask>(photo));
        }, Modifier{}.key("edit_cut"), [] { Text("Cut out", 14); });
        TextButton([pose, kept] { pose.set({}); kept.set({}); }, Modifier{}.key("reset_cut"),
                   [] { Text("Reset", 14); }, kept.get() || !(pose.get() == CropPose{}));
    }, 8);
    Box(Modifier{}.fillMaxWidth().height(side), [&] {
        MakerCanvas(kept.get() ? kept.get()->image() : photo, pose, side, !edit.get());
    }, Alignment::Center);
    if (edit.get()) {
        const auto close = [edit] { edit.set({}); };
        const auto icons = remember("cut_icons", [&] {
            return std::array<ImageBitmap, 4>{read_art(read, "media/cut_magic.rgba"), read_art(read, "media/cut_erase.rgba"),
                                              read_art(read, "media/cut_back.rgba"), read_art(read, "media/cut_edge.rgba")};
        }).get();
        Fullscreen(close, Modifier{}.background(colorScheme().background).key("cut_full"), [&] {
            CutView(edit.get(), pose.get(), bool(kept.get()), true, safe, {subjects, reduced, icons}, close,
                    [edit, kept, close] { kept.set(edit.get()); close(); });
        });
    }
}

struct PaintPad {
    explicit PaintPad(const ImageBitmap& photo) : raster(photo, 640) {}
    InkRaster raster;
    InkPath live;
    std::vector<InkPath> paths;
};

void Paint(const ImageBitmap& photo, Insets safe, const Action& blur) {
    const auto pad = remember("pad", [&] { return std::make_shared<PaintPad>(photo); }, photo.identity()).get();
    const auto color = remember<std::uint32_t>("rgb", ink_tones.front());
    const auto picker = remember<bool>("palette", false);
    const auto drop = remember<bool>("pipette", false);
    const auto point = remember<std::optional<Vec2>>("sample", {});
    const auto tool = remember<InkTool>("brush", InkTool::Pen);
    const auto menu = remember<bool>("brushes", false);
    const auto count = remember<int>("strokes", 0);
    const auto rev = remember<unsigned>("ink_rev", 0);
    const auto dirty = [rev] { rev.set(rev.get() + 1); };
    rev.get();
    Gestures draw;
    draw.track = [=](Pointer phase, TouchAt at) {
        const auto box = ink_fit(at.box, photo);
        if (phase == Pointer::Cancel) {
            pad->raster.cancel();
            pad->live = {};
            point.set({});
            dirty();
            return;
        }
        const Vec2 uv{(at.at.x - box.x) / box.w, (at.at.y - box.y) / box.h};
        if (drop.get()) {
            point.set(uv);
            if (phase == Pointer::Up) {
                const auto chip = pad->raster.sample(uv, {});
                const auto i = (chip.height() / 2 * chip.width() + chip.width() / 2) * 4;
                const auto& rgba = chip.pixels();
                color.set(std::uint32_t(rgba[i + 3]) << 24 | std::uint32_t(rgba[i]) << 16 |
                          std::uint32_t(rgba[i + 1]) << 8 | rgba[i + 2]);
                point.set({});
                drop.set(false);
            }
            return;
        }
        auto& path = pad->live;
        if (phase == Pointer::Down) {
            if (!box.contains(at.at)) return;
            path = {tool.get(), ink_color(color.get()), .027f, {}};
        } else if (path.points.empty()) return;
        const auto first = path.points.size();
        path.points.push_back(uv);
        pad->raster.update(path, first);
        if (phase == Pointer::Up) {
            pad->raster.commit(path);
            pad->paths.push_back(std::move(path));
            path = {};
            count.set(int(pad->paths.size()));
        }
        dirty();
    };
    CanvasDraw(Modifier{}.fillMaxWidth().height(246).gestures(std::move(draw)).key("paint_pad"),
        [=](Canvas& cv, Rect area, float alpha) {
            const auto box = ink_fit(area, photo);
            cv.clip(box);
            cv.image(box, photo, ContentScale::Fit, {}, {1, 1, 1, alpha});
            pad->raster.paint(cv, box, alpha, pad->live.points.empty() ? nullptr : &pad->live);
            cv.unclip();
            if (point.get()) {
                const auto pt = *point.get();
                const auto chip = pad->raster.sample(pt, {1.f / photo.width(), 1.f / photo.height()});
                InkLens(cv, {box.x + pt.x * box.w, box.y + pt.y * box.h}, 48, chip, 1);
            }
        });
    static constexpr const char* names[] = {"Pen", "Arrow", "Marker", "Neon", "Blur", "Eraser"};
    Row(Modifier{}.fillMaxWidth(), [&] {
        OutlinedButton([menu] { menu.set(true); }, Modifier{}.key("pen_menu"), [&] {
            Text(names[static_cast<int>(tool.get())], 14);
        });
        CanvasDraw(Modifier{}.size(48, 48).radius(24).clickable([picker] { picker.set(true); }).key("ink_pick"),
            [tone = color.get()](Canvas& cv, Rect box, float alpha) {
                InkSwatch(cv, {box.x + box.w / 2, box.y + box.h / 2}, 15, tone, alpha);
            }, {}, DrawTime::Content);
        TextButton([pad, count] {
            pad->paths.pop_back();
            pad->raster.reset();
            for (const auto& path : pad->paths) { pad->raster.update(path, 0); pad->raster.commit(path); }
            count.set(int(pad->paths.size()));
        }, Modifier{}.key("ink_undo"), [] { Text("Undo", 14); }, count.get() > 0);
    }, 8);
    DropdownMenu(menu.get(), [menu] { menu.set(false); }, Modifier{}.width(140).radius(12), [&] {
        for (int i = 0; i < 6; ++i) DropdownMenuItem([i] { Text(names[i], 15); },
            [=] { tool.set(static_cast<InkTool>(i)); menu.set(false); });
    }, "pen_menu", false, MenuStyle::Glass, safe);
    if (picker.get()) InkPalette(color.get(), [=](std::uint32_t tone) { color.set(tone); picker.set(false); },
        blur, [drop] { drop.set(true); }, fullSize(), safe);
}

void Timeline(const Photos& photos, const AssetRead& read) {
    constexpr int slide_ms = 3000, length = 3 * slide_ms;
    const auto span = remember<std::pair<int, int>>("trim", {0, length});
    const auto pos = remember<int>("play_pos", 0);
    const auto run = remember<bool>("play", false);
    const auto rate = remember<int>("rate", 100);
    const auto shown = remember<bool>("strip", true);
    const auto frames = remember("frames", [&] {
        return std::make_shared<const std::vector<ImageBitmap>>(photos.begin(), photos.end());
    }).get();
    const auto arrow = remember("trim_tip", [&] { return read_art(read, "media/note_tip.rgba"); }).get();
    const auto art = remember("haze_art", [&] {
        return HazeArt{read_art(read, "media/haze_noise.rgba"), read_art(read, "media/box_find_i.rgba"),
                       read_art(read, "media/box_find_x.rgba")};
    }).get();
    if (run.get()) {
        const auto start = pos.get(), speed = rate.get(), end = span.get().second;
        LaunchedEffect("slides_" + std::to_string(speed), [=](const TaskContext& tick) {
            const int now = static_cast<int>(std::min<double>(end, start + tick.elapsed * 10 * speed));
            pos.set(now);
            if (now >= end) { run.set(false); return TaskStep::done(); }
            const int next = std::min(end, (now / slide_ms + 1) * slide_ms);
            return TaskStep::delay(double(next - now) / (speed * 10));
        });
    }
    const auto play = [=] {
        if (!run.get() && (pos.get() >= span.get().second || pos.get() < span.get().first))
            pos.set(span.get().first);
        run.set(!run.get());
    };
    const auto seek = [=] { run.set(false); pos.set(span.get().first); };
    const auto stop = [=] { seek(); shown.set(false); };
    const auto slide = std::min(int(photos.size()) - 1, pos.get() / slide_ms);
    CompositionLocalProvider(LocalHazeArt, art, [&] {
        const auto strip = VoiceHud({shown.get() ? "slides" : "", "Photos", rate.get(), run.get(), false, "Slideshow"},
                                    {play, seek, stop, [rate](int value) { rate.set(value); }});
        Box(Modifier{}.fillMaxWidth().height(218).radius(12).clip(), [&] {
            Image(photos[slide], Modifier{}.fillMaxSize(), ContentScale::Crop);
            if (strip.content) strip.content();
        });
    });
    NoteRail rail;
    rail.ms = length;
    rail.first = span.get().first;
    rail.last = span.get().second;
    rail.frames = frames;
    rail.arrow = arrow;
    rail.drag = [run](bool down) { if (down) run.set(false); };
    rail.change = [span, pos](int first, int last, int at) { span.set({first, last}); pos.set(at); };
    NoteTimeline(Modifier{}.fillMaxWidth().height(44), rail);
    if (!shown.get()) TextButton([shown] { shown.set(true); }, Modifier{}.key("show_play"),
                                 [] { Text("Playback controls", 14); });
}

void PlayFile(const ClipSrc& src, const ClipOps& clip, const AssetRead& read) {
    const auto view = remember<ClipView>("clip_info", {});
    const auto watch = remember("clip_job", [] { return std::make_shared<Action>(); }).get();
    DisposableEffect("clip_open", [=] {
        *watch = clip.open(src, [view](const ClipView& info) { view.set(info); });
    }, [watch] {
        if (auto close = std::move(*watch)) close();
    });
    const auto& info = view.get();
    const bool ready = info.issue.empty() && info.ms > 0 && !info.loading;
    const auto range = remember<std::pair<int, int>>("play_rng", {0, info.ms}, info.ms);
    const auto shown = remember<bool>("play_bar", true);
    const auto drag = [clip, range](bool active) {
        if (active) clip.play(false, range.get().first, range.get().second);
    };
    VoiceBtns btns;
    if (ready) {
        btns.play = [clip, range, view] { clip.play(!view.get().playing, range.get().first, range.get().second); };
        btns.jump = [clip, range] { clip.seek(range.get().first); };
        btns.speed = clip.rate;
    }
    btns.stop = [shown, drag] { drag(true); shown.set(false); };
    const auto art = remember("file_art", [&] {
        return HazeArt{read_art(read, "media/haze_noise.rgba"), read_art(read, "media/box_find_i.rgba"),
                       read_art(read, "media/box_find_x.rgba")};
    }).get();
    const bool video = src.kind == PickKind::Video;
    CompositionLocalProvider(LocalHazeArt, art, [&] {
        const auto strip = VoiceHud({shown.get() ? "media_file" : "", src.title, info.rate, info.playing,
                                     info.loading, video ? "Video" : "Audio"}, btns);
        if (video) {
            Box(Modifier{}.fillMaxWidth().height(218).radius(12).clip().background(Color::hex(0x171719)), [&] {
                CanvasDraw(Modifier{}.fillMaxSize().input(false), [get = clip.frame]
                        (Canvas& canvas, Rect box, float alpha) {
                    const auto frame = get();
                    if (!frame.empty()) canvas.image(box, frame, ContentScale::Fit, {}, {1, 1, 1, alpha});
                });
                if (strip.content) strip.content();
            });
        } else if (strip.content) strip.content();
    });
    if (!info.issue.empty()) Text(info.issue, 14, {}, colorScheme().error);
    if (ready && video) {
        const auto arrow = remember("file_tip", [&] { return read_art(read, "media/note_tip.rgba"); }).get();
        NoteRail rail{info.ms, range.get().first, range.get().second, info.thumbs, drag,
            [clip, range](int first, int last, int at) { range.set({first, last}); clip.seek(at); }, arrow};
        NoteTimeline(Modifier{}.fillMaxWidth().height(44), rail);
    } else if (ready) {
        Slider(float(info.at) / info.ms, [clip, ms = info.ms](float part) {
            clip.seek(int(std::lround(part * ms)));
        }, Modifier{}.fillMaxWidth().key("audio_at"));
    }
    if (!shown.get()) TextButton([shown] { shown.set(true); }, Modifier{}.key("show_play"),
                                 [] { Text("Playback controls", 14); });
}

void MediaTime(const Photos& photos, const AssetRead& read, const MediaOps& media) {
    const auto file = remember<std::optional<ClipSrc>>("file", {});
    const auto serial = remember<unsigned>("file_seq", 0);
    if (media.pick && media.clip.open) {
        const auto form = pick_form(media.pick);
        const auto open = [form, file, serial](PickKind kind) {
            form.open(kind, [file, serial, kind](PickReply reply) {
                file.set(ClipSrc{std::move(reply.uri), std::move(reply.title), kind, {}});
                serial.set(serial.get() + 1);
            });
        };
        Row(Modifier{}.fillMaxWidth(), [&] {
            OutlinedButton([open] { open(PickKind::Video); }, Modifier{}.key("open_vid"),
                [] { Text("Open video", 14); }, !form.busy);
            OutlinedButton([open] { open(PickKind::Audio); }, Modifier{}.key("open_aud"),
                [] { Text("Open audio", 14); }, !form.busy);
        }, 8);
        if (form.busy) Text("Opening…", 14);
        PickNote(form);
    }
    if (const auto& src = file.get()) key("clip_" + std::to_string(serial.get()), [&] { PlayFile(*src, media.clip, read); });
    else Timeline(photos, read);
}

void PicTools(const Photos& photos, bool crop, const AssetRead& read, bool reduced, Insets safe,
              const MediaOps& media, const Action& blur) {
    const auto pick = remember<int>("photo", 0);
    const auto imported = remember<ImageBitmap>("import", {});
    const int count = int(photos.size()) + !imported.get().empty();
    const auto image = [&](int index) { return index < int(photos.size()) ? photos[index] : imported.get(); };
    if (media.pick) {
        const auto form = pick_form(media.pick);
        OutlinedButton([form, imported, pick, slot = int(photos.size())] {
            form.open(PickKind::Photo, [imported, pick, slot](PickReply reply) {
                imported.set(std::move(reply.photo));
                pick.set(slot);
            });
        }, Modifier{}.key("open_pic"), [busy = form.busy] { Text(busy ? "Opening…" : "Open photo", 14); }, !form.busy);
        PickNote(form);
    }
    Row(Modifier{}.fillMaxWidth(), [&] {
        for (int i = 0; i < count; ++i) {
            auto mod = Modifier{}.size(52, 52).radius(10).clip().clickable([pick, i] { pick.set(i); })
                                 .key("photo_" + std::to_string(i));
            if (i == pick.get()) mod = mod.border(colorScheme().primary, 2);
            Box(mod, [&] { Image(image(i), Modifier{}.fillMaxSize(), ContentScale::Crop); });
        }
    }, 8);
    const auto photo = image(pick.get());
    key("photo_edit_" + std::to_string(photo.identity()), [&] {
        if (crop) CropPane(photo, read, safe, reduced, media.subjects);
        else Paint(photo, safe, blur);
    });
}

enum class Tool { Collage, Crop, Paint, Play };

} // namespace

void MediaPane(const m3::ScrollState& scroll, const AssetRead& read, bool reduced, m3::Insets safe,
               const MediaOps& media, const m3::Action& blur) {
    using namespace m3;
    const auto photos = remember("photos", [&] {
        return Photos{read_art(read, "media/astronaut.rgba"), read_art(read, "media/rocket.rgba"),
                      read_art(read, "media/camera.rgba")};
    }).get();
    const auto tab = remember<Tool>("media_page", Tool::Crop);
    Column(Modifier{}.fillMaxWidth().weight(1), [&] {
        TabRow(Modifier{}.fillMaxWidth(), [&] {
            constexpr std::pair<Tool, const char*> tools[] = {
                {Tool::Crop, "Crop"}, {Tool::Paint, "Paint"}, {Tool::Collage, "Collage"}, {Tool::Play, "Play"}};
            for (const auto& entry : tools) {
                const auto tool = entry.first;
                Tab(tool == tab.get(), [tab, scroll, tool] {
                    if (tool == tab.get()) return;
                    scroll.scrollBy(-scroll.value());
                    tab.set(tool);
                }, [label = entry.second] { Text(label, 13); }, Modifier{}.weight(1).key("media_tab_" + std::to_string(int(tool))));
            }
        });
        Column(Modifier{}.fillMaxWidth().weight(1).verticalScroll(scroll, true).padding(16, 12).key("show_body"), [&] {
            if (tab.get() == Tool::Collage) Collages(photos, read, safe, reduced, media);
            else if (tab.get() == Tool::Play) MediaTime(photos, read, media);
            else PicTools(photos, tab.get() == Tool::Crop, read, reduced, safe, media, blur);
        }, 12);
    });
}

} // namespace demo
