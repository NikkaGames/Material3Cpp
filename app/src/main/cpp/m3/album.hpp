#pragma once

#include <algorithm>
#include <array>
#include <cmath>
#include <limits>
#include <vector>

namespace m3::album {

inline int ceil_dp(float value, float density) {
    return static_cast<int>(std::ceil(value * density));
}

enum Edge { Left = 1, Right = 2, Top = 4, Bottom = 8 };

struct View {
    int parent, short_px, long_px;
    float density;
    bool out, avatar, share;
    int dp(float value) const { return ceil_dp(value, density); }
    int px(int units) const { return static_cast<int>(std::ceil(units / 1000.f * parent)); }
};

struct Tile {
    int x, y, w, h, edge;
};

struct Grid {
    int w = 0, h = 0;
    std::vector<Tile> tiles;
};

struct Pos {
    int min_x, max_x, y, end_y, w, edge;
    float h;
    int span, inset = 0;
};

inline constexpr float frame_h = 814.f;
using Rows = std::array<int, 4>;

inline Rows choose_rows(const std::vector<float>& ratios, int width, int min_w, float average) {
    const int count = static_cast<int>(ratios.size());
    Rows best{};
    float error = std::numeric_limits<float>::infinity();
    const auto score = [&](Rows rows) {
        float height = 0, low = std::numeric_limits<float>::infinity();
        bool falls = false;
        int at = 0;
        for (std::size_t row = 0; row < rows.size() && rows[row]; ++row) {
            float sum = 0;
            for (int i = 0; i < rows[row]; ++i) sum += ratios[at++];
            const float h = width / sum;
            height += h;
            low = std::min(low, h);
            falls |= row > 0 && rows[row - 1] > rows[row];
        }
        float diff = std::abs(height - width / 3 * 4);
        if (falls) diff *= 1.2f;
        if (low < min_w) diff *= 1.5f;
        if (diff < error) {
            error = diff;
            best = rows;
        }
    };
    // Preserve the reference enumeration order for ties.
    for (int a = 1; a < count && a <= 3; ++a) {
        const int b = count - a;
        if (b <= 3) score({a, b});
    }
    for (int a = 1; a < count - 1 && a <= 3; ++a) {
        for (int b = 1; b < count - a && b <= (average < .85f ? 4 : 3); ++b) {
            const int c = count - a - b;
            if (c <= 3) score({a, b, c});
        }
    }
    for (int a = 1; a < count - 2 && a <= 3; ++a) {
        for (int b = 1; b < count - a - 1 && b <= 3; ++b) {
            for (int c = 1; c < count - a - b && c <= 3; ++c) {
                const int d = count - a - b - c;
                if (d <= 3) score({a, b, c, d});
            }
        }
    }
    return best;
}

inline float fit_ratio(float ratio) {
    return ratio > 0 && std::isfinite(ratio) ? ratio : 1.f;
}

enum class AlbumUse { Chat, Review };

inline std::vector<Pos> calc_shape(std::vector<float> ratio, int width, int short_px,
                                   float density, bool left_fix, AlbumUse use) {
    const auto count = ratio.size();
    if (count < 2 || count > 10) return {};
    const auto dp = [density](float value) { return ceil_dp(value, density); };
    const float unit = std::max(1, short_px) / static_cast<float>(width);
    const int min_w = std::clamp(static_cast<int>(dp(120) / unit), 1, width - 1);
    const int pad_w = static_cast<int>(dp(40) / unit);
    const float min_h = dp(100) / frame_h;
    float average = 1;
    bool force = false;
    for (auto& r : ratio) {
        r = fit_ratio(r);
        average += r;
        force |= r > 2;
    }
    average /= count;
    const auto type = [](float r) { return r > 1.2f ? 'w' : r < .8f ? 'n' : 'q'; };
    std::vector<Pos> pos;
    pos.reserve(count);
    const auto put = [&](int min_x, int max_x, int min_y, int max_y, int w, float h, int edges) {
        pos.push_back({min_x, max_x, min_y, max_y, w, edges, h, w});
    };
    if (!force && count == 2) {
        const bool wide = type(ratio[0]) == 'w' && type(ratio[1]) == 'w';
        const double wide_cut = use == AlbumUse::Review
            ? 1.4 * static_cast<double>(width / frame_h) : 1.4 * width / frame_h;
        if (wide && average > wide_cut && ratio[0] - ratio[1] < .2) {
            const float h = std::round(std::min({width / ratio[0], width / ratio[1], frame_h / 2})) / frame_h;
            put(0, 0, 0, 0, width, h, Left | Right | Top);
            put(0, 0, 1, 1, width, h, Left | Right | Bottom);
        } else {
            int w = width / 2;
            if (!wide && !(type(ratio[0]) == 'q' && type(ratio[1]) == 'q')) {
                const int second = static_cast<int>(std::max(.4f * width, std::round(
                    width / ratio[0] / (1.f / ratio[0] + 1.f / ratio[1]))));
                w = std::max(min_w, width - second);
            }
            const int rest = width - w;
            const float h = std::min(frame_h, std::round(std::min(w / ratio[0], rest / ratio[1]))) / frame_h;
            put(0, 0, 0, 0, w, h, Left | Top | Bottom);
            put(1, 1, 0, 0, rest, h, Right | Top | Bottom);
        }
    } else if (!force && count == 3) {
        if (type(ratio[0]) == 'n') {
            const float h2 = std::min(frame_h * .5f, std::round(ratio[1] * width / (ratio[2] + ratio[1])));
            const float h1 = frame_h - h2;
            const int w = static_cast<int>(std::max(static_cast<float>(min_w),
                std::min(width * .5f, std::round(std::min(h2 * ratio[2], h1 * ratio[1])))));
            const int lead = static_cast<int>(std::round(std::min(frame_h * ratio[0] + pad_w,
                static_cast<float>(width - w))));
            put(0, 0, 0, 1, lead, 1, Left | Top | Bottom);
            put(1, 1, 0, 0, w, h1 / frame_h, Right | Top);
            put(1, 1, 1, 1, w, h2 / frame_h, Right | Bottom);
        } else {
            const int w = width / 2;
            const float top = std::round(std::min(width / ratio[0], frame_h * .66f)) / frame_h;
            const float room = frame_h - top;
            const float row = std::round(std::min(w / ratio[1], w / ratio[2]));
            const float h = std::max(min_h, use == AlbumUse::Review
                ? std::min(room, row / frame_h) : std::min(room, row) / frame_h);
            put(0, 1, 0, 0, width, top, Left | Right | Top);
            put(0, 0, 1, 1, w, h, Left | Bottom);
            put(1, 1, 1, 1, w, h, Right | Bottom);
        }
    } else if (!force && count == 4) {
        if (type(ratio[0]) == 'w') {
            const float top = std::round(std::min(width / ratio[0], frame_h * .66f)) / frame_h;
            const float h = std::round(width / (ratio[1] + ratio[2] + ratio[3]));
            int w0 = static_cast<int>(std::max(static_cast<float>(min_w), std::min(width * .4f, h * ratio[1])));
            int w2 = static_cast<int>(std::max(std::max(static_cast<float>(min_w), width * .33f), h * ratio[3]));
            int w1 = width - w0 - w2;
            if (w1 < dp(58)) {
                const int delta = dp(58) - w1;
                w0 -= delta / 2;
                w2 -= delta - delta / 2;
                w1 += delta;
            }
            const float room = frame_h - top;
            const float row = std::max(min_h, std::min(room, h) / frame_h);
            put(0, 2, 0, 0, width, top, Left | Right | Top);
            put(0, 0, 1, 1, w0, row, Left | Bottom);
            put(1, 1, 1, 1, w1, row, Bottom);
            put(2, 2, 1, 1, w2, row, Right | Bottom);
        } else {
            const int w = std::max(min_w, static_cast<int>(std::round(frame_h /
                (1.f / ratio[1] + 1.f / ratio[2] + 1.f / ratio[3]))));
            const float h0 = std::min(.33f, std::max(static_cast<float>(dp(120)), w / ratio[1]) / frame_h);
            const float h1 = std::min(.33f, std::max(static_cast<float>(dp(120)), w / ratio[2]) / frame_h);
            const float h2 = 1 - h0 - h1;
            const int lead = static_cast<int>(std::round(std::min(frame_h * ratio[0] + pad_w,
                static_cast<float>(width - w))));
            const float ph = use == AlbumUse::Review ? h0 + h1 + h2 : 1.f;
            put(0, 0, 0, 2, lead, ph, Left | Top | Bottom);
            put(1, 1, 0, 0, w, h0, Right | Top);
            put(1, 1, 1, 1, w, h1, Right);
            put(1, 1, 2, 2, w, h2, Right | Bottom);
        }
    } else {
        for (auto& r : ratio)
            r = std::clamp(average > 1.1f ? std::max(1.f, r) : std::min(1.f, r), .66667f, 1.7f);
        const auto rows = choose_rows(ratio, width, min_w, average);
        int at = 0;
        for (std::size_t y = 0; y < rows.size() && rows[y]; ++y) {
            const int n = rows[y];
            float sum = 0;
            for (int x = 0; x < n; ++x) sum += ratio[at + x];
            const float h = width / sum;
            int remain = width;
            for (int x = 0; x < n; ++x) {
                const int w = static_cast<int>(ratio[at++] * h);
                remain -= w;
                const int edges = (y == 0 ? Top : 0) |
                    (y + 1 == rows.size() || rows[y + 1] == 0 ? Bottom : 0) |
                    (x == 0 ? Left : 0) | (x + 1 == n ? Right : 0);
                put(x, x, static_cast<int>(y), static_cast<int>(y), w, std::max(min_h, h / frame_h), edges);
            }
            auto& dest = pos[left_fix ? pos.size() - n : pos.size() - 1];
            dest.w += remain;
            dest.span += remain;
        }
    }

    return pos;
}

inline std::vector<Pos> calc_pos(const std::vector<float>& ratio, const View& view) {
    const int width = view.share ? 750 : 800;
    auto pos = calc_shape(ratio, width, view.short_px, view.density, view.out, AlbumUse::Chat);
    if (pos.empty()) return pos;

    const int lead = pos.front().w;
    if (pos.front().end_y > pos.front().y) {
        // ChatMessageCell's row spans put the lower siblings back beside the lead photo.
        if (view.out) pos.front().span = width - pos[1].w;
        else pos[1].span = width - lead;
        for (std::size_t i = 2; i < pos.size(); ++i) {
            auto& tile = pos[i];
            tile.min_x = 0;
            tile.span = width;
            if (!view.out) tile.inset = lead;
        }
    }

    int max_x = 0;
    for (const auto& tile : pos) max_x = std::max(max_x, tile.max_x);
    const int extra = 1000 - width;
    for (auto& tile : pos) {
        const bool edge = tile.edge & (view.out ? Right : Left);
        if (view.out ? tile.min_x == 0 : tile.max_x == max_x || (tile.edge & Right)) tile.span += extra;
        if (!view.out && view.avatar) {
            if (edge) {
                if (tile.span != 1000) tile.span += 108;
                tile.w += 108;
            } else if (tile.edge & Right) {
                if (tile.span != 1000) tile.span -= 108;
                else if (tile.inset != 0) tile.inset += 108;
            }
        }
    }
    return pos;
}

inline Grid place_tiles(const std::vector<float>& ratio, const View& view) {
    const auto pos = calc_pos(ratio, view);
    if (pos.empty()) return {};
    std::array<int, 4> track{}, row_w{}, spans{}, track_y{};
    const float max_h = std::max(view.parent, view.long_px) * .5f;
    for (const auto& tile : pos) {
        spans[tile.y] += view.px(tile.span);
        row_w[tile.y] += view.px(tile.w) + view.px(tile.inset);
        if (tile.y == tile.end_y)
            track[tile.y] = std::max(1, static_cast<int>(std::ceil(max_h * tile.h)));
    }
    // ChatMessageCell measures a non-final track before extending its photo into the seams.
    const int stride = view.dp(14) - view.dp(3) - view.dp(4);
    for (std::size_t y = 1; y < track.size(); ++y)
        track_y[y] = track_y[y - 1] + track[y - 1] + stride;

    std::array<int, 4> left{};
    if (view.out) for (std::size_t y = 0; y < spans.size(); ++y) left[y] = view.parent - spans[y];

    Grid grid;
    grid.tiles.reserve(pos.size());
    int lo = std::numeric_limits<int>::max(), hi = std::numeric_limits<int>::min();
    for (const auto& tile : pos) {
        const bool l = tile.edge & Left, r = tile.edge & Right;
        const bool t = tile.edge & Top, b = tile.edge & Bottom;
        const bool edge = view.out ? r : l;
        const bool avatar = !view.out && view.avatar && edge;
        int base_w = view.px(tile.w);
        if (tile.y != 0 && (view.out ? l : r)) base_w += row_w[0] - row_w[tile.y];
        base_w -= view.dp(9) + (avatar ? view.dp(48) : 0);
        const int edge_pad = l ? (r ? 8 : 9) : (r ? 10 : 11);
        const int w = std::max(1, base_w - view.dp(edge_pad) + (edge ? 0 : view.dp(10)) +
            (l ? 0 : view.dp(4)) + (r ? 0 : view.dp(4)));

        int h = track[tile.y];
        if (tile.y != tile.end_y) {
            h += std::lround(7 * view.density) * (tile.end_y - tile.y);
            for (int y = tile.y + 1; y <= tile.end_y; ++y) h += track[y];
        }
        h += (t ? 0 : view.dp(4)) + (b ? 0 : view.dp(1));
        const int span = view.px(tile.span);
        int x = view.out ? span - base_w - view.dp(3) :
            view.dp(15) + (avatar ? view.dp(48) : 0) - (edge ? 0 : view.dp(10));
        x += left[tile.y] + view.px(tile.inset) - view.dp(2) - (l ? 0 : view.dp(2));
        left[tile.y] += span;
        const int y = track_y[tile.y] - (t ? 0 : view.dp(4));
        lo = std::min(lo, x);
        hi = std::max(hi, x + w);
        grid.h = std::max(grid.h, y + h);
        grid.tiles.push_back({x, y, w, h, tile.edge});
    }
    grid.w = hi - lo;
    for (auto& tile : grid.tiles) tile.x -= lo;
    return grid;
}

struct RevView {
    int parent, screen_w, screen_h;
    float density;
    int radius = 17;
};

struct Frame {
    float x, y, w, h;
};

struct NormRect {
    float l, t, r, b;
};

struct RevTile {
    NormRect rect;
    int edge;
    std::array<int, 4> rad;
};

struct RevGrid {
    float w = 0, h = 0;
    std::vector<RevTile> tiles;
};

struct RevBox {
    Frame face, inner;
    float height;
    int half_gap;
};

inline RevGrid review_grid(const std::vector<float>& ratios, const RevView& view) {
    if (view.parent <= 0 || view.screen_w <= 0 || view.screen_h <= 0 ||
        !(view.density > 0 && std::isfinite(view.density))) return {};
    const auto rad = [&](int edge) {
        const int inner = ceil_dp(2, view.density);
        const int outer = ceil_dp(view.radius - 1, view.density);
        const auto at = [&](int sides) { return (edge & sides) == sides ? outer : inner; };
        return std::array<int, 4>{at(Top | Left), at(Top | Right),
            at(Bottom | Right), at(Bottom | Left)};
    };
    if (ratios.size() == 1) {
        constexpr int edge = Left | Right | Top | Bottom;
        const float width = view.parent;
        const float max_h = std::max(view.screen_w, view.screen_h) * .5f;
        const float h = (width * .8f) / fit_ratio(ratios.front()) / max_h;
        RevGrid grid{.8f, h, {}};
        grid.tiles.push_back({{0, 0, 1, 1}, edge, rad(edge)});
        return grid;
    }

    constexpr int span = 1000;
    const auto pos = calc_shape(ratios, span, view.parent, view.density, false, AlbumUse::Review);
    if (pos.empty()) return {};

    std::array<int, 4> row_w{};
    std::array<float, 4> col_h{};
    for (const auto& tile : pos) {
        for (int y = tile.y; y <= tile.end_y; ++y) row_w[y] += tile.w;
        for (int x = tile.min_x; x <= tile.max_x; ++x) col_h[x] += tile.h;
    }
    const int width = *std::max_element(row_w.begin(), row_w.end());
    const float height = *std::max_element(col_h.begin(), col_h.end());
    RevGrid grid{width / static_cast<float>(span), height, {}};
    grid.tiles.reserve(pos.size());
    for (const auto& tile : pos) {
        row_w.fill(0);
        col_h.fill(0);
        for (const auto& other : pos) {
            if (other.max_x < tile.min_x) {
                for (int y = std::max(tile.y, other.y); y <= std::min(tile.end_y, other.end_y); ++y)
                    row_w[y] += other.w;
            }
            if (other.end_y < tile.y) {
                for (int x = other.min_x; x <= other.max_x; ++x) col_h[x] += other.h;
            }
        }
        const float left = *std::max_element(row_w.begin(), row_w.end()) / static_cast<float>(width);
        const float top = *std::max_element(col_h.begin(), col_h.end()) / height;
        const NormRect rect{left, top, left + tile.w / static_cast<float>(width), top + tile.h / height};
        grid.tiles.push_back({rect, tile.edge, rad(tile.edge)});
    }
    return grid;
}

inline RevBox review_box(const RevView& view, float group_w, float group_h) {
    const float scale = view.screen_w > view.screen_h ? .45f : .8f;
    const int pad = ceil_dp(4, view.density);
    const float width = std::max(static_cast<float>(pad), group_w * view.parent * scale);
    const float height = group_h * std::max(view.screen_w, view.screen_h) * .5f * scale;
    const float left = (view.parent - width) * .5f;
    const float right = (view.parent + width) * .5f;
    const float bottom = std::max(static_cast<float>(pad * 2), height);
    // The background drawable rounds its bounds independently of the image receivers.
    const float face_x = std::trunc(left);
    const Frame face{face_x, 0, std::trunc(right) - face_x, std::trunc(bottom)};
    const Frame inner{left + pad, static_cast<float>(pad), right - pad - (left + pad), bottom - pad * 2};
    return {face, inner, height, ceil_dp(2, view.density) / 2};
}

inline Frame review_tile(const RevBox& box, const NormRect& norm, int edge) {
    const float l = edge & Left ? 0.f : static_cast<float>(box.half_gap);
    const float r = edge & Right ? 0.f : static_cast<float>(box.half_gap);
    const float t = edge & Top ? 0.f : static_cast<float>(box.half_gap);
    const float b = edge & Bottom ? 0.f : static_cast<float>(box.half_gap);
    return {box.inner.x + norm.l * box.inner.w + l, box.inner.y + norm.t * box.inner.h + t,
        (norm.r - norm.l) * box.inner.w - l - r, (norm.b - norm.t) * box.inner.h - t - b};
}

} // namespace m3::album
