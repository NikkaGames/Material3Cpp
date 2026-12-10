#pragma once

#include <algorithm>
#include <cmath>
#include <stdexcept>

namespace m3 {

class Bezier {
public:
    Bezier(float x1, float y1, float x2, float y2)
        : ax(x1), ay(y1), bx(x2), by(y2) {
        if (!std::isfinite(x1) || !std::isfinite(y1) || !std::isfinite(x2)
            || !std::isfinite(y2) || x1 < 0 || x1 > 1 || x2 < 0 || x2 > 1)
            throw std::invalid_argument("Invalid cubic Bezier controls");
    }
    float operator()(float time) const {
        if (!std::isfinite(time)) throw std::invalid_argument("Invalid motion time");
        if (time <= 0) return 0;
        if (time >= 1) return 1;
        float lo = 0, hi = 1, t = time;
        for (int i = 0; i < 24; ++i) {
            float x = curve(t, ax, bx);
            if (std::abs(x - time) < 1e-6f) break;
            if (x < time) lo = t; else hi = t;
            t = (lo + hi) * .5f;
        }
        return curve(t, ay, by);
    }
private:
    static float curve(float t, float a, float b) {
        float u = 1 - t;
        return 3 * u * u * t * a + 3 * u * t * t * b + t * t * t;
    }
    float ax, ay, bx, by;
};

namespace easing {
inline float standard(float t) { return Bezier(.2f, 0, 0, 1)(t); }
inline float decel(float t) { return Bezier(.1f, .7f, .1f, 1)(t); }
inline float accel(float t) { return Bezier(.3f, 0, .8f, .2f)(t); }
inline float legacy(float t) { return Bezier(.4f, 0, .2f, 1)(t); }
inline float emph(float t) {
    // Material's emphasized path has two cubics joined at (0.166666, 0.4).
    constexpr float split = .166666f;
    if (t <= split) return .4f * Bezier(.05f / split, 0, .133333f / split, .15f)(t / split);
    return .4f + .6f * Bezier((.208333f - split) / (1 - split), .7f,
                             (.25f - split) / (1 - split), 1)((t - split) / (1 - split));
}
} // namespace easing

// Unit mass; exact damped-oscillator integration preserves momentum on retarget.
class Spring {
public:
    explicit Spring(double value = 0, double stiffness = 400, double damping = .8)
        : pos(value), goal(value), omega(std::sqrt(stiffness)), ratio(damping) {
        if (!std::isfinite(value) || !std::isfinite(stiffness) || stiffness <= 0
            || !std::isfinite(damping) || damping <= 0)
            throw std::invalid_argument("Invalid spring parameters");
    }
    void target(double value) {
        if (!std::isfinite(value)) throw std::invalid_argument("Invalid spring target");
        goal = value;
    }
    void snap(double value) {
        target(value);
        pos = value;
        speed = 0;
    }
    void release(double value, double velocity) {
        snap(value);
        if (!std::isfinite(velocity)) throw std::invalid_argument("Invalid spring velocity");
        speed = velocity;
    }
    bool advance(double dt) {
        if (!std::isfinite(dt) || dt < 0) throw std::invalid_argument("Invalid spring delta");
        double x = pos - goal;
        if (dt > 0) {
            if (ratio < 1 - 1e-6) {
                double decay = ratio * omega;
                double freq = omega * std::sqrt(1 - ratio * ratio);
                double a = x, b = (speed + decay * x) / freq;
                double co = std::cos(freq * dt), si = std::sin(freq * dt);
                double env = std::exp(-decay * dt);
                x = env * (a * co + b * si);
                speed = env * ((b * freq - decay * a) * co
                               - (a * freq + decay * b) * si);
            } else if (ratio > 1 + 1e-6) {
                double root = std::sqrt(ratio * ratio - 1);
                // The reciprocal form avoids cancellation for large damping.
                double r1 = -omega / (ratio + root), r2 = -omega * (ratio + root);
                double a = (speed - r2 * x) / (r1 - r2), b = x - a;
                double e1 = std::exp(r1 * dt), e2 = std::exp(r2 * dt);
                x = a * e1 + b * e2;
                speed = r1 * a * e1 + r2 * b * e2;
            } else {
                double a = x, b = speed + omega * x;
                double env = std::exp(-omega * dt);
                x = (a + b * dt) * env;
                speed = (b - omega * (a + b * dt)) * env;
            }
        }
        pos = goal + x;
        if (std::abs(x) < .001 && std::abs(speed) < .01) {
            pos = goal;
            speed = 0;
            return false;
        }
        return true;
    }
    double value() const { return pos; }
    double velocity() const { return speed; }
private:
    double pos, goal, omega, ratio;
    double speed = 0;
};

} // namespace m3
