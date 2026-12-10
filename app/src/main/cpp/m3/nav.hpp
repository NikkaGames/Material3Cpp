#pragma once

#include <m3/ui.hpp>
#include <cstdint>
#include <string_view>
#include <vector>

namespace m3 {

struct NavEntry {
    std::uint64_t id;
    std::string route;
};

enum class NavStyle { Axis, Fade, Window, Slide, PagerNext, PagerPrev, Push, Panel, PanelSwap, Search, BackDrag };

inline const auto LocalSwipeStart = compositionLocalOf(160.f * .4f / 2.54f);

struct NavPage {
    std::string_view from, to;
    float part = 0;
};

// An activity here is a C++ scene. The host owns its OS window and lifecycle.
class NavController {
public:
    explicit NavController(std::string start, NavStyle motion = NavStyle::Axis);
    void onChange(Action action);
    void navigate(std::string route);
    void navigate(std::string route, NavStyle style);
    void replace(std::string route);
    void replace(std::string route, NavStyle motion, bool reverse = false);
    bool retarget(std::string route);
    void reset(std::string route, NavStyle style = NavStyle::Fade);
    bool popBackStack();
    bool popBackStack(const std::string& route);
    bool popBackStack(const std::string& route, NavStyle style);
    void page_drag(std::string route, NavStyle style, float part);
    void page_stop();
    bool page_live() const;
    void back_drag(float part);
    bool back_live() const;
    bool back_motion() const;
    NavPage page_view() const;
    NavPage panel_view() const;
    NavPage search_view() const;
    bool tick(double seconds);
    void settle();
    const NavEntry& current() const;
    const std::vector<NavEntry>& entries() const;
    bool running() const;
    float progress() const;
private:
    friend void NavHost(NavController&, const Modifier&,
                        const std::function<void(const NavEntry&)>&);
    friend void NavTitle(NavController&, const Modifier&,
                         const std::function<void(const NavEntry&)>&);
    void begin(NavStyle style, bool backward);
    void change();
    void sync();
    bool advance(double seconds, bool invalidate);
    float page_part() const;
    float search_part() const;
    detail::LayerPlacement placement(std::uint64_t id, double seconds);
    void layer(const NavEntry& entry, const Modifier& modifier, const Content& content,
               Alignment alignment);
    std::vector<NavEntry> stack;
    NavEntry leaving{0, {}};
    NavEntry preview{0, {}};
    Action notify;
    std::weak_ptr<detail::Signal> signal;
    std::uint64_t next_id = 1;
    double clock = 0, started = 0;
    float phase = 1;
    float page_pos = 0;
    float find_start = 0;
    NavStyle style = NavStyle::Axis;
    NavStyle motion;
    bool reverse = false, pending = false, has_time = false, page_back = false;
};

// Only the current and exiting scenes compose during a transition. Earlier
// back-stack scenes retain remembered state while their effects are suspended.
void NavHost(NavController& controller, const Modifier& modifier,
             const std::function<void(const NavEntry&)>& content);
Gestures BackSwipe(NavController& nav, Engine& ui, float threshold, const Action& close, bool reduced);
// App bar content samples the same transition as the scene.
void NavTitle(NavController& controller, const Modifier& modifier,
              const std::function<void(const NavEntry&)>& content);

} // namespace m3
