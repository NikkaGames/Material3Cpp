#pragma once

#include <cmath>
#include <optional>
#include <stdexcept>

namespace m3 {

enum class Easing { Linear, Standard, Decelerate, Accelerate, Legacy, Emphasized, OutSlow, QuinticOut, Ease, QuintOut, EaseOut, SineInOut, Overshoot };
inline constexpr Easing FastOutSlowInEasing = Easing::Legacy;
inline constexpr Easing LinearOutSlowInEasing = Easing::OutSlow;
inline constexpr Easing FastOutLinearInEasing = Easing::Accelerate;
struct TweenSpec {
    float duration_seconds = .3f;
    Easing easing = Easing::Standard;
};

struct VisibilityChannel {
    float from = 0;
    float to = 1;
    TweenSpec spec{.2f, Easing::Standard};
    bool bottom = false;
};

// Transition descriptions can be combined with operator+; the final channel
// for any property wins, matching the usual fade + size + slide composition.
struct VisibilityTransition {
    std::optional<VisibilityChannel> alpha;
    std::optional<VisibilityChannel> height;
    std::optional<VisibilityChannel> slide_y;
    std::optional<VisibilityChannel> scale;

    VisibilityTransition& operator+=(const VisibilityTransition& other) {
        if (other.alpha) alpha = other.alpha;
        if (other.height) height = other.height;
        if (other.slide_y) slide_y = other.slide_y;
        if (other.scale) scale = other.scale;
        return *this;
    }
};

inline VisibilityTransition operator+(VisibilityTransition a, const VisibilityTransition& b) {
    return a += b;
}

inline VisibilityChannel visibilityChannel(float from, float to, TweenSpec spec) {
    if (!std::isfinite(from) || !std::isfinite(to) ||
        !std::isfinite(spec.duration_seconds) || spec.duration_seconds < 0 ||
        static_cast<unsigned>(spec.easing) > static_cast<unsigned>(Easing::Overshoot))
        throw std::invalid_argument("invalid visibility transition channel");
    return {from, to, spec};
}

inline TweenSpec visibilityTween(float duration) { return {duration, Easing::Standard}; }
inline TweenSpec tween(int duration_millis, Easing curve = Easing::Legacy) {
    if (duration_millis < 0) throw std::invalid_argument("negative tween duration");
    return {duration_millis / 1000.f, curve};
}
inline TweenSpec tween() { return {.3f, Easing::Legacy}; }
inline TweenSpec tween(float duration_seconds, Easing curve = Easing::Standard) {
    if (!std::isfinite(duration_seconds) || duration_seconds < 0)
        throw std::invalid_argument("invalid tween duration");
    return {duration_seconds, curve};
}
inline TweenSpec tween(double duration_seconds, Easing curve = Easing::Standard) {
    if (!std::isfinite(duration_seconds) || duration_seconds < 0 || duration_seconds > 1e6)
        throw std::invalid_argument("invalid tween duration");
    return {static_cast<float>(duration_seconds), curve};
}
inline VisibilityTransition fadeIn(TweenSpec spec = visibilityTween(.2f)) {
    VisibilityTransition result; result.alpha = visibilityChannel(0, 1, spec); return result;
}
inline VisibilityTransition fadeIn(float initial_alpha, TweenSpec spec = visibilityTween(.2f)) {
    if (!std::isfinite(initial_alpha) || initial_alpha < 0 || initial_alpha > 1)
        throw std::invalid_argument("invalid fade alpha");
    VisibilityTransition result; result.alpha = visibilityChannel(initial_alpha, 1, spec); return result;
}
inline VisibilityTransition fadeOut(TweenSpec spec = visibilityTween(.15f)) {
    VisibilityTransition result; result.alpha = visibilityChannel(1, 0, spec); return result;
}
inline VisibilityTransition fadeOut(float target_alpha, TweenSpec spec = visibilityTween(.15f)) {
    if (!std::isfinite(target_alpha) || target_alpha < 0 || target_alpha > 1)
        throw std::invalid_argument("invalid fade alpha");
    VisibilityTransition result; result.alpha = visibilityChannel(1, target_alpha, spec); return result;
}
inline VisibilityTransition expandVertically(TweenSpec spec = visibilityTween(.2f), bool from_bot = false) {
    VisibilityTransition result;
    result.height = visibilityChannel(0, 1, spec);
    result.height->bottom = from_bot;
    return result;
}
inline VisibilityTransition shrinkVertically(TweenSpec spec = visibilityTween(.2f)) {
    VisibilityTransition result; result.height = visibilityChannel(1, 0, spec); return result;
}
inline VisibilityTransition slideInVertically(float fraction = .25f, TweenSpec spec = visibilityTween(.2f)) {
    VisibilityTransition result; result.slide_y = visibilityChannel(fraction, 0, spec); return result;
}
inline VisibilityTransition slideOutVertically(float fraction = .25f, TweenSpec spec = visibilityTween(.2f)) {
    VisibilityTransition result; result.slide_y = visibilityChannel(0, fraction, spec); return result;
}
inline VisibilityTransition slideInVertically(TweenSpec spec) {
    return slideInVertically(.25f, spec);
}
inline VisibilityTransition slideOutVertically(TweenSpec spec) {
    return slideOutVertically(.25f, spec);
}
inline VisibilityTransition scaleIn(float initial = .95f, TweenSpec spec = visibilityTween(.2f)) {
    if (!std::isfinite(initial) || initial < 0)
        throw std::invalid_argument("invalid visibility scale");
    VisibilityTransition result; result.scale = visibilityChannel(initial, 1, spec); return result;
}
inline VisibilityTransition scaleOut(float target = .95f, TweenSpec spec = visibilityTween(.15f)) {
    if (!std::isfinite(target) || target < 0)
        throw std::invalid_argument("invalid visibility scale");
    VisibilityTransition result; result.scale = visibilityChannel(1, target, spec); return result;
}
inline VisibilityTransition scaleIn(TweenSpec spec) { return scaleIn(.95f, spec); }
inline VisibilityTransition scaleOut(TweenSpec spec) { return scaleOut(.95f, spec); }
namespace EnterTransition {
inline VisibilityTransition None() { return {}; }
}
namespace ExitTransition {
inline VisibilityTransition None() { return {}; }
}

} // namespace m3
