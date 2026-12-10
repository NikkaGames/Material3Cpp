#pragma once

#include <m3/ui.hpp>

#include <functional>
#include <string>

namespace m3 {

struct VoiceLine {
    std::string id, author;
    int speed = 100;
    bool playing = false, loading = false;
    std::string detail = "Voice message";
};

struct VoiceBtns {
    m3::Action play, jump, stop;
    std::function<void(int)> speed;
    m3::Action hold = {};
};

struct VoiceStrip {
    m3::Content content;
    float height = 0;
};

VoiceStrip VoiceHud(const VoiceLine& line, const VoiceBtns& buttons, bool joined = false);
void PaintVoice(m3::Canvas& canvas, m3::Vec2 center, float part, m3::Color ink, float px, float scale);
void VoiceGlyph(bool playing, m3::Color ink);

} // namespace m3
