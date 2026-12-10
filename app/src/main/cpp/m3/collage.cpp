#include <m3/collage.hpp>

#include <m3/components.hpp>

#include <algorithm>
#include <cmath>

namespace m3 {
namespace {

constexpr ColSpec single{1, 0, 0};
const ColCells no_cells{};
constexpr float glyph_dp = 32.f;
constexpr int glyph_px = 96;
constexpr float edge_px = glyph_dp / glyph_px;
const auto white = Color::hex(0xffffff);
const auto black = Color::hex(0x000000);

Vec2 center(Rect box) {
    return {box.x + box.w * .5f, box.y + box.h * .5f};
}

float cover(float dist) {
    return std::clamp(.5f - dist / edge_px, 0.f, 1.f);
}

float round_at(Vec2 at, Rect box, float radius) {
    const auto mid = center(box);
    const float x = std::abs(at.x - mid.x) - box.w * .5f + radius;
    const float y = std::abs(at.y - mid.y) - box.h * .5f + radius;
    return cover(std::hypot(std::max(x, 0.f), std::max(y, 0.f)) + std::min(std::max(x, y), 0.f) - radius);
}

ImageBitmap glyph(ColSpec layout, bool crossed) {
    constexpr Rect outer{-20.f / 3, -28.f / 3, 40.f / 3, 56.f / 3};
    constexpr float wide = 10, high = 46.f / 3, gap = 1.33f;
    const int rows = int(std::count_if(layout.begin(), layout.end(), [](int cols) { return cols > 0; }));
    const float cell_h = (high - (rows - 1) * gap) / rows;
    std::array<Rect, col_max> voids{};
    std::array<std::array<float, 4>, col_max> radii{};
    int count = 0;
    for (int row = 0; row < rows; ++row) {
        const int cols = layout[row];
        const float cell_w = (wide - (cols - 1) * gap) / cols;
        for (int col = 0; col < cols; ++col, ++count) {
            voids[count] = {-wide * .5f + col * (cell_w + gap), -high * .5f + row * (cell_h + gap), cell_w, cell_h};
            radii[count] = {float(row == 0 && col == 0), float(row == 0 && col == cols - 1),
                float(row == rows - 1 && col == cols - 1), float(row == rows - 1 && col == 0)};
        }
    }
    std::vector<std::uint8_t> pixels(glyph_px * glyph_px * 4, 255);
    for (int y = 0; y < glyph_px; ++y) for (int x = 0; x < glyph_px; ++x) {
        const Vec2 at{(x + .5f) * edge_px - glyph_dp * .5f, (y + .5f) * edge_px - glyph_dp * .5f};
        float alpha = round_at(at, outer, 3);
        for (int i = 0; alpha > 0 && i < count; ++i) {
            const auto mid = center(voids[i]);
            const int side = at.y < mid.y ? int(at.x >= mid.x) : 3 - int(at.x >= mid.x);
            alpha *= 1 - round_at(at, voids[i], radii[i][side]);
        }
        if (crossed) {
            const float diag = std::clamp((at.x + at.y) * .5f, -8.66f, 8.66f);
            const float dist = std::hypot(at.x - diag, at.y - diag);
            alpha = alpha * (1 - cover(dist - 3.33f * .5f)) + cover(dist - 1.33f * .5f);
        }
        pixels[(y * glyph_px + x) * 4 + 3] = std::uint8_t(std::lround(255 * alpha));
    }
    return {glyph_px, glyph_px, std::move(pixels)};
}

// Inside the selection disc, cut the glyph through to the camera backdrop.
ImageBitmap select_g(const ImageBitmap& plain, float part) {
    const float rad = glyph_dp * .5f * part;
    auto pixels = plain.pixels();
    for (int y = 0; y < glyph_px; ++y) for (int x = 0; x < glyph_px; ++x) {
        const float dx = (x + .5f) * edge_px - glyph_dp * .5f;
        const float dy = (y + .5f) * edge_px - glyph_dp * .5f;
        auto& alpha = pixels[(y * glyph_px + x) * 4 + 3];
        const float disc = cover(std::hypot(dx, dy) - rad);
        alpha = std::uint8_t(std::lround(alpha + (255 - 2 * alpha) * disc));
    }
    return {glyph_px, glyph_px, std::move(pixels)};
}

struct ColDrag {
    std::uint64_t id = 0;
    int slot = -1;
    Rect area;
    Vec2 start, point, offset;
    bool active = false;
};

struct ColMenu {
    std::uint64_t id = 0;
    Vec2 point;
};

int col_hit(ColSpec layout, Rect area, Vec2 point) {
    const auto boxes = col_rects(layout, area);
    const auto end = boxes.begin() + col_count(layout);
    const auto hit = std::find_if(boxes.begin(), end, [&](Rect box) { return box.contains(point); });
    return hit == end ? -1 : int(hit - boxes.begin());
}

Rect fit_cell(Rect box, Rect area) {
    return {area.x + box.x * area.w, area.y + box.y * area.h, box.w * area.w, box.h * area.h};
}

struct ColPaint {
    Rect rect;
    float fill = 1;
};

void menu_view(const State<ColMenu>& menu, int slot, const ColCell& cell, const ColOps& ops, Insets safe) {
    const auto close = [menu] { menu.set({}); };
    auto theme = Scheme::dark();
    theme.surfaceContainerHigh = Color::hex(0x222226);
    theme.surfaceVariant = Color::hex(0x606065);
    theme.primary = white;
    const auto red = Color::hex(0xff6b71);
    const Content body = [&] {
        Column(Modifier{}.fillMaxWidth().padding(0, 4), [&] {
            if (cell.video && ops.volume) {
                Row(Modifier{}.fillMaxWidth().height(48).padding(14, 0).contentColor(white), [&] {
                    Icon(cell.volume > 0 ? IconName::VolOn : IconName::VolOff, 22, {}, white);
                    Slider(cell.volume, [change = ops.volume, slot](float value) { change(slot, value); },
                           Modifier{}.weight(1).key("col_volume"), 0, 1.5f);
                }, 4, Arrangement::Start, Alignment::CenterVertically);
                Divider(Modifier{}.background(white.opacity(.12f)));
            }
            if (ops.retake) DropdownMenuItem([] { Text("Retake", 16, {}, white); },
                [close, slot, retake = ops.retake] { close(); retake(slot); }, Modifier{}.key("col_retake"),
                [] { Icon(IconName::Refresh, 24, {}, white); });
            if (ops.remove) DropdownMenuItem([red] { Text("Delete", 16, {}, red); },
                [close, slot, remove = ops.remove] { close(); remove(slot); }, Modifier{}.key("col_remove"),
                [red] { Icon(IconName::Delete, 24, {}, red); });
            Divider(Modifier{}.background(white.opacity(.12f)));
            Row(Modifier{}.fillMaxWidth().padding(12, 8), [] {
                Icon(IconName::Info, 23, {}, white);
                Text("Hold and drag tiles to reorder them.", 13, Modifier{}.weight(1), white);
            }, 12, Arrangement::Start, Alignment::CenterVertically);
        });
    };
    MaterialTheme(theme, [&] {
        DropdownMenu(true, close, Modifier{}.width(220).radius(12).key("col_menu"), body,
                     "col_cell_" + std::to_string(slot), false, MenuStyle::Glass, safe, menu.get().point);
    }, 0);
}
} // namespace

ColSpec col_delete(ColSpec layout, int slot) {
    if (slot < 0 || slot >= col_count(layout) || col_count(layout) <= 2) return {};
    for (auto& cols : layout) {
        if (slot < cols) {
            --cols;
            break;
        }
        slot -= cols;
    }
    const auto end = std::remove(layout.begin(), layout.end(), 0);
    std::fill(end, layout.end(), 0);
    return layout;
}

void CollageButton(ColSpec layout, bool active, bool crossed, Action action, const Modifier& mod) {
    if (crossed) layout = col_specs.back();
    else if (col_count(layout) == 0) layout = col_default;
    const auto plain = remember("col_glyph", [layout, crossed] { return glyph(layout, crossed); }, layout, crossed).get();
    const float part = animateFloatAsState(active && !crossed ? 1.f : 0.f, "col_on", tween(380, Easing::QuinticOut));
    const auto on_glyph = remember("col_on_g", [plain] { return select_g(plain, 1); }, layout, crossed).get();
    const auto art = part <= 0 ? plain : part >= 1 ? on_glyph : select_g(plain, part);
    const float w = mod.req_w >= 0 ? mod.req_w : 56, h = mod.req_h >= 0 ? mod.req_h : 56;
    Box(mod.size(w, h).radius(28).clickable(std::move(action)), [&] {
        Image(art, Modifier{}.size(glyph_dp, glyph_dp).input(false), ContentScale::Fit);
    }, Alignment::Center);
}

void CollagePicker(bool open, ColSpec layout, std::function<void(ColSpec)> choose, const Modifier& mod) {
    const float part = animateFloatAsState(open ? 1.f : 0.f, "col_show", tween(340, Easing::QuinticOut));
    const auto found = std::find(col_specs.begin(), col_specs.end(), layout);
    const int index = found == col_specs.end() ? 6 : int(found - col_specs.begin());
    const auto scroll = rememberScrollState("col_scroll", std::max(0, index - 2) * 46.f);
    if (part <= 0) return;
    const float w = mod.req_w >= 0 ? mod.req_w : windowSize().w;
    const float h = mod.req_h >= 0 ? mod.req_h : 56;
    Box(mod.size(w, h).clip().alpha(part).input(mod.input_on && open && part > .25f).key("col_picker"), [&] {
        Row(Modifier{}.fillMaxSize().offset(w * (1 - part), 0).horizontalScroll(scroll), [&] {
            for (std::size_t i = 0; i < col_specs.size(); ++i) {
                const auto spec = col_specs[i];
                key("col_choice_" + std::to_string(i), [&] {
                    CollageButton(spec, spec == layout, false, [choose, spec] { if (choose) choose(spec); },
                                  Modifier{}.size(46, h).key("col_pick_" + std::to_string(i)));
                });
            }
        }, 0, Arrangement::Start, Alignment::CenterVertically);
    });
}

void CollageView(ColSpec layout, const ColCells& data, const ColFrame& camera,
                 const ColOps& ops, bool enabled, Insets safe) {
    const bool collage = col_count(layout) > 1;
    const auto& cells = collage ? data : no_cells;
    if (!collage) layout = single;
    const int count = col_count(layout);
    const auto end = cells.begin() + count;
    const auto empty = std::find_if(cells.begin(), end, [](const ColCell& cell) { return !cell.id; });
    const int active = empty == end ? -1 : int(empty - cells.begin());
    const auto menu = remember<ColMenu>("col_menu", {});
    const auto drag = remember<ColDrag>("col_drag", {});
    const auto menu_id = menu.get().id;
    const auto picked = std::find_if(cells.begin(), end, [menu_id](const ColCell& cell) { return cell.id == menu_id; });
    if (menu_id && (!enabled || picked == end))
        SideEffect([menu] { menu.set({}); });
    if (ops.listen) {
        const auto sound = enabled && menu_id && picked != end && picked->video ? menu_id : 0;
        SideEffect([listen = ops.listen, sound] { listen(sound); });
    }
    const auto grab = drag.get();
    const float lift = animateFloatAsState(grab.active ? 1.f : 0.f, "col_lift", tween(180, Easing::QuinticOut));
    const auto rects = col_rects(layout, {0, 0, 1, 1});
    std::array<ColPaint, col_max> parts{};
    for (int i = 0; i < count; ++i) {
        const auto id = cells[i].id;
        key(id ? "col_id_" + std::to_string(id) : "col_pos_" + std::to_string(i), [&] {
            const auto to = rects[i];
            const auto move = tween(360, Easing::QuinticOut);
            parts[i].rect = {animateFloatAsState(to.x, "col_x", move), animateFloatAsState(to.y, "col_y", move),
                animateFloatAsState(to.w, "col_w", move), animateFloatAsState(to.h, "col_h", move)};
            if (id) {
                const auto shown = remember<bool>("col_filled", false);
                if (!shown.get()) SideEffect([shown] { shown.set(true); });
                parts[i].fill = animateFloatAsState(shown.get() ? 1.f : 0.f, "col_fill", tween(180, Easing::QuinticOut));
            }
        });
    }
    Gestures move;
    if (enabled && collage && active < 0 && ops.swap) {
        move.drag_from = [drag, layout, cells](TouchAt at) {
            const int slot = col_hit(layout, at.box, at.at);
            if (slot < 0) return false;
            const auto mid = center(col_rects(layout, at.box)[slot]);
            drag.set({cells[slot].id, slot, at.box, at.at, at.at, {at.at.x - mid.x, at.at.y - mid.y}});
            return true;
        };
        move.pan = [drag, layout, swap = ops.swap](Vec2 by) {
            auto next = drag.get();
            if (!next.id) return;
            next.active = true;
            next.point = {next.start.x + by.x, next.start.y + by.y};
            const int to = col_hit(layout, next.area, next.point), from = next.slot;
            if (to >= 0) next.slot = to;
            drag.set(next);
            if (to >= 0 && to != from) swap(from, to);
        };
        move.drag_end = [drag](bool) {
            auto next = drag.get();
            next.active = false;
            drag.set(next);
        };
    }
    Box(Modifier{}.fillMaxSize().clip().input(enabled).gestures(std::move(move)).key("col_grid"), [&] {
        CanvasDraw(Modifier{}.fillMaxSize().input(false), [=](Canvas& c, Rect box, float alpha) {
            const auto frame = active >= 0 && camera ? camera() : ImageBitmap{};
            if (collage) c.rect(box, 0, Color::hex(0x1f1f1f).opacity(alpha));
            ImageBitmap blurred;
            bool tried = false;
            const auto paint = [&](int i, bool lifted) {
                auto rect = fit_cell(parts[i].rect, box);
                const auto id = cells[i].id;
                const float radius = lifted ? 12 * lift : 0;
                if (lifted) {
                    const auto mid = center(rect);
                    const float pad = std::min(10 * lift, std::min(rect.w, rect.h) * .2f);
                    rect = {rect.x + (grab.point.x - grab.offset.x - mid.x) * lift + pad,
                        rect.y + (grab.point.y - grab.offset.y - mid.y) * lift + pad,
                        rect.w - 2 * pad, rect.h - 2 * pad};
                }
                const std::array<float, 4> round{radius, radius, radius, radius};
                if (id) {
                    const auto image = cells[i].frame ? cells[i].frame() : ImageBitmap{};
                    if (parts[i].fill < 1 && !frame.empty()) c.image(rect, frame, ContentScale::Crop, round, white.opacity(alpha));
                    if (!image.empty()) c.image(rect, image, ContentScale::Crop, round, white.opacity(alpha * parts[i].fill));
                    return;
                }
                if (frame.empty()) return;
                if (i == active) {
                    c.image(rect, frame, ContentScale::Crop, round, white.opacity(alpha));
                    return;
                }
                if (!tried) {
                    tried = true;
                    blurred = c.blur(frame, {0, 0, float(frame.width()), float(frame.height())},
                                     25.f, .14f, black.opacity(100.f / 255), 0);
                }
                if (!blurred.empty()) c.image(rect, blurred, ContentScale::Crop, {}, white.opacity(alpha));
                else {
                    c.image(rect, frame, ContentScale::Crop, {}, white.opacity(alpha));
                    c.rect(rect, 0, black.opacity(.75f * alpha));
                }
            };
            int raised = -1;
            for (int i = 0; i < count; ++i) {
                if (lift > 0 && grab.id && grab.id == cells[i].id) raised = i;
                else if (i != active) paint(i, false);
            }
            if (active >= 0) paint(active, false);
            if (raised >= 0) paint(raised, true);
        });
        Column(Modifier{}.fillMaxSize(), [&] {
            int slot = 0;
            for (const int cols : layout) {
                if (!cols) break;
                Row(Modifier{}.fillMaxWidth().weight(1), [&] {
                    for (int col = 0; col < cols; ++col, ++slot) {
                        Gestures touch;
                        if (slot == active) touch = ops.camera;
                        else if (cells[slot].id && (ops.retake || ops.remove || (cells[slot].video && ops.volume))) {
                            touch.hold = [menu, id = cells[slot].id](TouchAt at) { menu.set({id, at.at}); };
                        }
                        Box(Modifier{}.fillMaxHeight().weight(1).gestures(std::move(touch))
                            .key("col_cell_" + std::to_string(slot)), {});
                    }
                });
            }
        });
        if (enabled && menu_id && picked != end)
            menu_view(menu, int(picked - cells.begin()), *picked, ops, safe);
    });
}

} // namespace m3
