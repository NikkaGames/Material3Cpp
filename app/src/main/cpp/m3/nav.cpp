#include <m3/nav.hpp>
#include <m3/motion.hpp>
#include <cmath>
#include <stdexcept>

namespace m3 {
namespace {
constexpr double scene_time = .3;
constexpr float scene_shift = 30.f;
constexpr double window_time = .15;
constexpr float window_shift = .2f;
constexpr double slide_time = .26;
constexpr double pager_time = .54;
constexpr double panel_time = .25;
constexpr double panel_delay = .05;
constexpr double swap_time = .5;
constexpr double find_time = .2;
constexpr double find_delay = .02;

bool paging(NavStyle style) {
    return style == NavStyle::PagerNext || style == NavStyle::PagerPrev;
}

bool layered(NavStyle style) {
    return style == NavStyle::Window || style == NavStyle::Slide || style == NavStyle::Push ||
        style == NavStyle::Panel || style == NavStyle::PanelSwap || style == NavStyle::Search ||
        style == NavStyle::BackDrag || paging(style);
}
}

NavController::NavController(std::string start, NavStyle motion) : motion(motion) {
    if (start.empty()) throw std::invalid_argument("An initial route is required");
    stack.push_back({next_id++, std::move(start)});
}

void NavController::onChange(Action action) { notify = std::move(action); }
void NavController::change() {
    if (auto live = signal.lock()) {
        live->dirty = true;
        live->only_scroll = false;
    }
    if (notify) notify();
}

void NavController::begin(NavStyle motion, bool backward) {
    if (motion == NavStyle::Search)
        find_start = style == NavStyle::Search && running() ? search_part() : backward ? 1.f : 0.f;
    if (!page_live() || motion != style || preview.id != current().id) page_pos = 0;
    preview = {0, {}};
    page_back = false;
    phase = 0;
    style = motion;
    reverse = backward;
    pending = true;
    change();
}

void NavController::navigate(std::string route) {
    navigate(std::move(route), motion);
}

void NavController::navigate(std::string route, NavStyle motion) {
    if (route.empty()) throw std::invalid_argument("An empty route cannot be opened");
    leaving = stack.back();
    const auto id = page_live() && motion == style && preview.route == route ? preview.id : next_id++;
    stack.push_back({id, std::move(route)});
    begin(motion, false);
}

void NavController::replace(std::string route) {
    replace(std::move(route), motion);
}

void NavController::replace(std::string route, NavStyle motion, bool reverse) {
    if (route.empty()) throw std::invalid_argument("An empty route cannot be opened");
    leaving = std::move(stack.back());
    stack.back() = {next_id++, std::move(route)};
    begin(motion, reverse);
}

bool NavController::retarget(std::string route) {
    if (route.empty() || route == current().route || running()) return false;
    stack.back().route = std::move(route);
    change();
    return true;
}

void NavController::reset(std::string route, NavStyle motion) {
    if (route.empty()) throw std::invalid_argument("An empty route cannot be opened");
    leaving = stack.back();
    // Fresh scene identity prevents remembered state from crossing accounts.
    stack.assign(1, NavEntry{next_id++, std::move(route)});
    begin(motion, true);
}

bool NavController::popBackStack() {
    if (stack.size() <= 1) return false;
    leaving = stack.back();
    stack.pop_back();
    begin(motion, true);
    return true;
}

bool NavController::popBackStack(const std::string& route) {
    return popBackStack(route, motion);
}

bool NavController::popBackStack(const std::string& route, NavStyle motion) {
    auto entry = std::find_if(stack.rbegin(), stack.rend(), [&](const NavEntry& value) {
        return value.route == route;
    });
    if (entry == stack.rend() || entry == stack.rbegin()) return false;
    leaving = stack.back();
    stack.erase(entry.base(), stack.end());
    begin(motion, true);
    return true;
}

void NavController::page_drag(std::string route, NavStyle motion, float part) {
    const bool catch_up = phase < 1 && paging(motion) && paging(style);
    if ((phase < 1 && !catch_up) || (!paging(motion) && motion != NavStyle::Panel) || !std::isfinite(part)) return;
    const float position = std::clamp(part, 0.f, 1.f);
    if (route.empty() || route == current().route) {
        if (!page_live()) return;
        page_pos = 0;
    } else {
        if (catch_up) {
            if (leaving.route == route) preview = std::move(leaving);
            leaving = {0, {}};
            phase = 1;
            pending = page_back = false;
        }
        if (preview.route != route) {
            const auto entry = std::find_if(stack.rbegin(), stack.rend(), [&](const NavEntry& item) {
                return item.route == route;
            });
            preview = entry == stack.rend() ? NavEntry{next_id++, std::move(route)} : *entry;
        }
        style = motion;
        page_pos = position;
    }
    change();
}

void NavController::page_stop() {
    if (!page_live()) return;
    if (page_pos <= 0) { settle(); return; }
    page_back = true;
    phase = 0;
    pending = true;
    change();
}

bool NavController::page_live() const { return preview.id != 0 && !page_back; }

void NavController::back_drag(float part) {
    if (stack.size() < 2 || !std::isfinite(part) || (running() && !back_live())) return;
    if (!back_live()) {
        preview = stack[stack.size() - 2];
        style = NavStyle::BackDrag;
        reverse = true;
    }
    page_pos = std::clamp(part, 0.f, 1.f);
    change();
}

bool NavController::back_live() const { return style == NavStyle::BackDrag && page_live(); }
bool NavController::back_motion() const { return style == NavStyle::BackDrag && running(); }

float NavController::page_part() const {
    if (page_live()) return page_pos;
    const float t = style == NavStyle::BackDrag ? .5f - .5f * std::cos(phase * 3.14159265f) :
        Bezier(.23f, 1, .32f, 1)(phase);
    return page_back ? page_pos * (1 - t) : page_pos + (1 - page_pos) * t;
}

NavPage NavController::page_view() const {
    if (!paging(style) || !running()) return {};
    if (preview.id) return {current().route, preview.route, page_part()};
    return {leaving.route, current().route, page_part()};
}

NavPage NavController::panel_view() const {
    if (!running() || (style != NavStyle::Panel && style != NavStyle::PanelSwap)) return {};
    if (auto live = signal.lock(); live && !page_live()) live->recompose_on_frame = true;
    if (style == NavStyle::PanelSwap) {
        // The panel replacement uses a critically damped spring with stiffness 400.
        const float t = 20.f * static_cast<float>(swap_time) * phase;
        return {leaving.route, current().route, 1.f - (1.f + t) * std::exp(-t)};
    }
    const float delay = reverse || page_back ? 0.f : static_cast<float>(panel_delay / (panel_time + panel_delay));
    const float elapsed = std::max(0.f, (phase - delay) / (1.f - delay));
    const float eased = Bezier(.25f, .1f, .25f, 1.f)(elapsed);
    if (preview.id) return {preview.route, current().route, 1 - page_pos * (page_back ? 1 - eased : 1.f)};
    return {leaving.route, current().route, page_pos + (1 - page_pos) * eased};
}

float NavController::search_part() const {
    const float delay = reverse ? static_cast<float>(find_delay / find_time) : 0.f;
    const float progress = Bezier(0, 0, .58f, 1)(std::max(0.f, (phase - delay) / (1 - delay)));
    return find_start + ((reverse ? 0.f : 1.f) - find_start) * progress;
}

NavPage NavController::search_view() const {
    if (style != NavStyle::Search || !running()) return {};
    if (auto live = signal.lock()) live->recompose_on_frame = true;
    return {leaving.route, current().route, search_part()};
}

bool NavController::tick(double seconds) {
    return advance(seconds, true);
}

bool NavController::advance(double seconds, bool invalidate) {
    if (!std::isfinite(seconds) || seconds < 0 || (has_time && seconds < clock))
        throw std::invalid_argument("Navigation needs a monotonic clock");
    clock = seconds;
    has_time = true;
    if (pending) {
        started = seconds;
        pending = false;
    }
    if (phase < 1) {
        const double duration = style == NavStyle::BackDrag ?
            (page_back ? std::max(.12, .32 * page_pos) : std::max(.05, .20 * (1 - page_pos))) :
            paging(style) ? (page_pos > 0 ? slide_time : pager_time) :
            style == NavStyle::Panel ? panel_time + (reverse || page_back ? 0 : panel_delay) :
            style == NavStyle::PanelSwap ? swap_time :
            style == NavStyle::Search ? find_time :
            style == NavStyle::Slide ? slide_time :
            (style == NavStyle::Window || style == NavStyle::Push) ? window_time : scene_time;
        phase = std::min(1.f, static_cast<float>((seconds - started) / duration));
        if (phase == 1) {
            leaving = {0, {}};
            preview = {0, {}};
            page_pos = 0;
            page_back = false;
        }
        if (invalidate || phase == 1) change();
        else if (notify) notify();
    }
    return phase < 1;
}

void NavController::settle() {
    phase = 1;
    pending = false;
    leaving = {0, {}};
    preview = {0, {}};
    page_pos = 0;
    page_back = false;
    change();
}

const NavEntry& NavController::current() const { return stack.back(); }
const std::vector<NavEntry>& NavController::entries() const { return stack; }
bool NavController::running() const { return phase < 1 || preview.id != 0; }
float NavController::progress() const { return phase; }

void NavController::sync() {
    signal = detail::compositionSignal();
    double time = detail::frameTime();
    if (!has_time || time != clock || pending) advance(time, false);
}

detail::LayerPlacement NavController::placement(std::uint64_t id, double seconds) {
    if (seconds != clock || pending) advance(seconds, false);
    const bool active = id == current().id;
    const bool exiting = id == leaving.id;
    if (style == NavStyle::Panel || style == NavStyle::PanelSwap || style == NavStyle::Search) return {0, 1.f, running()};
    if (style == NavStyle::BackDrag) {
        const bool front = preview.id ? active : exiting;
        const float part = page_part();
        return {front ? part : 0.f, 1.f, phase < 1, 0,
            front ? 0.f : (120.f / 255.f) * std::min(.8f, 1 - part)};
    }
    if (paging(style)) {
        const float dir = style == NavStyle::PagerNext ? 1.f : -1.f;
        const float t = page_part();
        const bool enter = preview.id ? id == preview.id : active;
        return {dir * (enter ? 1 - t : -t), 1.f, phase < 1};
    }
    if (style == NavStyle::Slide) {
        const bool front = reverse ? exiting : active;
        const float t = easing::emph(phase);
        return {front ? (reverse ? t : 1 - t) : 0.f, 1.f, running()};
    }
    if (style == NavStyle::Window) {
        const bool front = reverse ? exiting : active;
        // Use the same easing curve for the window offset and opacity.
        const float t = Bezier(.15f, 0, .25f, 1)(phase);
        const float alpha = front ? (reverse ? 1 - t : t) : 1.f;
        return {front ? window_shift * (1 - alpha) : 0.f, alpha, running()};
    }
    if (style == NavStyle::Push) {
        const bool front = reverse ? exiting : active;
        const auto t = 1.f - phase;
        const float fade = t * t * t;
        const float alpha = front ? (reverse ? fade : 1.f - fade) : 1.f;
        return {0.f, alpha, running(), front ? 48.f * (1.f - alpha) : 0.f};
    }
    const float fade = easing::standard(phase);
    float alpha = active ? fade : (exiting ? 1 - fade : 0);
    float shift = 0;
    if (style == NavStyle::Axis) {
        float dir = reverse ? -1.f : 1.f;
        float eased = easing::emph(phase);
        shift = dir * scene_shift * (active ? 1 - eased : -eased);
    }
    return {shift, alpha, running()};
}

void NavController::layer(const NavEntry& entry, const Modifier& modifier, const Content& content,
                          Alignment alignment) {
    const auto box = modifier.fillMaxSize().input(entry.id == current().id &&
        (!running() || page_live() || (style == NavStyle::Search && !reverse)));
    if (!running()) {
        Box(box, content, alignment);
        return;
    }
    // Outgoing content can still update during the fade. Its lists only need
    // enough rows to cover the viewport and any overlaid bars.
    // A panel exposes the scene below and samples it for toolbar blur.
    const bool stage = layered(style) && style != NavStyle::Panel && style != NavStyle::PanelSwap && style != NavStyle::Search;
    detail::movingBox(box, content, alignment,
        [this, id = entry.id](double seconds) { return placement(id, seconds); },
        entry.id == current().id, stage);
}

void NavHost(NavController& nav, const Modifier& modifier,
             const std::function<void(const NavEntry&)>& content) {
    nav.sync();
    Box(modifier.clip(), [&] {
        auto paint = [&](const NavEntry& entry) {
            key("route_" + std::to_string(entry.id), [&] {
                nav.layer(entry, Modifier{}.key("scene"), [&] { content(entry); }, Alignment::TopStart);
            });
        };
        for (const auto& entry : nav.stack)
            if (entry.id != nav.current().id && entry.id != nav.leaving.id && entry.id != nav.preview.id)
                key("route_" + std::to_string(entry.id), [] { detail::retainScope(); });
        if (nav.preview.id) {
            if (nav.style == NavStyle::Panel || nav.style == NavStyle::BackDrag) {
                paint(nav.preview);
                paint(nav.current());
            } else {
                paint(nav.current());
                paint(nav.preview);
            }
            return;
        }
        const bool closing = layered(nav.style) && nav.reverse;
        if (nav.leaving.id != 0 && !closing) paint(nav.leaving);
        paint(nav.current());
        if (nav.leaving.id != 0 && closing) paint(nav.leaving);
    });
}

void NavTitle(NavController& nav, const Modifier& modifier,
              const std::function<void(const NavEntry&)>& content) {
    nav.sync();
    Box(modifier.clip(), [&] {
        auto paint = [&](const NavEntry& entry) {
            key("title_" + std::to_string(entry.id), [&] {
                nav.layer(entry, {}, [&] { content(entry); }, Alignment::CenterStart);
            });
        };
        if (nav.preview.id) {
            if (nav.style == NavStyle::BackDrag) {
                paint(nav.preview);
                paint(nav.current());
            } else {
                paint(nav.current());
                paint(nav.preview);
            }
            return;
        }
        const bool closing = layered(nav.style) && nav.reverse;
        if (nav.leaving.id != 0 && !closing) paint(nav.leaving);
        paint(nav.current());
        if (nav.leaving.id != 0 && closing) paint(nav.leaving);
    });
}

Gestures BackSwipe(NavController& nav, Engine& ui, float threshold, const Action& close, bool reduced) {
    struct Pull {
        std::optional<float> origin;
        float part = 0;
        bool local = false;
    };
    const auto pull = remember("back_pull", [] { return std::make_shared<Pull>(); }).get();
    const auto scene = nav.current().id;
    const float width = std::max(1.f, windowSize().w), scale = density();
    Gestures touch;
    touch.drag_from = [&nav, pull, scene](TouchAt) {
        if (scene != nav.current().id || nav.running() || nav.entries().size() < 2) return false;
        *pull = {};
        return true;
    };
    touch.drag_when = [threshold](Vec2 move) {
        return move.x >= threshold && move.x > 3 * std::abs(move.y);
    };
    touch.drag_fling = [scale](Vec2 velocity) {
        return velocity.x * scale >= 3500 && velocity.x > std::abs(velocity.y);
    };
    touch.drag = [&nav, &ui, pull, scene, width](float dx) {
        if (nav.current().id != scene || (nav.running() && !nav.back_live())) return;
        if (!pull->origin) {
            pull->origin = dx;
            pull->local = ui.localBack();
            if (!pull->local) ui.clearFocus();
        }
        pull->part = std::clamp((dx - *pull->origin) / width, 0.f, 1.f);
        if (!pull->local) nav.back_drag(pull->part);
    };
    touch.pan_end = [&nav, &ui, pull, scene, scale, close, reduced](bool cancel, float vx) {
        if (!pull->origin || nav.current().id != scene) return;
        const bool commit = !cancel && (pull->part >= 1.f / 3.f || vx * scale >= 3500);
        if (commit) {
            if (pull->local) ui.back();
            else if (nav.back_live() && close) close();
        }
        if (nav.back_live()) nav.page_stop();
        if (reduced && nav.back_motion()) nav.settle();
        *pull = {};
    };
    return touch;
}

} // namespace m3
