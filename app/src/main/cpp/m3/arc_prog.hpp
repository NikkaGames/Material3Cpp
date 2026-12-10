#pragma once

#include <algorithm>

namespace m3::detail {

class ArcProg {
public:
    float value() const { return shown; }
    bool moving() const { return shown != goal; }

    void snap(float part) {
        shown = from = goal = part;
        elapsed = 0;
    }

    bool aim(float part) {
        if (goal == part) return false;
        from = shown = std::min(shown, part);
        goal = part;
        elapsed = 0;
        return true;
    }

    void advance(double dt) {
        if (!moving()) return;
        constexpr double span = .2;
        // Keep the arc continuous after a skipped frame or resume.
        elapsed = std::min(span, elapsed + std::clamp(dt, 0., .017));
        const float rest = static_cast<float>(1 - elapsed / span);
        shown = goal + (from - goal) * rest * rest;
    }

private:
    float shown = 0, from = 0, goal = 0;
    double elapsed = 0;
};

} // namespace m3::detail
