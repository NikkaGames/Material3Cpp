#pragma once

#include <m3/canvas.hpp>
#include <cstdint>
#include <functional>
#include <vector>

namespace m3 {

// Upright source pixels; coverage is independent of the photo's own alpha.
struct CutPart {
    int x = 0, y = 0, w = 0, h = 0;
    std::vector<std::uint8_t> alpha;
    bool fits(int width, int height) const;
};

using CutDone = std::function<void(std::vector<CutPart>, const std::string&)>;

class CutMask {
public:
    explicit CutMask(m3::ImageBitmap source);
    bool select(const CutPart& part);
    void begin();
    void paint(m3::Vec2 from, m3::Vec2 to, float radius, bool restore);
    void end(bool cancel);
    bool can_undo() const { return !undo_.empty(); }
    const m3::ImageBitmap& source() const { return source_; }
    void undo();
    void outline(float pixels);
    float outline() const { return width_; }
    const m3::ImageBitmap& image();
    bool visible() const { return visible_; }
private:
    void save(std::vector<std::uint8_t> previous);
    m3::ImageBitmap source_, image_;
    std::vector<std::uint8_t> mask_, before_;
    std::vector<std::vector<std::uint8_t>> undo_;
    std::vector<float> dists_;
    bool dirty_ = true, shape_ = true, touched_ = false, visible_ = false;
    float width_ = 0;
};

int cut_hit(const std::vector<CutPart>& parts, m3::Vec2 pixel);
}
