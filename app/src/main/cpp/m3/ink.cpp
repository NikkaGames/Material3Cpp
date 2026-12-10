#include <m3/ink.hpp>

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <utility>

namespace m3 {
namespace {

using Byte = std::uint8_t;
using Pixel = std::array<Byte, 4>;
using InkStyle = std::pair<InkTool, Pixel>;
constexpr int tile_px = 96;

struct InkPx { Pixel color; Byte blur; };

Byte blur_alpha(InkPx px) {
    // The blur is drawn first, so use coverage relative to the unpainted frame.
    const int rest = 255 - px.color[3];
    return rest ? Byte((255 * px.blur + rest / 2) / rest) : Byte{0};
}

struct Bounds {
    int x0 = 0, y0 = 0, x1 = 0, y1 = 0;
    bool empty() const { return x0 >= x1 || y0 >= y1; }

    void add(Bounds box) {
        if (box.empty()) return;
        if (empty()) { *this = box; return; }
        x0 = std::min(x0, box.x0);
        y0 = std::min(y0, box.y0);
        x1 = std::max(x1, box.x1);
        y1 = std::max(y1, box.y1);
    }
};

Vec2 operator+(Vec2 a, Vec2 b) { return {a.x + b.x, a.y + b.y}; }
Vec2 operator-(Vec2 a, Vec2 b) { return {a.x - b.x, a.y - b.y}; }
Vec2 operator*(Vec2 v, float k) { return {v.x * k, v.y * k}; }
float dot(Vec2 a, Vec2 b) { return a.x * b.x + a.y * b.y; }
float cross(Vec2 a, Vec2 b) { return a.x * b.y - a.y * b.x; }
float norm(Vec2 v) { return std::sqrt(dot(v, v)); }
Vec2 axis(float angle) { return {std::cos(angle), std::sin(angle)}; }
Vec2 side(Vec2 v) { return {-v.y, v.x}; }

struct Triangle {
    struct Edge {
        Vec2 from, dir;
        float inv;
        Edge(Vec2 a, Vec2 b) : from(a), dir(b - a), inv(1 / std::max(dot(dir, dir), 1.e-12f)) {}
    };
    std::array<Edge, 3> edges;
    float wind;

    Triangle(Vec2 a, Vec2 b, Vec2 c)
        : edges{{{a, b}, {b, c}, {c, a}}}, wind(cross(b - a, c - a) < 0 ? -1.f : 1.f) {}

    float dist(Vec2 point) const {
        float near = std::numeric_limits<float>::infinity();
        bool inside = true;
        for (const auto& edge : edges) {
            const auto delta = point - edge.from;
            const auto t = std::clamp(dot(delta, edge.dir) * edge.inv, 0.f, 1.f);
            const auto gap = delta - edge.dir * t;
            near = std::min(near, dot(gap, gap));
            inside &= cross(edge.dir, delta) * wind >= 0;
        }
        return std::sqrt(near) * (inside ? -1.f : 1.f);
    }
};

float round_box(Vec2 point, Vec2 radius, float round) {
    const Vec2 q{std::abs(point.x) - radius.x + round, std::abs(point.y) - radius.y + round};
    return std::min(std::max(q.x, q.y), 0.f) + norm({std::max(q.x, 0.f), std::max(q.y, 0.f)}) - round;
}

float star_dist(Vec2 point, const std::array<Vec2, 5>& axes, float radius) {
    // Fold the star into a single sector so only the two nearest edges are needed.
    auto main = axes.front();
    float x = dot(main, point);
    for (std::size_t i = 1; i < axes.size(); ++i) {
        const auto next = dot(axes[i], point);
        if (next > x) { x = next; main = axes[i]; }
    }
    const Vec2 tip{radius * .809016994f, radius * .587785252f};
    constexpr Vec2 edge{.540302306f, .841470985f};
    const auto delta = Vec2{x, std::abs(cross(main, point))} - tip;
    const auto along = std::clamp(-dot(delta, edge), 0.f, tip.y / edge.y);
    const auto gap = delta + edge * along;
    return norm(gap) * (gap.x < 0 ? -1.f : 1.f);
}

void check_stop(const std::function<bool()>& stop) {
    if (stop && stop()) throw std::runtime_error("media_cancelled");
}

Byte byte(float n) { return static_cast<Byte>(std::lround(std::clamp(n, 0.f, 1.f) * 255)); }
int scale(int n, int alpha) { return (n * alpha + 127) / 255; }

Pixel over(Pixel dst, Pixel src) {
    const int keep = 255 - src[3];
    for (int c = 0; c < 4; ++c) dst[c] = Byte(std::min(255, src[c] + scale(dst[c], keep)));
    return dst;
}

Pixel premul(Color color) {
    const auto a = byte(color.a);
    return {Byte(scale(byte(color.r), a)), Byte(scale(byte(color.g), a)),
            Byte(scale(byte(color.b), a)), a};
}

Pixel straight(Pixel pixel) {
    const int a = pixel[3];
    if (a) for (int c = 0; c < 3; ++c) pixel[c] = Byte(std::min(255, (pixel[c] * 255 + a / 2) / a));
    return pixel;
}

Pixel with_mask(Pixel pixel, Byte mask) {
    for (auto& value : pixel) value = Byte(scale(value, mask));
    return pixel;
}

std::array<float, 4> sample_rgba(const ImageBitmap& image, double u, double v, float alpha) {
    const int w = image.width(), h = image.height();
    const auto x = std::clamp(u * w - .5, 0., double(w - 1));
    const auto y = std::clamp(v * h - .5, 0., double(h - 1));
    const int x0 = int(x), x1 = std::min(w - 1, x0 + 1), y0 = int(y), y1 = std::min(h - 1, y0 + 1);
    const float fx = x - x0, fy = y - y0;
    const auto* data = image.pixels().data();
    const auto* top = data + std::size_t(y0) * w * 4;
    const auto* bot = data + std::size_t(y1) * w * 4;
    const std::array<const Byte*, 4> src{top + 4 * x0, top + 4 * x1, bot + 4 * x0, bot + 4 * x1};
    const std::array<float, 4> part{(1 - fx) * (1 - fy), fx * (1 - fy), (1 - fx) * fy, fx * fy};
    std::array<float, 4> rgba{};
    // Filter premultiplied colors to keep transparent texels from tinting edges.
    for (std::size_t i = 0; i < src.size(); ++i) {
        const auto a = part[i] * alpha * src[i][3] / 255;
        for (int c = 0; c < 3; ++c) rgba[c] += a * src[i][c] / 255;
        rgba[3] += a;
    }
    return rgba;
}

// Separable boxes approximate a soft blur without a per-pixel kernel scan.
void box_blur(const std::vector<Pixel>& src, std::vector<Pixel>& dst,
              int lines, int len, int stride, int step, int radius, const std::function<bool()>& stop) {
    for (int line = 0; line < lines; ++line) {
        if (stop && stop()) throw std::runtime_error("media_cancelled");
        const auto offset = line * stride;
        std::array<int, 4> sum{};
        const auto at = [&](int i) -> const Pixel& { return src[offset + std::clamp(i, 0, len - 1) * step]; };
        for (int i = -radius; i <= radius; ++i)
            for (int c = 0; c < 4; ++c) sum[c] += at(i)[c];
        for (int i = 0; i < len; ++i) {
            auto& pixel = dst[offset + i * step];
            for (int c = 0; c < 4; ++c) {
                pixel[c] = Byte((sum[c] + radius) / (radius * 2 + 1));
                sum[c] += at(i + radius + 1)[c] - at(i - radius)[c];
            }
        }
    }
}

} // namespace

struct InkRaster::Impl {
    ImageBitmap photo;
    int w = 0, h = 0, cols = 0;
    struct Tile { bool dirty = false; ImageBitmap image; };
    std::vector<Tile> tiles;
    std::vector<Pixel> ink, blurred;
    std::vector<Byte> mask, vid_blur;
    Bounds stroke, painted, blur_dirt;
    std::optional<InkStyle> live;
    ImageBitmap blur_img;
    std::size_t blur_count = 0, blur_show = 0;

    Impl(ImageBitmap photo, int limit, bool video) : photo(std::move(photo)) {
        if (this->photo.empty() || this->photo.gpu_tex() || limit <= 0)
            throw std::invalid_argument("ink requires CPU photo pixels");
        const auto side = std::max(this->photo.width(), this->photo.height());
        const double ratio = std::min(1., double(limit) / side);
        w = std::max(1, int(std::lround(this->photo.width() * ratio)));
        h = std::max(1, int(std::lround(this->photo.height() * ratio)));
        cols = (w + tile_px - 1) / tile_px;
        tiles.resize(std::size_t(cols) * ((h + tile_px - 1) / tile_px));
        ink.resize(std::size_t(w) * h);
        mask.resize(ink.size());
        if (video) vid_blur.resize(ink.size());
    }

    void invalidate(Bounds rect) {
        if (rect.empty()) return;
        if (!vid_blur.empty()) blur_dirt.add(rect);
        for (int y = rect.y0 / tile_px; y <= (rect.y1 - 1) / tile_px; ++y)
            for (int x = rect.x0 / tile_px; x <= (rect.x1 - 1) / tile_px; ++x)
                tiles[y * cols + x].dirty = true;
    }

    void clear_mask() {
        if (stroke.empty()) return;
        for (int y = stroke.y0; y < stroke.y1; ++y)
            std::fill(mask.begin() + y * w + stroke.x0, mask.begin() + y * w + stroke.x1, Byte{0});
        invalidate(stroke);
        stroke = {};
    }

    void blur(const std::function<bool()>& stop) {
        if (!blurred.empty()) return;
        std::vector<Pixel> work(ink.size());
        const auto src_w = photo.width(), src_h = photo.height();
        const auto& pixels = photo.pixels();
        for (int y = 0; y < h; ++y) {
            if (stop && stop()) throw std::runtime_error("media_cancelled");
            for (int x = 0; x < w; ++x) {
                const auto i = (std::size_t(y * src_h / h) * src_w + x * src_w / w) * 4;
                const auto a = pixels[i + 3];
                work[y * w + x] = {Byte(scale(pixels[i], a)), Byte(scale(pixels[i + 1], a)),
                                   Byte(scale(pixels[i + 2], a)), a};
            }
        }
        const int radius = std::max(1, std::min(w, h) / 45);
        std::vector<Pixel> tmp(ink.size());
        for (int i = 0; i < 3; ++i) {
            box_blur(work, tmp, h, w, w, 1, radius, stop);
            box_blur(tmp, work, w, h, 1, w, radius, stop);
        }
        blurred = std::move(work);
    }

    void dab(Vec2 start, Vec2 end, float rx, float ry, bool neon) {
        const Bounds rect{std::max(0, int(std::floor(std::min(start.x, end.x) - rx - 1))),
                          std::max(0, int(std::floor(std::min(start.y, end.y) - ry - 1))),
                          std::min(w, int(std::ceil(std::max(start.x, end.x) + rx + 1))),
                          std::min(h, int(std::ceil(std::max(start.y, end.y) + ry + 1)))};
        const Vec2 delta{(end.x - start.x) / rx, (end.y - start.y) / ry};
        const float len = delta.x * delta.x + delta.y * delta.y;
        const float aa = std::min(rx, ry);
        const float far = (1 + .5f / aa) * (1 + .5f / aa);
        for (int y = rect.y0; y < rect.y1; ++y) for (int x = rect.x0; x < rect.x1; ++x) {
            const Vec2 d{(x + .5f - start.x) / rx, (y + .5f - start.y) / ry};
            const float t = len > 0 ? std::clamp((d.x * delta.x + d.y * delta.y) / len, 0.f, 1.f) : 0.f;
            const float dx = d.x - t * delta.x, dy = d.y - t * delta.y;
            const float dist2 = dx * dx + dy * dy;
            if (dist2 >= far) continue;
            const float cover = 1 - std::sqrt(dist2);
            const auto amount = byte(neon ? cover : cover * aa + .5f);
            auto& value = mask[y * w + x];
            value = std::max(value, amount);
        }
        stroke.add(rect);
        invalidate(rect);
    }

    void segment(const InkPath& path, Vec2 start, Vec2 end) {
        const float radius = std::max(.5f, path.width * std::min(w, h) * .5f);
        const bool marker = path.tool == InkTool::Marker;
        const bool neon = path.tool == InkTool::Neon;
        const float rx = radius * (marker || neon ? 1.45f : 1.f);
        const float ry = radius * (marker ? .64f : neon ? 1.45f : 1.f);
        const Vec2 from{start.x * w, start.y * h}, delta{(end.x - start.x) * w, (end.y - start.y) * h};
        // Short, collinear spans avoid scanning a large empty diagonal bounding box.
        const int count = std::max(1, int(std::ceil(std::hypot(delta.x, delta.y) / std::max(12.f, 3 * radius))));
        auto last = from;
        for (int i = 1; i <= count; ++i) {
            const float t = float(i) / count;
            const Vec2 next{from.x + delta.x * t, from.y + delta.y * t};
            dab(last, next, rx, ry, neon);
            last = next;
        }
    }

    void arrow(const InkPath& path) {
        if (path.points.size() < 2) return;
        const auto end = path.points.back();
        const float len = std::max(9.f, path.width * std::min(w, h) * 3.f);
        auto prior = path.points.rbegin() + 1;
        Vec2 delta{};
        float length = 0;
        for (; prior != path.points.rend(); ++prior) {
            delta = {(end.x - prior->x) * w, (end.y - prior->y) * h};
            length = std::hypot(delta.x, delta.y);
            if (length >= len * .6f) break;
        }
        if (length < 2) return;
        const float dx = len * delta.x / length, dy = len * delta.y / length;
        for (const float side : {-1.f, 1.f}) {
            const Vec2 wing{end.x - (.82f * dx + side * .57f * dy) / w,
                            end.y - (.82f * dy - side * .57f * dx) / h};
            segment(path, wing, end);
        }
    }

    Vec2 pixel(Vec2 point) const { return {point.x * w, point.y * h}; }

    Bounds bounds(Vec2 low, Vec2 high, float pad) const {
        return {int(std::clamp(std::floor(low.x - pad), 0.f, float(w))),
                int(std::clamp(std::floor(low.y - pad), 0.f, float(h))),
                int(std::clamp(std::ceil(high.x + pad), 0.f, float(w))),
                int(std::clamp(std::ceil(high.y + pad), 0.f, float(h)))};
    }

    template <class Dist>
    void contour(Bounds rect, float width, bool fill, const std::function<bool()>& stop, Dist dist) {
        if (rect.empty()) return;
        stroke.add(rect);
        invalidate(rect);
        for (int y = rect.y0; y < rect.y1; ++y) {
            check_stop(stop);
            auto* row = mask.data() + std::size_t(y) * w;
            for (int x = rect.x0; x < rect.x1;) {
                const auto d = dist(Vec2{x + .5f, y + .5f});
                const auto cover = width + .5f - (fill ? d : std::abs(d));
                // The distance can change by at most one per pixel. Skip spans that cannot cross the edge.
                if (cover <= 0) {
                    x += std::max(1, int(std::min(-cover, float(rect.x1 - x))));
                } else if (cover >= 1) {
                    const auto count = 1 + int(std::min(cover - 1, float(rect.x1 - x - 1)));
                    std::fill_n(row + x, count, Byte{255});
                    x += count;
                } else {
                    row[x] = std::max(row[x], byte(cover));
                    ++x;
                }
            }
        }
    }

    void fig_arrow(const InkGeom& geom, float width, const std::function<bool()>& stop) {
        const auto tip = pixel(geom.center), joint = pixel(geom.joint), tail = pixel(geom.tail);
        const auto bend = tip - joint, span = tip - tail;
        const auto edge = norm(bend), len = edge > 0 ? edge : norm(span);
        const auto head = std::max(0.f, geom.head * std::min(w, h));
        const auto curve = [&](float t) {
            const auto u = 1 - t;
            return tip * (u * u) + joint * (2 * u * t) + tail * (t * t);
        };
        // Start the rounded shaft under the arrowhead so its cap leaves the point sharp.
        const auto start = head <= 0 || len <= 0 ? 0.f : edge > 0
            ? std::min(.25f, head / (4 * edge)) : std::min(.5f, std::sqrt(head / (2 * len)));
        const auto err = norm(tip - joint * 2 + tail);
        const auto length = edge + norm(tail - joint);
        const auto steps = std::max(1, int(std::ceil(std::max(std::sqrt(err), length / std::max(12.f, 3 * width)))));
        auto last = curve(start);
        for (int i = 1; i <= steps; ++i) {
            check_stop(stop);
            const auto next = curve(start + (1 - start) * i / steps);
            dab(last, next, width, width, false);
            last = next;
        }
        if (head <= 0 || len <= 0) return;
        const auto along = (edge > 0 ? bend : span) * (1 / len);
        const auto base = tip - along * head;
        const auto wing = side(along) * (head * .577350269f);
        const auto a = base + wing, b = base - wing;
        const Triangle tri{tip, a, b};
        const auto rect = bounds({std::min({tip.x, a.x, b.x}), std::min({tip.y, a.y, b.y})},
                                 {std::max({tip.x, a.x, b.x}), std::max({tip.y, a.y, b.y})}, 1);
        contour(rect, 0, true, stop, [&](Vec2 p) { return tri.dist(p); });
    }

    void figure(const InkGeom& geom, float size, const std::function<bool()>& stop) {
        const auto short_px = std::min(w, h);
        const auto width = std::max(.5f, size * short_px * .5f);
        if (geom.kind == InkFig::Arrow) {
            fig_arrow(geom, width, stop);
            return;
        }
        const auto center = pixel(geom.center);
        const auto radius = pixel({std::abs(geom.radius.x), std::abs(geom.radius.y)});
        const auto short_r = std::min(radius.x, radius.y);
        if (geom.kind == InkFig::Circle || geom.kind == InkFig::Star) {
            const Vec2 extent{short_r, short_r};
            const auto rect = bounds(center - extent, center + extent, width + 1);
            if (geom.kind == InkFig::Circle) {
                contour(rect, width, geom.fill, stop, [&](Vec2 p) { return norm(p - center) - short_r; });
            } else {
                constexpr float pi = 3.141592654f;
                std::array<Vec2, 5> axes;
                for (std::size_t i = 0; i < axes.size(); ++i) axes[i] = axis(geom.angle + pi * (.4f * i - .3f));
                contour(rect, width, geom.fill, stop, [&](Vec2 p) { return star_dist(p - center, axes, short_r); });
            }
            return;
        }
        const auto dir = axis(geom.angle);
        const Vec2 extent{std::abs(dir.x) * radius.x + std::abs(dir.y) * radius.y,
                          std::abs(dir.y) * radius.x + std::abs(dir.x) * radius.y};
        const auto round = std::clamp(geom.round * short_px, 0.f, short_r);
        const auto box = [&](Vec2 p) {
            const auto delta = p - center;
            return round_box({dot(dir, delta), cross(dir, delta)}, radius, round);
        };
        const auto tail = pixel(geom.tail), delta = tail - center;
        const auto len = norm(delta);
        const auto low = center - extent, high = center + extent;
        if (geom.kind == InkFig::Rect || len <= 0 || short_r <= 0) {
            contour(bounds(low, high, width + 1), width, geom.fill, stop, box);
            return;
        }
        const auto wing = side(delta) * (short_r / (2 * len));
        const Triangle tri{center + wing, center - wing, tail};
        const auto blend = round * .5f;
        const auto rect = bounds({std::min(low.x, tail.x), std::min(low.y, tail.y)},
                                 {std::max(high.x, tail.x), std::max(high.y, tail.y)}, width + blend / 6 + 1);
        contour(rect, width, geom.fill, stop, [&](Vec2 p) {
            const auto body = box(p), tip = tri.dist(p);
            if (blend <= 0) return std::min(body, tip);
            const auto soft = std::max(0.f, 1 - std::abs(body - tip) / blend);
            return std::min(body, tip) - soft * soft * soft * (blend / 6);
        });
    }

    InkPx sample(std::size_t i, const std::optional<InkStyle>& active) const {
        const bool video = !vid_blur.empty();
        const InkPx dst{ink[i], video ? vid_blur[i] : Byte{0}};
        const auto cover = mask[i];
        if (!active || !cover) return dst;
        const auto& [tool, color] = *active;
        const auto keep = Byte(255 - cover);
        if (tool == InkTool::Eraser)
            return {with_mask(dst.color, keep), Byte(scale(dst.blur, keep))};
        if (tool == InkTool::Blur) {
            if (!video) return {over(dst.color, with_mask(blurred[i], cover)), 0};
            // A blur stroke lays down the blurred frame as an opaque source with stroke coverage.
            return {with_mask(dst.color, keep), Byte(cover + scale(dst.blur, keep))};
        }
        auto src = with_mask(color, cover);
        if (tool == InkTool::Neon) {
            const int glow = std::min(255, int(cover) * 2);
            const auto core = Byte(scale(std::max(0, (int(cover) - 155) * 255 / 100), color[3]));
            const Pixel light{core, core, core, core};
            src = over(with_mask(color, Byte(scale(glow, glow))), light);
        }
        return {over(dst.color, src), Byte(scale(dst.blur, 255 - src[3]))};
    }

    static InkTool mode(const InkPath& path) { return path.shape ? InkTool::Pen : path.tool; }

    static InkStyle style(const InkPath& path) {
        const auto tool = mode(path);
        return {tool, premul(path.color.opacity(tool == InkTool::Marker ? .45f : 1.f))};
    }

    void set_live(const InkPath* path) {
        const auto next = path && !stroke.empty() ? std::make_optional(style(*path)) : std::nullopt;
        if (next == live) return;
        live = next;
        invalidate(stroke);
    }

    ImageBitmap live_blur() {
        if (vid_blur.empty()) return {};
        if (blur_dirt.empty()) return blur_img;
        if (!blur_count && (!live || live->first != InkTool::Blur)) {
            blur_img = {};
            blur_show = 0;
            blur_dirt = {};
            return {};
        }
        const auto rect = blur_dirt;
        const auto* prior = blur_img.empty() ? nullptr : &blur_img.pixels();
        std::vector<Byte> rgba;
        auto count = blur_show;
        for (int y = rect.y0; y < rect.y1; ++y) for (int x = rect.x0; x < rect.x1; ++x) {
            const auto i = std::size_t(y) * w + x;
            const auto alpha = blur_alpha(sample(i, live));
            const auto before = prior ? (*prior)[i * 4 + 3] : 0;
            if (alpha == before) continue;
            if (rgba.empty()) rgba = prior ? *prior : std::vector<Byte>(ink.size() * 4);
            rgba[i * 4 + 3] = alpha;
            count += alpha && !before;
            count -= before && !alpha;
        }
        if (!count) blur_img = {};
        else if (!rgba.empty()) blur_img = blur_img.empty() ? ImageBitmap(w, h, std::move(rgba)) :
                                                             blur_img.updated(std::move(rgba));
        blur_show = count;
        blur_dirt = {};
        return blur_img;
    }

    ImageBitmap tile(int col, int row, int width, int height) {
        auto& tile = tiles[row * cols + col];
        if (!tile.dirty) return tile.image;
        std::vector<Byte> rgba(std::size_t(width) * height * 4);
        auto out = rgba.begin();
        bool visible = false;
        for (int y = 0; y < height; ++y) for (int x = 0; x < width; ++x) {
            const auto i = (row * tile_px + y) * w + col * tile_px + x;
            const auto px = straight(sample(i, live).color);
            visible |= px[3] != 0;
            out = std::copy(px.begin(), px.end(), out);
        }
        if (!visible) tile.image = {};
        else tile.image = tile.image.empty() ? ImageBitmap(width, height, std::move(rgba))
                                              : tile.image.updated(std::move(rgba));
        tile.dirty = false;
        return tile.image;
    }
};

InkRaster::InkRaster(ImageBitmap photo, int limit, bool video)
    : impl(std::make_unique<Impl>(std::move(photo), limit, video)) {}
InkRaster::~InkRaster() = default;

void InkRaster::reset() {
    const auto area = impl->painted;
    for (int y = area.y0; y < area.y1; ++y) {
        const auto from = std::size_t(y) * impl->w + area.x0;
        const auto count = area.x1 - area.x0;
        std::fill_n(impl->ink.begin() + from, count, Pixel{});
        if (!impl->vid_blur.empty()) std::fill_n(impl->vid_blur.begin() + from, count, Byte{0});
    }
    impl->blur_count = 0;
    impl->invalidate(area);
    impl->painted = {};
    impl->clear_mask();
}

void InkRaster::update(const InkPath& path, std::size_t first, const std::function<bool()>& stop) {
    if (path.shape) {
        if (first) return;
        check_stop(stop);
        impl->clear_mask();
        impl->figure(*path.shape, path.width, stop);
        return;
    }
    if (first >= path.points.size()) return;
    if (stop && stop()) throw std::runtime_error("media_cancelled");
    if (path.tool == InkTool::Blur && impl->vid_blur.empty()) impl->blur(stop);
    if (!first) impl->segment(path, path.points.front(), path.points.front());
    for (auto i = std::max(std::size_t(1), first); i < path.points.size(); ++i) {
        if (stop && stop()) throw std::runtime_error("media_cancelled");
        impl->segment(path, path.points[i - 1], path.points[i]);
    }
}

void InkRaster::commit(const InkPath& path) {
    const std::optional<InkStyle> style = Impl::style(path);
    if (style->first == InkTool::Arrow) impl->arrow(path);
    const auto rect = impl->stroke;
    const bool video = !impl->vid_blur.empty();
    for (int y = rect.y0; y < rect.y1; ++y) for (int x = rect.x0; x < rect.x1; ++x) {
        const auto i = y * impl->w + x;
        const auto next = impl->sample(i, style);
        impl->ink[i] = next.color;
        if (video) {
            auto& blur = impl->vid_blur[i];
            impl->blur_count += next.blur && !blur;
            impl->blur_count -= blur && !next.blur;
            blur = next.blur;
        }
    }
    impl->painted.add(rect);
    impl->clear_mask();
}

void InkRaster::cancel() { impl->clear_mask(); }

void InkRaster::paint(Canvas& canvas, Rect area, float alpha, const InkPath* active) {
    impl->set_live(active);
    const auto w = impl->w, h = impl->h;
    ImageFx fx;
    // Stroke coverage comes from the raster. Tile edges must meet at full opacity.
    fx.edge_aa = false;
    for (int y = 0; y < h; y += tile_px) for (int x = 0; x < w; x += tile_px) {
        const int wide = std::min(tile_px, w - x), high = std::min(tile_px, h - y);
        const auto image = impl->tile(x / tile_px, y / tile_px, wide, high);
        if (!image.empty()) canvas.image_fx({area.x + area.w * x / w, area.y + area.h * y / h,
            area.w * wide / w, area.h * high / h}, image, ContentScale::FillBounds, {}, {1, 1, 1, alpha}, fx);
    }
}

ImageBitmap InkRaster::blur_mask(const InkPath* active) {
    impl->set_live(active);
    return impl->live_blur();
}

ImageBitmap InkRaster::sample(Vec2 at, Vec2 pitch, const InkPath* active) const {
    constexpr int side = 9;
    const auto& photo = impl->photo;
    const auto style = active ? std::make_optional(Impl::style(*active)) : std::nullopt;
    std::vector<Byte> rgba(side * side * 4);
    auto dest = rgba.begin();
    for (int y = 0; y < side; ++y) for (int x = 0; x < side; ++x) {
        const float u = std::clamp(at.x + (x - side / 2) * pitch.x, 0.f, 1.f);
        const float v = std::clamp(at.y + (y - side / 2) * pitch.y, 0.f, 1.f);
        const auto px = std::min(photo.width() - 1, int(u * photo.width()));
        const auto py = std::min(photo.height() - 1, int(v * photo.height()));
        const auto* src = photo.pixels().data() + (std::size_t(py) * photo.width() + px) * 4;
        const auto i = std::min(impl->h - 1, int(v * impl->h)) * impl->w + std::min(impl->w - 1, int(u * impl->w));
        Pixel base{Byte(scale(src[0], src[3])), Byte(scale(src[1], src[3])), Byte(scale(src[2], src[3])), 255};
        const auto ink = impl->sample(i, style);
        if (ink.blur) {
            impl->blur({});
            auto blurred = impl->blurred[i];
            blurred[3] = 255;
            base = over(base, with_mask(blurred, blur_alpha(ink)));
        }
        const auto color = over(base, ink.color);
        dest = std::copy(color.begin(), color.end(), dest);
    }
    return ImageBitmap(side, side, std::move(rgba));
}

ImageBitmap InkRaster::flatten(const std::function<bool()>& stop) const {
    if (impl->w != impl->photo.width() || impl->h != impl->photo.height())
        throw std::logic_error("cannot flatten a downscaled ink preview");
    auto pixels = impl->photo.pixels();
    for (std::size_t i = 0; i < impl->ink.size(); ++i) {
        if (i % impl->w == 0 && stop && stop()) throw std::runtime_error("media_cancelled");
        const auto layer = impl->ink[i];
        if (!layer[3]) continue;
        auto* src = pixels.data() + i * 4;
        const auto a = src[3];
        const Pixel base{Byte(scale(src[0], a)), Byte(scale(src[1], a)), Byte(scale(src[2], a)), a};
        const auto out = straight(over(base, layer));
        std::copy(out.begin(), out.end(), src);
    }
    return ImageBitmap(impl->w, impl->h, std::move(pixels));
}

Rect ink_fit(Rect area, const ImageBitmap& photo) {
    if (photo.empty() || area.w <= 0 || area.h <= 0) return {};
    const auto fit = std::min(area.w / photo.width(), area.h / photo.height());
    const auto w = fit * photo.width(), h = fit * photo.height();
    return {area.x + (area.w - w) * .5f, area.y + (area.h - h) * .5f, w, h};
}

static void replay_ink(InkRaster& raster, const StoryInk& ink, const std::function<bool()>& stop) {
    for (const auto& path : ink.paths) {
        raster.update(path, 0, stop);
        check_stop(stop);
        raster.commit(path);
    }
}

ImageBitmap flatten_ink(const ImageBitmap& photo, const StoryInk& ink, const std::function<bool()>& stop) {
    if (ink.paths.empty()) return photo;
    InkRaster raster(photo, std::max(photo.width(), photo.height()));
    replay_ink(raster, ink, stop);
    return raster.flatten(stop);
}

VidInk flatten_vid_ink(Size size, const StoryInk& ink, const std::function<bool()>& stop) {
    check_stop(stop);
    if (ink.paths.empty()) return {};
    if (!(size.w > 0 && size.h > 0 && std::isfinite(size.w) && std::isfinite(size.h)))
        throw std::invalid_argument("invalid video ink dimensions");
    const auto ratio = std::min(1., 1600. / std::max(size.w, size.h));
    const int w = std::max(1, int(std::lround(size.w * ratio))), h = std::max(1, int(std::lround(size.h * ratio)));
    InkRaster raster(ImageBitmap(w, h, std::vector<Byte>(std::size_t(w) * h * 4)), std::max(w, h), true);
    replay_ink(raster, ink, stop);
    VidInk result{raster.flatten(stop), raster.blur_mask()};
    check_stop(stop);
    return result;
}

ImageBitmap flatten_layers(const ImageBitmap& photo, const StoryLayers& layers,
                           const std::function<bool()>& stop) {
    check_stop(stop);
    if (layers.layers.empty()) return photo;
    if (photo.empty() || photo.gpu_tex()) throw std::invalid_argument("story layers require CPU photo pixels");
    const int w = photo.width(), h = photo.height();
    std::vector<Byte> pixels;
    for (const auto& layer : layers.layers) {
        check_stop(stop);
        const double cx = double(layer.center.x) * w, cy = double(layer.center.y) * h;
        const double wide = double(layer.size.w) * w, high = double(layer.size.h) * h;
        if (layer.image.empty() || layer.image.gpu_tex() || !std::isfinite(cx) || !std::isfinite(cy) ||
            !std::isfinite(wide) || !std::isfinite(high) || wide <= 0 || high <= 0 ||
            !std::isfinite(layer.angle) || !(layer.alpha >= 0 && layer.alpha <= 1))
            throw std::invalid_argument("invalid story layer");
        if (layer.alpha == 0) continue;
        const auto c = std::cos(double(layer.angle)), s = std::sin(double(layer.angle));
        const auto rx = .5 * (wide * std::abs(c) + high * std::abs(s));
        const auto ry = .5 * (wide * std::abs(s) + high * std::abs(c));
        const Bounds rect{int(std::clamp(std::floor(cx - rx), 0., double(w))),
                          int(std::clamp(std::floor(cy - ry), 0., double(h))),
                          int(std::clamp(std::ceil(cx + rx), 0., double(w))),
                          int(std::clamp(std::ceil(cy + ry), 0., double(h)))};
        if (rect.empty()) continue;
        if (pixels.empty()) pixels = photo.pixels();
        for (int y = rect.y0; y < rect.y1; ++y) {
            check_stop(stop);
            const auto dy = y + .5 - cy;
            auto* dst = pixels.data() + (std::size_t(y) * w + rect.x0) * 4;
            for (int x = rect.x0; x < rect.x1; ++x, dst += 4) {
                const auto dx = x + .5 - cx;
                const auto u = .5 + (c * dx + s * dy) / wide;
                const auto v = .5 + (c * dy - s * dx) / high;
                if (u < 0 || u >= 1 || v < 0 || v >= 1) continue;
                const auto src = sample_rgba(layer.image, layer.mirror ? 1 - u : u, v, layer.alpha);
                if (src[3] <= 0) continue;
                const auto keep = (1 - src[3]) * dst[3] / 255;
                const auto alpha = src[3] + keep;
                for (int i = 0; i < 3; ++i) dst[i] = byte((src[i] + keep * dst[i] / 255) / alpha);
                dst[3] = byte(alpha);
            }
        }
    }
    return pixels.empty() ? photo : ImageBitmap(w, h, std::move(pixels));
}

} // namespace m3
