#include <m3/cut_mask.hpp>

#include <algorithm>
#include <cmath>
#include <stdexcept>

namespace m3 {
namespace {

// Squared Euclidean distance to the visible subject. Each column is the lower
// envelope of parabolas whose offsets are the squared horizontal distances.
std::vector<float> edge_map(int w, int h, const std::vector<std::uint8_t>& mask,
                            const std::vector<std::uint8_t>& rgba) {
    const int far = w + h + 1;
    std::vector<float> dist(mask.size());
    for (int y = 0; y < h; ++y) {
        const int row = y * w;
        int near = -far;
        for (int x = 0; x < w; ++x) {
            const int i = row + x;
            if (int(mask[i]) * rgba[4 * i + 3] >= 128 * 255) near = x;
            dist[i] = std::min(x - near, far);
        }
        near = far + w;
        for (int x = w - 1; x >= 0; --x) {
            const int i = row + x;
            if (!dist[i]) near = x;
            const auto dx = std::min(dist[i], float(near - x));
            dist[i] = dx * dx;
        }
    }
    std::vector<int> rows(h);
    std::vector<float> start(h), col(h);
    for (int x = 0; x < w; ++x) {
        int last = 0;
        rows[0] = 0;
        start[0] = -float(far * far);
        for (int y = 0; y < h; ++y) col[y] = dist[y * w + x];
        for (int y = 1; y < h; ++y) {
            float cross;
            for (;;) {
                const int i = rows[last];
                cross = (col[y] + y * y - col[i] - i * i) / (2.f * (y - i));
                if (!last || cross > start[last]) break;
                --last;
            }
            rows[++last] = y;
            start[last] = cross;
        }
        int at = 0;
        for (int y = 0; y < h; ++y) {
            while (at < last && start[at + 1] < y) ++at;
            const int i = rows[at], dy = y - i;
            dist[y * w + x] = col[i] + dy * dy;
        }
    }
    return dist;
}

}

bool CutPart::fits(int width, int height) const {
    return x >= 0 && y >= 0 && w > 0 && h > 0 && w <= width && h <= height &&
           x <= width - w && y <= height - h && alpha.size() == std::size_t(w) * h;
}

int cut_hit(const std::vector<CutPart>& parts, m3::Vec2 pixel) {
    if (!std::isfinite(pixel.x) || !std::isfinite(pixel.y)) return -1;
    for (std::size_t i = 0; i < parts.size(); ++i) {
        const auto& p = parts[i];
        const float x = pixel.x - p.x, y = pixel.y - p.y;
        if (x >= 0 && x < p.w && y >= 0 && y < p.h && p.alpha.size() == std::size_t(p.w) * p.h &&
            p.alpha[std::size_t(y) * p.w + std::size_t(x)] >= 32) return static_cast<int>(i);
    }
    return -1;
}

CutMask::CutMask(m3::ImageBitmap source) : source_(std::move(source)), image_(source_) {
    if (source_.empty() || source_.gpu_tex() || std::max(source_.width(), source_.height()) > 768)
        throw std::invalid_argument("invalid_cut_image");
    mask_.assign(std::size_t(source_.width()) * source_.height(), 255);
    const auto& rgba = source_.pixels();
    for (std::size_t i = 3; !visible_ && i < rgba.size(); i += 4) visible_ = rgba[i] != 0;
    dirty_ = false;
}

void CutMask::save(std::vector<std::uint8_t> previous) {
    if (undo_.size() == 12) undo_.erase(undo_.begin());
    undo_.push_back(std::move(previous));
}

bool CutMask::select(const CutPart& part) {
    if (!part.fits(source_.width(), source_.height()) ||
        std::none_of(part.alpha.begin(), part.alpha.end(), [](auto a) { return a != 0; })) return false;
    std::vector<std::uint8_t> next(mask_.size(), 0);
    for (int y = 0; y < part.h; ++y)
        std::copy_n(part.alpha.begin() + y * part.w, part.w,
                    next.begin() + (y + part.y) * source_.width() + part.x);
    if (next != mask_) {
        save(std::move(mask_));
        mask_ = std::move(next);
        dirty_ = shape_ = true;
    }
    return true;
}

void CutMask::begin() {
    end(true);
    before_ = mask_;
    touched_ = false;
}

void CutMask::paint(m3::Vec2 from, m3::Vec2 to, float radius, bool restore) {
    if (before_.empty() || radius <= 0 || !std::isfinite(radius) || !std::isfinite(from.x) ||
        !std::isfinite(from.y) || !std::isfinite(to.x) || !std::isfinite(to.y)) return;
    const int w = source_.width(), h = source_.height();
    const float dx = to.x - from.x, dy = to.y - from.y;
    const float len = dx * dx + dy * dy, outer = radius + .5f;
    const auto bound = [](float v, int size) { return static_cast<int>(std::clamp(v, 0.f, float(size))); };
    const int left = bound(std::min(from.x, to.x) - outer, w), right = bound(std::max(from.x, to.x) + outer + 1, w);
    const int top = bound(std::min(from.y, to.y) - outer, h), bottom = bound(std::max(from.y, to.y) + outer + 1, h);
    for (int y = top; y < bottom; ++y) {
        for (int x = left; x < right; ++x) {
            const float px = x + .5f - from.x, py = y + .5f - from.y;
            const float t = len > 0 ? std::clamp((px * dx + py * dy) / len, 0.f, 1.f) : 0;
            const float ax = px - t * dx, ay = py - t * dy;
            const auto value = static_cast<std::uint8_t>(std::lround(255 * std::clamp(outer - std::sqrt(ax * ax + ay * ay), 0.f, 1.f)));
            auto& old = mask_[y * w + x];
            const auto next = restore ? std::max(old, value) : std::min(old, static_cast<std::uint8_t>(255 - value));
            if (next == old) continue;
            old = next;
            touched_ = dirty_ = shape_ = true;
        }
    }
}

void CutMask::end(bool cancel) {
    if (before_.empty()) return;
    if (touched_) {
        if (cancel) {
            mask_ = std::move(before_);
            dirty_ = shape_ = true;
        } else save(std::move(before_));
    }
    before_.clear();
    touched_ = false;
}

void CutMask::undo() {
    end(true);
    if (undo_.empty()) return;
    mask_ = std::move(undo_.back());
    undo_.pop_back();
    dirty_ = shape_ = true;
}

void CutMask::outline(float pixels) {
    if (!std::isfinite(pixels)) return;
    pixels = std::clamp(pixels, 0.f, std::max(source_.width(), source_.height()) * .06f);
    if (width_ != pixels) { width_ = pixels; dirty_ = true; }
}

const m3::ImageBitmap& CutMask::image() {
    if (!dirty_) return image_;
    auto rgba = source_.pixels();
    if (width_ > 0 && shape_) {
        dists_ = edge_map(source_.width(), source_.height(), mask_, rgba);
        shape_ = false;
    }
    visible_ = false;
    for (std::size_t i = 0; i < mask_.size(); ++i) {
        auto* pixel = &rgba[i * 4];
        const int alpha = (pixel[3] * mask_[i] + 127) / 255;
        int edge = 0;
        if (width_ > 0 && alpha < 255) {
            const float tail = std::clamp(width_ + .5f - std::sqrt(dists_[i]), 0.f, 1.f);
            edge = static_cast<int>(std::lround((255 - alpha) * tail));
        }
        if (edge) for (int c = 0; c < 3; ++c)
            pixel[c] = (alpha * pixel[c] + edge * 255 + (alpha + edge) / 2) / (alpha + edge);
        pixel[3] = alpha + edge;
        visible_ |= pixel[3] != 0;
    }
    // The original remains a separate cached texture when the editor is cancelled.
    if (image_.identity() == source_.identity())
        image_ = m3::ImageBitmap(source_.width(), source_.height(), std::move(rgba));
    else image_ = image_.updated(std::move(rgba), true);
    dirty_ = false;
    return image_;
}

}
