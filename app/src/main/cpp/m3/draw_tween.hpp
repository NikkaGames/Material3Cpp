#pragma once

#include <m3/animation.hpp>

#include <memory>
#include <string>

namespace m3 {

struct DrawFloat {
    float target;
    // Nonempty while the frame clock is advancing the paint value.
    std::shared_ptr<const float> live;
};

DrawFloat draw_tween(float target, const std::string& key, TweenSpec spec);

} // namespace m3
