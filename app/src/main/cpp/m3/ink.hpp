#pragma once

#include <m3/canvas.hpp>

#include <cstdint>
#include <optional>
#include <string>

namespace m3 {

enum class InkTool { Pen, Arrow, Marker, Neon, Blur, Eraser };
enum class InkFig { Circle, Rect, Star, Bubble, Arrow };

struct InkGeom {
    InkFig kind = InkFig::Circle;
    // The arrow runs from tail through a quadratic control at joint to the tip at center.
    m3::Vec2 center, radius, tail, joint;
    // Angle is clockwise in photo space. Round and head are relative to the photo's short side.
    float angle = 0, round = 0, head = 0;
    bool fill = false;
};

struct InkPath {
    InkTool tool = InkTool::Pen;
    m3::Color color;
    float width = 0;
    std::vector<m3::Vec2> points;
    std::optional<InkGeom> shape = {};
    std::uint64_t id = 0;
};

struct StoryInk {
    // Points and shape vectors are normalized to the fitted photo. Width uses its short side.
    std::vector<InkPath> paths;
};

struct StoryLayer {
    m3::ImageBitmap image;
    // Unrotated dimensions and center are normalized to the fitted photo.
    m3::Vec2 center;
    m3::Size size;
    // The asset holds straight-alpha RGBA. Angle is clockwise in photo pixels.
    float angle = 0, alpha = 1;
    bool mirror = false;
};

struct StoryLayers {
    std::vector<StoryLayer> layers;
};

struct VidInk { m3::ImageBitmap ink, blur; };

class InkRaster {
public:
    InkRaster(m3::ImageBitmap photo, int limit, bool video = false);
    ~InkRaster();
    void reset();
    void update(const InkPath& path, std::size_t first, const std::function<bool()>& stop = {});
    void commit(const InkPath& path);
    void cancel();
    void paint(m3::Canvas& canvas, m3::Rect area, float alpha, const InkPath* active = nullptr);
    // Mask alpha blends the blurred frame before the static ink tiles.
    m3::ImageBitmap blur_mask(const InkPath* active = nullptr);
    m3::ImageBitmap sample(m3::Vec2 at, m3::Vec2 pitch, const InkPath* active = nullptr) const;
    m3::ImageBitmap flatten(const std::function<bool()>& stop = {}) const;

private:
    struct Impl;
    std::unique_ptr<Impl> impl;
};

m3::Rect ink_fit(m3::Rect area, const m3::ImageBitmap& photo);
m3::ImageBitmap flatten_ink(const m3::ImageBitmap& photo, const StoryInk& ink,
                           const std::function<bool()>& stop);
VidInk flatten_vid_ink(m3::Size size, const StoryInk& ink, const std::function<bool()>& stop);
m3::ImageBitmap flatten_layers(const m3::ImageBitmap& photo, const StoryLayers& layers,
                              const std::function<bool()>& stop);

} // namespace m3
