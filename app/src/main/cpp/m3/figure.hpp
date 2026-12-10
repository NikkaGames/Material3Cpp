#pragma once

#include <m3/ink.hpp>

namespace m3 {

enum class FigGrip { Move, Radius, Rotate, TL, TR, BR, BL, Tip, Bend, Tail, Head };

struct FigDrag {
    InkGeom from;
    FigGrip grip;
    m3::Vec2 offset, start;
};

InkGeom new_fig(InkFig kind, m3::Size photo, float density, bool fill);
std::optional<FigDrag> grab_fig(const InkGeom& shape, m3::Rect photo, m3::Vec2 at, float width);
void move_fig(InkGeom& shape, const FigDrag& drag, m3::Rect photo, m3::Vec2 at);
void fig_dots(m3::Canvas& canvas, const InkGeom& shape, m3::Rect photo, float alpha);
void fig_icon(m3::Canvas& canvas, m3::Rect box, InkFig kind, float fill, m3::Color color);

} // namespace m3
