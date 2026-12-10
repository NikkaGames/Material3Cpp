#pragma once

#include <m3/ui.hpp>

#include <cmath>
#include <cstddef>
#include <optional>
#include <utility>

namespace demo {

struct PicPt {
    int id = -1;
    m3::Vec2 at;
};

class PicPin {
public:
    bool active() const { return first >= 0; }
    m3::Vec2 center() const { return last.at; }

    bool begin(PicPt a, PicPt b) {
        if (a.id < 0 || b.id < 0 || a.id == b.id) return false;
        const auto sample = place(a, b);
        if (sample.span <= min_span) return false;
        first = a.id;
        next = b.id;
        last = sample;
        return true;
    }

    template<class Point>
    std::optional<m3::TransformAt> move(std::size_t count, const Point& point) {
        const auto a = find(count, count, first, point);
        const auto b = find(count, count, next, point);
        if (a.id < 0 || (next >= 0 && b.id < 0)) return {};
        const auto now = place(a, b);
        m3::TransformAt sample{now.at, {now.at.x - last.at.x, now.at.y - last.at.y}};
        sample.fingers = next >= 0 ? 2 : 1;
        if (now.span > min_span && last.span > min_span) {
            sample.scale = now.span / last.span;
            sample.radians = std::remainder(now.angle - last.angle, 6.28318530718f);
        }
        last = now;
        if (sample.shift.x == 0 && sample.shift.y == 0 && sample.scale == 1 && sample.radians == 0) return {};
        return sample;
    }

    template<class Point>
    std::optional<m3::TransformAt> rebase(std::size_t count, std::size_t skip, const Point& point) {
        auto a = find(count, skip, first, point);
        auto b = find(count, skip, next, point);
        if (a.id < 0) a = std::exchange(b, {});
        for (std::size_t i = 0; i < count && b.id < 0; ++i) {
            if (i == skip) continue;
            const auto other = point(i);
            if (a.id < 0) a = other;
            else if (a.id != other.id) b = other;
        }
        if (a.id < 0 || (a.id == first && b.id == next)) return {};
        first = a.id;
        next = b.id;
        last = place(a, b);
        m3::TransformAt sample{last.at, {}};
        sample.fingers = next >= 0 ? 2 : 1;
        return sample;
    }

private:
    static constexpr float min_span = .02f;

    struct Sample {
        m3::Vec2 at;
        float span = 0, angle = 0;
    } last{};
    int first = -1, next = -1;

    static Sample place(PicPt a, PicPt b) {
        if (b.id < 0) return {a.at};
        const auto dx = b.at.x - a.at.x, dy = b.at.y - a.at.y;
        return {{a.at.x + dx * .5f, a.at.y + dy * .5f}, std::hypot(dx, dy), std::atan2(dy, dx)};
    }

    template<class Point>
    static PicPt find(std::size_t count, std::size_t skip, int key, const Point& point) {
        if (key < 0) return {};
        for (std::size_t i = 0; i < count; ++i) {
            if (i == skip) continue;
            const auto found = point(i);
            if (found.id == key) return found;
        }
        return {};
    }
};

} // namespace demo
