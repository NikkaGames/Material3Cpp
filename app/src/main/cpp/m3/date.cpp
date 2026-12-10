#include <m3/date.hpp>
#include <m3/components.hpp>
#include <m3/motion.hpp>

#include <algorithm>
#include <cmath>
#include <ctime>

namespace m3 {
namespace {

std::tm local_tm(std::time_t when) {
    std::tm out{};
    localtime_r(&when, &out);
    return out;
}

std::time_t set_time(std::tm today, int day, int hour, int minute) {
    today.tm_mday += day;
    today.tm_hour = hour;
    today.tm_min = minute;
    today.tm_sec = 0;
    today.tm_isdst = -1;
    return std::mktime(&today);
}

std::string date_txt(std::time_t when, const char* fmt) {
    const auto date = local_tm(when);
    char text[80];
    return std::strftime(text, sizeof(text), fmt, &date) ? text : "";
}

std::string hour_txt(std::time_t when, bool clock24) {
    auto text = date_txt(when, clock24 ? "%H:%M" : "%I:%M %p");
    if (!clock24 && !text.empty() && text.front() == '0') text.erase(0, 1);
    return text;
}

constexpr float wheel_h = 54;
constexpr std::int64_t date_last = 2147483647;

int wheel_idx(int at, int count) { return (at % count + count) % count; }

struct DateWheel { float dx; };

void PlanWheel(const char* id, float weight, int count, const State<float>& value, int low, int high,
               const std::function<std::string(int)>& label, Color ink, bool busy, bool wrap = false,
               std::optional<DateWheel> date = {}, float edge = 0) {
    const float row_h = date ? 42.f : wheel_h;
    const float step = date ? row_h + 18.f / count : row_h;
    const auto held = remember<bool>(std::string(id) + "_hold", false);
    const auto start = remember<float>(std::string(id) + "_base", 0.f);
    const auto target = wrap ? value.get() : std::clamp(value.get(), float(low), float(high));
    const auto offset = animateFloatAsState(target, std::string(id) + "_roll",
        tween(held.get() ? 0 : date ? 300 : 180, FastOutSlowInEasing));
    const auto snap = [=](float next) { value.set(wrap ? next : std::clamp(next, float(low), float(high))); };
    Gestures wheel;
    if (!busy) {
        wheel.press = [start, offset](bool down) { if (down) start.set(offset); };
        wheel.tap = [=](TouchAt at) { snap(std::round(offset + (at.at.y - at.box.y - at.box.h / 2) / step)); };
        wheel.pan = [=](Vec2 by) { held.set(true); snap(start.get() - by.y / step); };
        wheel.drag_end = [=](bool cancel) {
            snap(std::round(cancel ? start.get() : value.get()));
            held.set(false);
        };
    }
    Box(Modifier{}.weight(weight).height(row_h * count).clip().gestures(std::move(wheel)).key(id), [=] {
        const int first = int(std::floor(offset)) - count / 2 - 1;
        const int last = int(std::ceil(offset)) + count / 2 + 1;
        for (int at = wrap ? first : std::max(low, first); at <= (wrap ? last : std::min(high, last)); ++at) {
            const float dist = std::abs(at - offset);
            const int shown = wrap ? low + wheel_idx(at - low, high - low + 1) : at;
            if (date) {
                const float y = (at - offset) * step;
                const float part = count <= 3 ? 1.f : Bezier(0, .5f, .5f, 1)(
                    std::clamp(1 - std::abs(y) / (row_h * count * .5f), 0.f, 1.f));
                if (part > 0) Text(label(shown), {1, false, TextAlign::Center, TextOverflow::Ellipsis}, 18 / fontScale(),
                    Modifier{}.align(Alignment::Center).offset(date->dx, y - std::copysign(18 * (1 - part), y))
                        .scale(part).input(false).key(std::string(id) + "_" + std::to_string(shown)),
                    ink.opacity(std::min(1.f, part * 10)));
                continue;
            }
            const auto align = edge < 0 ? Alignment::CenterEnd : edge > 0 ? Alignment::CenterStart : Alignment::Center;
            Text(label(shown), {1, false, TextAlign::Center, TextOverflow::Ellipsis}, 18 - std::min(dist, 3.f),
                 Modifier{}.align(align).offset(edge, (at - offset) * step).input(false)
                    .key(std::string(id) + "_" + std::to_string(shown)),
                 ink.opacity(std::clamp(1.f - dist * .27f, .24f, 1.f)),
                 at == int(std::round(target)) ? FontWeight::Bold : FontWeight::Normal);
        }
    });
}

} // namespace

void PlanIcon(float size, Color ink) {
    CanvasDraw(Modifier{}.size(size, size).input(false), [ink](Canvas& canvas, Rect box, float alpha) {
        const float s = box.w / 24;
        const auto shade = ink.opacity(alpha);
        const auto point = [&](float x, float y) { return Vec2{box.x + x * s, box.y + y * s}; };
        const Rect frame{box.x + 4 * s, box.y + 5 * s, 16 * s, 15 * s};
        canvas.stroke(frame, 2.5f * s, 1.7f * s, shade);
        canvas.line(point(4, 10), point(20, 10), 1.7f * s, shade);
        canvas.line(point(8, 3), point(8, 7), 1.7f * s, shade);
        canvas.line(point(16, 3), point(16, 7), 1.7f * s, shade);
        canvas.rect({box.x + 11 * s, box.y + 13 * s, 3 * s, 3 * s}, .8f * s, shade);
    });
}

void DateNav(const Action& close, const std::function<void(std::int64_t)>& jump, float gesture) {
    const auto today = remember<std::tm>("jump_now", [] { return local_tm(std::time(nullptr)); }).get();
    const int min_year = std::min(113, today.tm_year);
    const auto year = remember<float>("jump_year", static_cast<float>(today.tm_year));
    const auto month = remember<float>("jump_mon", static_cast<float>(today.tm_mon));
    const auto day = remember<float>("jump_day", static_cast<float>(today.tm_mday));
    const int selected = std::clamp(static_cast<int>(std::round(year.get())), min_year, today.tm_year);
    const int first_mon = selected == 113 ? 7 : 0;
    const int last_mon = selected == today.tm_year ? today.tm_mon : 11;
    const int low_mon = std::min(first_mon, last_mon);
    const int mon = std::clamp(static_cast<int>(std::round(month.get())), low_mon, last_mon);
    auto date = today;
    date.tm_year = selected;
    date.tm_mon = mon + 1;
    date.tm_mday = 0;
    const int last_day = selected == today.tm_year && mon == today.tm_mon
        ? today.tm_mday : local_tm(set_time(date, 0, 12, 0)).tm_mday;
    const int day_num = std::clamp(static_cast<int>(std::round(day.get())), 1, std::max(1, last_day));
    date.tm_mon = mon;
    date.tm_mday = day_num;
    const auto at = set_time(date, 0, 0, 0);
    if (month.get() != mon || day.get() != day_num) SideEffect([month, day, mon, day_num] {
        month.set(static_cast<float>(mon));
        day.set(static_cast<float>(day_num));
    });
    const auto theme = colorScheme();
    const auto ink = theme.onSurface;
    const auto size = windowSize();
    const int count = size.h < 470 || size.w > size.h ? 3 : 5;
    ModalBottomSheet(close, Modifier{}.background(theme.surfaceContainerHigh).key("jump_date"), [=] {
        Column(Modifier{}.fillMaxWidth().padding(16, 10), [=] {
            Text("Choose Date", 20, Modifier{}.padding(6, 0), ink, FontWeight::Bold);
            Box(Modifier{}.fillMaxWidth().height(wheel_h * count), [=] {
                Box(Modifier{}.fillMaxWidth().height(wheel_h).align(Alignment::Center).radius(13)
                    .background(ink.opacity(.09f)).input(false), {});
                Row(Modifier{}.fillMaxWidth(), [=] {
                    PlanWheel("jump_day", 1, count, day, 1, std::max(1, last_day),
                              [](int index) { return std::to_string(index); }, ink, false);
                    PlanWheel("jump_mon", 2, count, month, low_mon, last_mon, [date](int index) {
                        auto value = date;
                        value.tm_mon = index;
                        value.tm_mday = 1;
                        return date_txt(set_time(value, 0, 12, 0), "%B");
                    }, ink, false);
                    PlanWheel("jump_year", 1, count, year, min_year, today.tm_year,
                              [](int index) { return std::to_string(index + 1900); }, ink, false);
                });
            });
            Button([jump, at] { jump(at); }, Modifier{}.fillMaxWidth().height(48).radius(8).key("jump_apply"),
                   [] { Text("Jump to Date", 14, {}, {0, 0, 0, -1}, FontWeight::Bold); }, ButtonKind::Filled, at > 0);
            if (gesture > 0) Spacer(Modifier{}.height(gesture));
        }, 8);
    });
}

std::string FullDate(std::int64_t when, bool clock24) {
    auto hour = local_tm(when).tm_sec ? date_txt(when, clock24 ? "%H:%M:%S" : "%I:%M:%S %p") : hour_txt(when, clock24);
    if (!clock24 && !hour.empty() && hour.front() == '0') hour.erase(0, 1);
    return date_txt(when, "%d %b %Y") + " at " + hour;
}

void HourPick(const std::string& title, int initial, int low, int high,
              const std::function<void(int)>& apply, float gesture, bool clock24) {
    if (low < 0 || high < low) throw std::invalid_argument("invalid hour range");
    initial = std::clamp(initial, low, high);
    const auto hour = remember<float>("hrs_hour", float(initial / 60));
    const auto minute = remember<float>("hrs_min", float(initial % 60));
    const int h = std::clamp(int(std::round(hour.get())), low / 60, high / 60);
    const int first = h == low / 60 ? low % 60 : 0;
    const int last = h == high / 60 ? high % 60 : 59;
    const bool wrap = first == 0 && last == 59;
    const int raw = int(std::round(minute.get()));
    const int m = std::clamp(wheel_idx(raw, 60), first, last);
    if (!wrap && raw != m) SideEffect([minute, m] { minute.set(float(m)); });
    const auto done = [apply, h, m] { apply(h * 60 + m); };
    const auto ink = colorScheme().onSurface;
    const auto size = windowSize();
    const int rows = size.w > size.h || size.h < 470 ? 3 : 5;
    const auto digits = [](int n) { return (n < 10 ? "0" : "") + std::to_string(n); };
    ModalBottomSheet(done, Modifier{}.key("hrs_time_sheet"), [=] {
        Column(Modifier{}.fillMaxWidth().padding(16, 0), [=] {
            Text(title, 20, Modifier{}.padding(5, 8), ink, FontWeight::Bold);
            Box(Modifier{}.fillMaxWidth().height(wheel_h * rows), [=] {
                Box(Modifier{}.fillMaxWidth().height(wheel_h).align(Alignment::Center)
                    .radius(13).background(ink.opacity(.08f)).input(false), {});
                Row(Modifier{}.fillMaxWidth(), [=] {
                    PlanWheel("hrs_hour", 1, rows, hour, low / 60, high / 60, [=](int value) {
                        const int h = value % 24;
                        return (value >= 24 ? "Next day, " : "") + digits(clock24 ? h : (h+11)%12+1);
                    }, ink, false, false, {}, -12);
                    PlanWheel("hrs_min", 1, rows, minute, first, last, digits, ink, false, wrap, {}, 12);
                });
                Text(":", 18, Modifier{}.align(Alignment::Center).input(false), ink, FontWeight::Bold);
                if (!clock24) Text(h % 24 < 12 ? "AM" : "PM", 18,
                    Modifier{}.align(Alignment::Center).offset(56, 1).input(false), ink);
            });
            Button(done, Modifier{}.fillMaxWidth().height(48).visualHeight(48).radius(24).key("hrs_apply_time"),
                [] { Text("Done", 15, {}, {0,0,0,-1}, FontWeight::Bold); });
            Spacer(Modifier{}.height(12 + gesture));
        }, 6);
    }, {}, SheetMotion{tween(400, Easing::QuinticOut), tween(250, Easing::QuinticOut), .02f, .20f});
}

void PeriodDate(const std::string& title, std::int64_t initial, const Action& close,
                const std::function<void(std::int64_t)>& apply, float gesture, bool clock24) {
    const bool period = initial > 0;
    const auto today = remember<std::tm>("st_date_now", [initial] { return local_tm(initial > 0 ? initial : std::time(nullptr)); }).get();
    const int base = today.tm_year * 12;
    const auto serial = [](std::tm date) { return date.tm_year * 12 + date.tm_mon; };
    const int min_mon = period ? serial(local_tm(1)) : base - 120;
    const int max_mon = period ? serial(local_tm(date_last)) : base + 119;
    const auto day = remember<float>("st_date_day", float(today.tm_mday));
    const auto month = remember<float>("st_date_mon", float(base + today.tm_mon));
    const auto hour = remember<float>("st_date_hr", float(today.tm_hour));
    const auto minute = remember<float>("st_date_min", float(today.tm_min));
    const int selected = std::clamp(int(std::round(month.get())), min_mon, max_mon);
    const int h = wheel_idx(int(std::round(hour.get())), 24), m = wheel_idx(int(std::round(minute.get())), 60);
    auto date = today;
    date.tm_year = selected / 12;
    date.tm_mon = selected % 12 + 1;
    date.tm_mday = 0;
    const int last = std::max(1, local_tm(set_time(date, 0, 12, 0)).tm_mday);
    const int d = std::clamp(int(std::round(day.get())), 1, last);
    --date.tm_mon;
    date.tm_mday = d;
    const auto minute_at = set_time(date, 0, h, m);
    const auto at = period && minute_at == initial / 60 * 60 ? initial : minute_at;
    const auto label = date_txt(at, "%b") + ' ' + std::to_string(d) +
        (date.tm_year == today.tm_year ? std::string{} : " " + std::to_string(date.tm_year + 1900)) +
        ", " + hour_txt(at, clock24);
    const auto theme = colorScheme();
    const auto ink = theme.onSurface;
    const auto size = windowSize();
    const int rows = size.w > size.h ? 3 : 5;
    constexpr float step = 42;
    const auto digits = [](int n) { return (n < 10 ? "0" : "") + std::to_string(n); };
    ModalBottomSheet(close, Modifier{}.corners(16, 16, 0, 0).background(theme.surfaceContainerHigh)
        .key("story_date_pick"), [=] {
        Column(Modifier{}.fillMaxWidth(), [=] {
            Spacer(Modifier{}.height(12));
            Text(title, 20 / fontScale(), Modifier{}.padding(22, 2), ink, FontWeight::Bold);
            Box(Modifier{}.fillMaxWidth().height(rows * step).padding(12, 0), [=] {
                CanvasDraw(Modifier{}.fillMaxSize().input(false), [=](Canvas& canvas, Rect box, float alpha) {
                    const float y = box.y + box.h / 2, x = box.x + box.w * .8f;
                    const float edge = (step + 18.f / rows) * .5f;
                    const auto tint = theme.primary.opacity(alpha);
                    canvas.rect({box.x, y - edge, box.w, 2}, 0, tint);
                    canvas.rect({box.x, y + edge - 2, box.w, 2}, 0, tint);
                    const auto glyph = canvas.measureFace(":", 18, FontWeight::Normal, FontFamily::Roboto);
                    canvas.textFace({x - glyph.w / 2, y - glyph.h / 2}, ":", 18, ink.opacity(alpha),
                        FontWeight::Normal, FontFamily::Roboto);
                }, {}, DrawTime::Frame);
                Row(Modifier{}.fillMaxWidth(), [=] {
                    PlanWheel("story_date_day", 1, rows, day, 1, last,
                        [](int n) { return std::to_string(n); }, ink, false, false, DateWheel{10});
                    PlanWheel("story_date_month", 2, rows, month, min_mon, max_mon, [today](int n) {
                        auto month = today;
                        month.tm_year = n / 12;
                        month.tm_mon = n % 12;
                        month.tm_mday = 1;
                        return date_txt(set_time(month, 0, 12, 0), month.tm_year == today.tm_year ? "%B" : "%b %Y");
                    }, ink, false, false, DateWheel{-10});
                    PlanWheel("story_date_hour", 1, rows, hour, 0, 23, digits, ink, false, true, DateWheel{10});
                    PlanWheel("story_date_minute", 1, rows, minute, 0, 59, digits, ink, false, true, DateWheel{-10});
                });
            });
            Spacer(Modifier{}.height(15));
            Box(Modifier{}.fillMaxWidth().padding(16, 0), [=] {
                Button([=] { apply(at); }, Modifier{}.fillMaxWidth().height(48).visualHeight(48).radius(24)
                    .key("story_date_apply"), [=] { Text(label, 14, {}, {0, 0, 0, -1}, FontWeight::Bold); },
                    ButtonKind::Filled, at > 0 && at <= date_last);
            });
            Spacer(Modifier{}.height(16 + gesture));
        });
    }, {}, SheetMotion{tween(400, Easing::QuinticOut), tween(250, Easing::QuinticOut), .02f, .20f});
}

} // namespace m3
