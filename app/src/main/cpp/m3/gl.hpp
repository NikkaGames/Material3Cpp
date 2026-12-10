#pragma once

#include <m3/canvas.hpp>
#include <cstddef>
#include <functional>
#include <initializer_list>
#include <memory>
#include <optional>
#include <string_view>

namespace m3 {

struct EmojiInk {
    ImageBitmap bitmap;
    Rect box; // Bitmap position relative to the baseline in ems.
    float advance = 0;
    bool tint = false;
};
using EmoRead = std::function<EmojiInk(std::string_view)>;

struct FontAxis {
    std::uint32_t tag;
    float value;
};
struct FontSrc {
    std::string path;
    std::size_t index = 0;
    std::vector<FontAxis> axes;
};
using FontFind = std::function<std::optional<FontSrc>(std::uint32_t, FontWeight)>;

struct FontSeed {
    float size;
    FontWeight weight;
    FontFamily family;
    std::string_view glyphs;
};

// Call GL methods on the thread owning the current OpenGL ES 3 context.
class GlCanvas final : public Canvas {
public:
    GlCanvas();
    ~GlCanvas() override;
    GlCanvas(const GlCanvas&) = delete;
    GlCanvas& operator=(const GlCanvas&) = delete;
    // Font bytes are copied. Supply a trusted, licensed TrueType/OpenType font.
    bool init(const void* regular, std::size_t reg_len, const void* bold,
              std::size_t bold_len, std::string& error);
    bool init(const void* regular, std::size_t reg_len, const void* bold,
              std::size_t bold_len, const void* icons, std::size_t icon_len,
              std::string& error);
    bool init(const void* regular, std::size_t reg_len, const void* bold,
              std::size_t bold_len, const void* icons, std::size_t icon_len,
              const void* symbols, std::size_t symbols_len, std::string& error);
    bool setFont(FontFamily family, FontWeight weight, const void* bytes,
                 std::size_t length, std::string& error);
    // baseline is the distance from the bitmap top in units of its height.
    void setEmoji(std::uint32_t code, const ImageBitmap& bitmap, float em_scale = 1,
                  float baseline = .9f);
    void setEmoji(const std::string& sequence, const ImageBitmap& bitmap, float em_scale = 1,
                  float baseline = .9f);
    void set_emo_read(EmoRead read);
    void set_font_find(FontFind find, const std::string& locale = {});
    void seed(std::initializer_list<FontSeed> fonts,
              const std::vector<ImageBitmap>& bitmaps);
    void release();
    // Use only after context loss, when deleting GL objects is no longer possible.
    void abandon();
    // Disable GLES state save/restore only when this canvas exclusively owns the context.
    void setPreserveState(bool preserve);
    int textureLimit() const;
    void setDensity(float density) override;
    Size measure(const std::string& text, float size,
                 FontWeight weight = FontWeight::Normal) const override;
    Rect textBounds(const std::string& text, float size,
                    FontWeight weight = FontWeight::Normal) const override;
    Size measureFace(const std::string& text, float size, FontWeight weight,
                     FontFamily family, TextDir dir = TextDir::Auto) const override;
    float textLine(float size, FontWeight weight, FontFamily family) const override;
    Rect boundsFace(const std::string& text, float size, FontWeight weight,
                    FontFamily family, TextDir dir = TextDir::Auto) const override;
    TextDir textDir(std::string_view text) const override;
    TextMap textMap(const std::string& text, float size, FontWeight weight, FontFamily family,
                    TextDir dir = TextDir::Auto) const override;
    FontLine shapeRun(const std::string& text, float size, FontWeight weight, FontFamily family,
                         TextDir dir, const std::vector<FontSpan>& spans) const override;
    void begin(int width, int height, float density, Color clear) override;
    void end() override;
    void rect(Rect box, float radius, Color color) override;
    void stroke(Rect box, float radius, float width, Color color) override;
    void text(Vec2 origin, const std::string& text, float size, Color color,
              FontWeight weight = FontWeight::Normal) override;
    void textFace(Vec2 origin, const std::string& text, float size, Color color,
                  FontWeight weight, FontFamily family, TextDir dir = TextDir::Auto) override;
    void text_scaled(Vec2 origin, const std::string& text, float size, float factor, Color color,
                     FontWeight weight, FontFamily family, TextDir dir) override;
    void textSpan(Vec2 origin, const std::string& text, float size, float factor, Color color,
                    FontWeight weight, FontFamily family, TextDir dir, const std::vector<FontSpan>& spans) override;
    void icon(Rect box, IconName icon, Color color) override;
    void imageRotateY(Rect box, const ImageBitmap& bitmap, float pivot_x,
                      float radians, float camera_distance, float alpha) override;
    void imageTurn(Rect box, const ImageBitmap& bitmap, float angle, float alpha, float mirror = 0) override;
    void imageSpot(Rect box, const ImageBitmap& bitmap, Rect source, float angle,
                   float radius, float mag, float alpha) override;
    void image(Rect box, const ImageBitmap& bitmap, ContentScale scale = ContentScale::Fit,
               const std::array<float, 4>& radii = {{0, 0, 0, 0}},
               Color tint = {1, 1, 1, 1}) override;
    void image_fx(Rect box, const ImageBitmap& bitmap, ContentScale scale,
                  const std::array<float, 4>& radii, Color tint, ImageFx fx) override;
    void baseLayer(Rect box, const std::shared_ptr<const PaintId>& id, const std::function<void()>& paint) override;
    ImageBitmap snapshot(Rect source) override;
    ImageBitmap readPixels(Rect source) override;
    Rect clip_box(Rect box) const override;
    ImageBitmap stage(const std::function<void()>& draw) override;
    ImageBitmap sprite(Size size, const std::function<void(Canvas&)>& draw) override;
    bool scatter(Rect box, const ImageBitmap& bitmap, float seconds, float alpha) override;
    ImageBitmap spritePixels(Size size, const std::function<void(Canvas&)>& draw) override;
    bool fadeLayer(Rect area, EdgeMask mask, const std::function<void(Vec2)>& draw) override;
    ImageBitmap blur(const ImageBitmap& source, Rect sample_px, float radius_px,
                     float input_scale, Color tint, float noise,
                     const ImageBitmap& noise_texture = {}, Rect view = {0, 0, 1, 1}) override;
    bool drawBlur(Rect dest, const ImageBitmap& source, Rect sample, const BlurSpec& spec,
                  const ImageBitmap& tile, Rect view, float alpha) override;
    bool blurMask(Rect dest, const ImageBitmap& source, const ImageBitmap& mask, float alpha) override;
    bool backdrop(Rect bounds, Rect sample, const BlurSpec& spec, const ImageBitmap& tile,
                  float alpha) override;
    void linearGradient(Rect box, Vec2 start, Vec2 end,
                        const std::vector<GradientStop>& stops, float radius = 0) override;
    void linearGradientStroke(Rect box, Vec2 start, Vec2 end,
                              const std::vector<GradientStop>& stops,
                              float radius, float width) override;
    void radialGradient(Rect box, Vec2 center, float radius,
                        const std::vector<GradientStop>& stops) override;
    void line(Vec2 from, Vec2 to, float width, Color color) override;
    bool fillFan(Vec2 center, const Vec2* rim, std::size_t count, Color color) override;
    void arc(Rect box, float start, float sweep, float width, Color color) override;
    void dashRing(Rect box, float width, float dash, Color color) override;
    void annular(Rect box, float start, float sweep, float width, float grad,
                 Color inside, Color outside) override;
    void clip(Rect box) override;
    void unclip() override;
    void ripple(Rect box, float corner, Vec2 origin, float radius, Color color) override;
    void roundRect(Rect box, const std::array<float, 4>& radii, Color color) override;
    void roundStroke(Rect box, const std::array<float, 4>& radii, float width, Color color) override;
    void roundRipple(Rect box, const std::array<float, 4>& radii, Vec2 origin, float radius, Color color) override;
    void shadow(Rect box, const std::array<float, 4>& radii, float elevation, Color color) override;
private:
    struct BlurDraw;
    ImageBitmap read_img(int left, int top, int width, int height);
    ImageBitmap sprite_img(Size size, const std::function<void(Canvas&)>& draw, bool pixels);
    ImageBitmap blur_img(const ImageBitmap& source, Rect sample, const BlurSpec& spec,
                         const ImageBitmap& tile, Rect view, BlurDraw* draw);
    void gradient(Rect box, Vec2 start, Vec2 end,
                  const std::vector<GradientStop>& stops, float radius, float width);
    struct Impl;
    std::unique_ptr<Impl> impl;
};

} // namespace m3
