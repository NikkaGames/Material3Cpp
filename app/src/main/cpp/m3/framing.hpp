#pragma once

#include <m3/ui.hpp>

namespace m3 {

struct CropPose {
    // Offset from the canvas center in units of its side. Zoom 1 fits the full source.
    float x = 0, y = 0, zoom = 1;

    bool operator==(const CropPose& other) const {
        return x == other.x && y == other.y && zoom == other.zoom;
    }
};

m3::Rect maker_box(const m3::ImageBitmap& photo, const CropPose& pose, m3::Rect box);
void MakerCanvas(m3::ImageBitmap photo, m3::State<CropPose> pose, float side, bool enabled, float checker = 1.f);
void MakerCanvas(m3::ImageBitmap photo, m3::State<CropPose> pose, float side, bool enabled, float checker,
                 m3::Gestures tools);
m3::ImageBitmap crop_pack(const m3::ImageBitmap& photo, const CropPose& pose, bool emoji,
                          const std::function<bool()>& stop, bool keep_board = false);

} // namespace m3
