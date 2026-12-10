#pragma once

#include <m3/draw_tween.hpp>
#include <m3/ui.hpp>

namespace m3 {

struct HazeArt {
    ImageBitmap noise, lens, cross;
};
inline const auto LocalHazeArt = compositionLocalOf(HazeArt{});

void HomeHaze(float height);
void HazeBar(const m3::Modifier& mod, m3::Color base, float ramp, const m3::Content& content);
void HazeBar(const m3::Modifier& mod, m3::Color base, m3::DrawFloat ramp, const m3::Content& content);
void HazePanel(const m3::Modifier& mod, m3::Color base, const m3::Content& content);
void FindFace(const m3::Modifier& mod, float glass, const m3::Content& content);
void FindLens(const m3::Modifier& mod = {});
void FindCross(float part, const m3::Modifier& mod = {});

} // namespace m3
