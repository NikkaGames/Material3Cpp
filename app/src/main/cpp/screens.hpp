#pragma once

#include "assets.hpp"
#include "media_ops.hpp"
#include <m3/ui.hpp>

namespace demo {

constexpr m3::Color inherit{0, 0, 0, -1};

std::uint32_t SeedColor(int index);
void SettingLabel(const std::string& title, const std::string& detail);
void Cards(int count);
void HomeScreen(const m3::State<int>& seed, const m3::State<bool>& dark,
                const m3::State<bool>& reduce, const m3::ScrollState& scroll,
                const m3::Action& open);
void MotionScreen(bool reduce, const m3::ScrollState& scroll);
void ComponentsScreen(const m3::ScrollState& scroll, bool reduce);
void Showcase(const m3::ScrollState& scroll, bool reduced, m3::Insets safe, const AssetRead& read,
              const m3::Action& blur, const MediaOps& media = {});
void MediaPane(const m3::ScrollState& scroll, const AssetRead& read, bool reduced, m3::Insets safe,
               const MediaOps& media, const m3::Action& blur);

} // namespace demo
