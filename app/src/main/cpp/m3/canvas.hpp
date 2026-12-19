#pragma once

#include <algorithm>
#include <array>
#include <atomic>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <functional>
#include <limits>
#include <memory>
#include <mutex>
#include <stdexcept>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace m3 {

struct Vec2 { float x = 0, y = 0; };
struct Size { float w = 0, h = 0; };
struct Insets { float left = 0, top = 0, right = 0, bottom = 0; };
enum class FontWeight { Normal, Bold, Medium, Italic, BoldIt };
enum class FontFamily { Default, Body, Brand, Mono, Roboto, Serif, Cond, Merri };
enum class IconName { Home, Motion, Back, Light, Dark, Check, Close, Widgets, Add, MoreVert,
                      Favorite, Menu, Search, ExpandMore, Info, Settings,
                      Archive, Attach, Block, Call, CallEnd, Campaign, Chat, Next,
                      Copy, Delete, DoneAll, Edit, Emoji, Forum, Group, Groups,
                      Link, Lock, Logout, Mic, MicOff, Notify, Mute, Palette,
                      Person, AddUser, Camera, Photo, Public, Pin, Reply, Send,
                      Verified, VolOff, VolOn, Refresh, Download, Count };
struct Rect {
    float x = 0, y = 0, w = 0, h = 0;
    bool contains(Vec2 p) const {
        return p.x >= x && p.y >= y && p.x < x + w && p.y < y + h;
    }
};

enum class TextDir : std::uint8_t { Auto, Ltr, Rtl };

// Byte ranges in visual order. Head and tail are the two logical edges,
// which run from right to left at odd embedding levels.
struct TextSpan {
    std::size_t first, last;
    float head, tail;
    std::uint8_t level;
};
struct TextMap {
    bool rtl = false;
    std::vector<TextSpan> spans;
};

struct FontSpan {
    std::size_t first, last;
    FontFamily family;
    FontWeight weight;
};

struct FontLine {
    Size size;
    Rect ink;
    TextMap map;
    float baseline = 0;
};

struct Color {
    float r = 0, g = 0, b = 0, a = 1;
    static Color hex(std::uint32_t rgb) {
        return {((rgb >> 16) & 255) / 255.f, ((rgb >> 8) & 255) / 255.f,
                (rgb & 255) / 255.f, 1};
    }
    Color opacity(float value) const { return {r, g, b, a * value}; }
};

enum class ContentScale { Fit, Crop, FillBounds };

// Context-bound straight-alpha GL texture retained by an ImageBitmap.
class ImageTex {
public:
    virtual ~ImageTex() = default;
    virtual std::uint32_t name() const = 0;
    virtual bool bottom_up() const { return false; }
    // True only when the texels cannot change while this object lives.
    virtual bool fixed() const { return false; }
};

// CPU images contain immutable straight-alpha sRGB RGBA8 pixels. GPU images
// retain their texture resource without allocating a CPU copy.
class ImageBitmap {
public:
    struct Region { int x, y, w, h; };
    ImageBitmap() = default;
    ImageBitmap(int width, int height, std::vector<std::uint8_t> pixels)
        : ImageBitmap(width, height, new_id(), 0, std::move(pixels)) {}
    static ImageBitmap from_tex(int width, int height, std::shared_ptr<const ImageTex> texture) {
        if (!texture) throw std::invalid_argument("image texture is missing");
        return ImageBitmap(width, height, new_id(), 0, {}, std::move(texture));
    }
    ImageBitmap updated(std::vector<std::uint8_t> pixels, bool scan = false) const {
        if (!data) throw std::logic_error("cannot update an empty image bitmap");
        if (data->gpu) throw std::logic_error("cannot update a GPU image with CPU pixels");
        if (is_mask()) {
            ImageBitmap raw;
            raw.data = static_cast<const Mask&>(*data).source;
            return raw.updated(std::move(pixels), scan).alpha_mask();
        }
        if (data->revision == std::numeric_limits<std::uint64_t>::max())
            throw std::overflow_error("image revision exhausted");
        Region region{0, 0, width(), height()};
        if (scan && pixels.size() == data->pixels.size()) {
            region = changes(pixels);
            if (!region.h) return *this;
        }
        return ImageBitmap(width(), height(), data->id, data->revision + 1,
                           std::move(pixels), {}, region, data->stamp);
    }
    // Damage is relative to the exact parent, including after a branch or seek.
    Region upload_box(std::uint64_t previous) const {
        if (previous && data && previous == data->parent)
            return data->region;
        return {0, 0, width(), height()};
    }
    std::pair<int, int> upload_rows(std::uint64_t previous) const {
        const auto box = upload_box(previous);
        return {box.y, box.y + box.h};
    }
    int width() const { return data ? data->width : 0; }
    int height() const { return data ? data->height : 0; }
    bool empty() const { return !data; }
    std::uint64_t identity() const { return data ? data->id : 0; }
    std::uint64_t frame_id() const { return data ? data->stamp : 0; }
    std::uint64_t revision() const { return data ? data->revision : 0; }
    const ImageTex* gpu_tex() const { return data ? data->gpu.get() : nullptr; }
    bool is_mask() const { return (identity() & mask_bit) != 0; }
    ImageBitmap alpha_mask() const {
        if (empty() || is_mask()) return *this;
        if (data->gpu) throw std::logic_error("alpha mask requires CPU image storage");
        ImageBitmap view;
        view.data = std::make_shared<const Mask>(data);
        return view;
    }
    static std::uint64_t new_id() {
        const auto id = next_id.fetch_add(1, std::memory_order_relaxed);
        if (!id || (id & mask_bit)) throw std::overflow_error("image identity exhausted");
        return id;
    }
    const std::vector<std::uint8_t>& tex_data() const {
        if (!data) throw std::logic_error("empty image bitmap");
        if (data->gpu) throw std::logic_error("GPU image has no CPU pixels");
        return is_mask() ? static_cast<const Mask&>(*data).source->pixels : data->pixels;
    }
    const std::vector<std::uint8_t>& pixels() const {
        if (!is_mask()) return tex_data();
        const auto& mask = static_cast<const Mask&>(*data);
        // GLES swizzles the source texture. Only a CPU reader needs white RGBA.
        std::call_once(mask.ready, [&mask] {
            const auto& rgba = mask.source->pixels;
            std::vector<std::uint8_t> white(rgba.size(), 255);
            for (std::size_t i = 3; i < rgba.size(); i += 4) white[i] = rgba[i];
            mask.pixels = std::move(white);
        });
        return mask.pixels;
    }
private:
    Region changes(const std::vector<std::uint8_t>& next) const {
        const int w = width(), h = height();
        const auto same = [&](int y, int x, int count) {
            const auto offset = (static_cast<std::size_t>(y) * w + x) * 4;
            return std::memcmp(data->pixels.data() + offset, next.data() + offset,
                               static_cast<std::size_t>(count) * 4) == 0;
        };
        int top = 0, bottom = h;
        while (top < h && same(top, 0, w)) ++top;
        if (top == h) return {};
        while (same(bottom - 1, 0, w)) --bottom;

        // Compare only outside the damage found so far. Round the horizontal
        // edges out in 64-byte blocks and stop once the full width is needed.
        constexpr int block = 16;
        int left = w, right = 0;
        for (int y = top; y < bottom && (left || right < w); ++y) {
            if (left && !same(y, 0, left)) {
                int x = 0;
                while (left - x >= block && same(y, x, block)) x += block;
                left = x;
            }
            if (right < w && !same(y, right, w - right)) {
                int x = w;
                while (x - right >= block && same(y, x - block, block)) x -= block;
                right = x;
            }
        }
        return {left, top, right - left, bottom - top};
    }
    static constexpr std::uint64_t mask_bit = std::uint64_t{1} << 63;
    ImageBitmap(int width, int height, std::uint64_t identity,
                std::uint64_t revision, std::vector<std::uint8_t> pixels,
                std::shared_ptr<const ImageTex> texture = {}, Region region = {}, std::uint64_t parent = 0) {
        if (width <= 0 || height <= 0) throw std::invalid_argument("image dimensions must be positive");
        const auto w = static_cast<std::size_t>(width);
        const auto h = static_cast<std::size_t>(height);
        if (w > std::numeric_limits<std::size_t>::max() / 4 ||
            h > std::numeric_limits<std::size_t>::max() / (w * 4))
            throw std::length_error("image dimensions overflow RGBA storage");
        if (texture && (!texture->name() || !pixels.empty()))
            throw std::invalid_argument("invalid GPU image texture");
        if (!texture && pixels.size() != w * h * 4)
            throw std::invalid_argument("RGBA storage size does not match image dimensions");
        if (identity == 0) throw std::invalid_argument("image identity must be positive");
        data = std::make_shared<const Data>(width, height, identity, revision,
                                           std::move(pixels), std::move(texture), region,
                                           revision ? new_id() : identity, parent);
    }
    struct Data {
        Data(int w, int h, std::uint64_t identity, std::uint64_t version,
             std::vector<std::uint8_t> bytes, std::shared_ptr<const ImageTex> texture, Region damage,
             std::uint64_t frame, std::uint64_t source)
            : width(w), height(h), region(damage), id(identity), revision(version),
              stamp(frame), parent(source), pixels(std::move(bytes)), gpu(std::move(texture)) {}
        int width;
        int height;
        Region region;
        std::uint64_t id;
        std::uint64_t revision;
        std::uint64_t stamp, parent;
        mutable std::vector<std::uint8_t> pixels;
        std::shared_ptr<const ImageTex> gpu;
    };
    struct Mask final : Data {
        explicit Mask(std::shared_ptr<const Data> raw)
            : Data(raw->width, raw->height, raw->id | mask_bit, raw->revision, {}, {},
                   raw->region, raw->stamp, raw->parent), source(std::move(raw)) {}
        std::shared_ptr<const Data> source;
        mutable std::once_flag ready;
    };
    std::shared_ptr<const Data> data;
    inline static std::atomic<std::uint64_t> next_id{1};
};

struct GradientStop {
    float position = 0;
    Color color;
};

enum class BlurTone { Scene, Light, Dark };

struct BlurSpec {
    float radius, scale;
    Color tint;
    float noise;
    // A nonnegative top strength ramps to full strength at the bottom.
    float ramp = -1;
    // Reduce blur, tint and grain over this many dp at the lower edge.
    float feather = 0;
    float corner = 0;
    std::array<float, 4> corners{{-1, -1, -1, -1}};
    BlurTone tone = BlurTone::Scene;
};

// App-wide switch. Off, backdrop and drawBlur report a nonzero blur as
// unavailable, so every caller draws its plain fill instead.
inline bool& glass_on() {
    static bool on = true;
    return on;
}

inline Color mix(Color a, Color b, float t) {
    t = std::max(0.f, std::min(1.f, t));
    return {a.r + (b.r - a.r) * t, a.g + (b.g - a.g) * t,
            a.b + (b.b - a.b) * t, a.a + (b.a - a.a) * t};
}

struct ImageFx {
    Vec2 center;
    float radius = -1;
    float dust = -1;
    bool edge_aa = true;
};

// Geometry is in density-independent pixels; text origins are top-left.
struct EdgeMask {
    float span = 0;
    float left = 0, top = 0, right = 0;
};

// A new identity denotes a change to any input of a retained paint operation.
struct PaintId {};

class Canvas {
public:
    virtual ~Canvas() = default;
    // Set before composition as pixel hinting also affects text measurement.
    virtual void setDensity(float) {}
    virtual Size measure(const std::string& text, float size, FontWeight weight = FontWeight::Normal) const = 0;
    // Visible glyph extents relative to the origin supplied to text().
    virtual Rect textBounds(const std::string& text, float size, FontWeight weight = FontWeight::Normal) const = 0;
    virtual Size measureFace(const std::string& text, float size, FontWeight weight,
                             FontFamily, TextDir = TextDir::Auto) const { return measure(text, size, weight); }
    virtual float textLine(float size, FontWeight weight, FontFamily family) const {
        return measureFace("Mg", size, weight, family).h;
    }
    virtual Rect boundsFace(const std::string& text, float size, FontWeight weight,
                            FontFamily, TextDir = TextDir::Auto) const { return textBounds(text, size, weight); }
    virtual TextDir textDir(std::string_view) const { return TextDir::Ltr; }
    // Editable geometry for a single shaped line. Simple runs use prefix metrics.
    virtual TextMap textMap(const std::string&, float, FontWeight, FontFamily,
                            TextDir = TextDir::Auto) const { return {}; }
    // Font spans are disjoint byte ranges in logical order.
    virtual FontLine shapeRun(const std::string& value, float size, FontWeight weight, FontFamily family,
                                 TextDir dir, const std::vector<FontSpan>&) const {
        return {measureFace(value, size, weight, family, dir), boundsFace(value, size, weight, family, dir),
                textMap(value, size, weight, family, dir), size};
    }
    virtual void begin(int width, int height, float density, Color clear) = 0;
    virtual void end() = 0;
    virtual void rect(Rect box, float radius, Color color) = 0;
    virtual void stroke(Rect box, float radius, float width, Color color) = 0;
    virtual void text(Vec2 origin, const std::string& text, float size, Color color, FontWeight weight = FontWeight::Normal) = 0;
    virtual void textFace(Vec2 origin, const std::string& value, float size, Color color,
                          FontWeight weight, FontFamily, TextDir = TextDir::Auto) {
        text(origin, value, size, color, weight);
    }
    virtual void textSpan(Vec2 origin, const std::string& value, float size, float factor, Color color,
                            FontWeight weight, FontFamily family, TextDir dir, const std::vector<FontSpan>&) {
        text_scaled(origin, value, size, factor, color, weight, family, dir);
    }
    // Keep the glyph raster size fixed while scaling the painted text.
    virtual void text_scaled(Vec2 origin, const std::string& value, float size, float factor, Color color,
                             FontWeight weight, FontFamily family, TextDir dir) {
        textFace(origin, value, size * factor, color, weight, family, dir);
    }
    virtual void icon(Rect box, IconName icon, Color color) = 0;
    virtual void image(Rect, const ImageBitmap&, ContentScale = ContentScale::Fit,
                       const std::array<float, 4>& = {{0, 0, 0, 0}},
                       Color = {1, 1, 1, 1}) {}
    virtual void imageRotateY(Rect box, const ImageBitmap& bitmap, float, float, float, float alpha) {
        image(box, bitmap, ContentScale::FillBounds, {}, {1, 1, 1, alpha});
    }
    // Turn a straight-alpha image clockwise around the center of its unrotated box.
    virtual void imageTurn(Rect box, const ImageBitmap& bitmap, float, float alpha, float = 0) {
        image(box, bitmap, ContentScale::FillBounds, {}, {1, 1, 1, alpha});
    }
    // Draw a magnified aperture over the bitmap as displayed in source.
    virtual void imageSpot(Rect, const ImageBitmap&, Rect, float, float, float, float) {}
    virtual void image_fx(Rect box, const ImageBitmap& bitmap, ContentScale scale,
                          const std::array<float, 4>& radii, Color tint, ImageFx fx) {
        if (fx.radius < 0) image(box, bitmap, scale, radii, tint);
    }
    // Capture the current color buffer during begin/end, ignoring the draw clip.
    // Logical bounds are clipped to the viewport and rounded out to physical
    // pixels. The GPU image uses the same top-left origin as ordinary bitmaps.
    virtual ImageBitmap snapshot(Rect) { return {}; }
    // Read an opaque region for an explicit image export during a draw pass.
    virtual ImageBitmap readPixels(Rect) { return {}; }
    virtual Rect clip_box(Rect box) const { return box; }
    // Paint an isolated opaque surface at the current viewport size. A canvas
    // without layer support returns an empty image without invoking the draw.
    virtual ImageBitmap stage(const std::function<void()>&) { return {}; }
    // Render transparent artwork in its own dp coordinate system.
    virtual ImageBitmap sprite(Size, const std::function<void(Canvas&)>&) { return {}; }
    // Disperse a transparent sprite using its original screen geometry.
    virtual bool scatter(Rect, const ImageBitmap&, float, float) { return false; }
    // Materialize an isolated transparent sprite as top-down, straight-alpha RGBA pixels.
    virtual ImageBitmap spritePixels(Size, const std::function<void(Canvas&)>&) { return {}; }
    // Draw a transparent layer with linear alpha ramps at its edges.
    virtual bool fadeLayer(Rect, EdgeMask, const std::function<void(Vec2)>&) { return false; }
    // Crop and filter a bitmap entirely on the GPU. sample_px and radius_px
    // are in source bitmap pixels, independent of canvas density/transforms.
    // The result has round(sample_px.w/h) pixels and retains its own storage.
    // Gaussian convolution clamps at the cropped boundary. Filtering occurs at
    // input_scale resolution, then tiled noise (DstAtop) and tint (SrcOver) are
    // applied before enlargement. Nonzero noise requires an explicit tile.
    // view bounds the sampled area in normalized output coordinates. Pixels
    // outside that area need not be rendered.
    virtual ImageBitmap blur(const ImageBitmap&, Rect, float, float, Color, float,
                             const ImageBitmap& = {}, Rect = {0, 0, 1, 1}) { return {}; }
    // Draw a filtered bitmap into destination bounds, retaining the canvas clip.
    // Radius and sample use source pixels as in blur().
    virtual bool drawBlur(Rect dest, const ImageBitmap& source, Rect sample,
                          const BlurSpec& spec, const ImageBitmap& tile, Rect view, float alpha) {
        const auto effect = blur(source, sample, spec.radius, spec.scale, spec.tint, spec.noise, tile, view);
        if (effect.empty()) return false;
        image(dest, effect, ContentScale::FillBounds, {}, {1, 1, 1, alpha});
        return true;
    }
    // Blur the current media texture through a top-down alpha mask.
    virtual bool blurMask(Rect, const ImageBitmap&, const ImageBitmap&, float) { return false; }
    // Filters the current framebuffer and draws the effect inside bounds.
    // Bounds, the sample region, and the radius are in canvas dp.
    virtual bool backdrop(Rect, Rect, const BlurSpec&, const ImageBitmap&, float) { return false; }
    virtual void radialGradient(Rect box, Vec2 center, float radius,
                                const std::vector<GradientStop>& stops) {
        linearGradient(box, center, {center.x + radius, center.y}, stops);
    }
    virtual void linearGradient(Rect box, Vec2 start, Vec2 end,
                                const std::vector<GradientStop>& stops, float radius = 0) {
        if (box.w <= 0 || box.h <= 0 || stops.size() < 2) return;
        for (std::size_t i = 0; i < stops.size(); ++i) {
            const auto& stop = stops[i];
            if (!std::isfinite(stop.position) || stop.position < 0 || stop.position > 1 ||
                (i && stop.position < stops[i - 1].position))
                throw std::invalid_argument("gradient stops must be ordered within [0,1]");
        }
        const float dx = end.x - start.x, dy = end.y - start.y;
        const bool vertical = std::abs(dy) >= std::abs(dx);
        const float extent = vertical ? box.h : box.w;
        const int count = std::max(1, std::min(64, static_cast<int>(std::ceil(extent / 4))));
        auto sample = [&](float t) {
            if (t <= stops.front().position) return stops.front().color;
            for (std::size_t i = 1; i < stops.size(); ++i) {
                if (t > stops[i].position) continue;
                const float span = stops[i].position - stops[i - 1].position;
                const float part = span > 0 ? (t - stops[i - 1].position) / span : 1;
                return mix(stops[i - 1].color, stops[i].color, part);
            }
            return stops.back().color;
        };
        const float length2 = dx * dx + dy * dy;
        for (int i = 0; i < count; ++i) {
            const float a = static_cast<float>(i) / count, b = static_cast<float>(i + 1) / count;
            Rect band = vertical
                ? Rect{box.x, box.y + box.h * a, box.w, box.h * (b - a) + .01f}
                : Rect{box.x + box.w * a, box.y, box.w * (b - a) + .01f, box.h};
            Vec2 point{band.x + band.w * .5f, band.y + band.h * .5f};
            float t = length2 > 0 ? ((point.x - start.x) * dx + (point.y - start.y) * dy) / length2 : 0;
            t = std::clamp(t, 0.f, 1.f);
            rect(band, radius, sample(t));
        }
    }
    virtual void linearGradientStroke(Rect box, Vec2 start, Vec2 end,
                                      const std::vector<GradientStop>& stops,
                                      float radius, float width) {
        if (box.w <= 0 || box.h <= 0 || width <= 0 || stops.size() < 2) return;
        const float dx = end.x - start.x, dy = end.y - start.y;
        const bool vertical = std::abs(dy) >= std::abs(dx);
        const float length2 = dx * dx + dy * dy;
        const int count = std::max(1, std::min(64, static_cast<int>(
            std::ceil((vertical ? box.h : box.w) / 4))));
        for (int band = 0; band < count; ++band) {
            const float a = static_cast<float>(band) / count;
            const float b = static_cast<float>(band + 1) / count;
            const Rect region = vertical
                ? Rect{box.x, box.y + box.h * a, box.w, box.h * (b - a)}
                : Rect{box.x + box.w * a, box.y, box.w * (b - a), box.h};
            const Vec2 point{region.x + region.w / 2, region.y + region.h / 2};
            const float t = length2 > 0 ? std::clamp(
                ((point.x - start.x) * dx + (point.y - start.y) * dy) / length2, 0.f, 1.f) : 0;
            Color color = stops.front().color;
            for (std::size_t i = 1; i < stops.size(); ++i) {
                const float span = stops[i].position - stops[i - 1].position;
                color = mix(stops[i - 1].color, stops[i].color,
                    span > 0 ? std::clamp((t - stops[i - 1].position) / span, 0.f, 1.f) : 1.f);
                if (t <= stops[i].position) break;
            }
            clip(region);
            stroke(box, radius, width, color);
            unclip();
        }
    }
    virtual void line(Vec2 from, Vec2 to, float width, Color color) = 0;
    virtual void clip(Rect box) = 0;
    virtual void unclip() = 0;
    virtual void ripple(Rect box, float corner, Vec2 origin, float radius, Color color) = 0;
    virtual void arc(Rect box, float start, float sweep, float width, Color color) {
        if (sweep <= 0 || width <= 0) return;
        float radius = std::max(0.f, (std::min(box.w, box.h) - width) / 2);
        Vec2 center{box.x + box.w / 2, box.y + box.h / 2};
        int count = std::max(1, static_cast<int>(std::ceil(sweep * radius / 2)));
        Vec2 last{center.x + std::cos(start) * radius, center.y + std::sin(start) * radius};
        for (int i = 1; i <= count; ++i) {
            float angle = start + sweep * i / count;
            Vec2 next{center.x + std::cos(angle) * radius, center.y + std::sin(angle) * radius};
            line(last, next, width, color); last = next;
        }
    }
    virtual void annular(Rect box, float start, float sweep, float width, float,
                         Color inside, Color outside) {
        arc(box, start, sweep, width, mix(inside, outside, .65f));
    }
    // Fallbacks preserve existing Canvas implementations. GL draws each shape in one pass.
    virtual void roundRect(Rect box, const std::array<float, 4>& radii, Color color) {
        for (unsigned i = 0; i < 4; ++i) {
            clip({box.x + ((i == 1 || i == 2) ? box.w / 2 : 0),
                  box.y + (i >= 2 ? box.h / 2 : 0), box.w / 2, box.h / 2});
            rect(box, radii[i], color); unclip();
        }
    }
    virtual void roundStroke(Rect box, const std::array<float, 4>& radii, float width, Color color) {
        for (unsigned i = 0; i < 4; ++i) {
            clip({box.x + ((i == 1 || i == 2) ? box.w / 2 : 0),
                  box.y + (i >= 2 ? box.h / 2 : 0), box.w / 2, box.h / 2});
            stroke(box, radii[i], width, color); unclip();
        }
    }
    virtual void roundRipple(Rect box, const std::array<float, 4>& radii, Vec2 origin, float radius, Color color) {
        for (unsigned i = 0; i < 4; ++i) {
            clip({box.x + ((i == 1 || i == 2) ? box.w / 2 : 0),
                  box.y + (i >= 2 ? box.h / 2 : 0), box.w / 2, box.h / 2});
            ripple(box, radii[i], origin, radius, color); unclip();
        }
    }
    virtual void shadow(Rect box, const std::array<float, 4>& radii, float elevation, Color color) {
        if (elevation <= 0) return;
        auto blur = [&](float sigma, float offset, float opacity) {
            // Integrate Gaussian shells to approximate the GL signed-distance blur.
            for (int i = 7; i >= 0; --i) {
                float t = -.375f + (i - 3) * .75f;
                float spread = sigma * t;
                Rect layer{box.x - spread, box.y - spread + offset,
                           box.w + 2 * spread, box.h + 2 * spread};
                if (layer.w <= 0 || layer.h <= 0) continue;
                auto corners = radii;
                for (auto& radius : corners) radius = std::max(0.f, radius + spread);
                float weight = .29920671f * std::exp(-.5f * t * t);
                roundRect(layer, corners, color.opacity(opacity * weight));
            }
        };
        blur(std::max(.75f, elevation * .45f), elevation * .1f, .16f);
        blur(std::max(.85f, elevation * .65f), elevation * .45f, .24f);
    }
    // Fill an ordered outline that is star-shaped around center.
    virtual bool fillFan(Vec2, const Vec2*, std::size_t, Color) { return false; }
    virtual void baseLayer(Rect, const std::shared_ptr<const PaintId>&, const std::function<void()>& paint) { paint(); }
    virtual void dashRing(Rect box, float width, float dash, Color color) {
        const float radius = (std::min(box.w, box.h) - width) * .5f;
        if (radius <= 0 || width <= 0 || dash <= 0) return;
        constexpr float tau = 6.28318530718f;
        const int count = std::max(1, int(std::round(tau * radius / (2 * dash))));
        const float step = tau / count;
        for (int i = 0; i < count; ++i) arc(box, (i + .5f) * step, step * .5f, width, color);
    }
};

} // namespace m3
