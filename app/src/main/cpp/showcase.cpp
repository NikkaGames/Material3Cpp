#include "screens.hpp"

#include <m3/card.hpp>
#include <m3/charts.hpp>
#include <m3/components.hpp>
#include <m3/date.hpp>
#include <m3/pass_box.hpp>
#include <m3/reorder.hpp>
#include <ctime>

namespace demo {
namespace {
using namespace m3;

void TaskList(bool reduced) {
    using Tasks = std::vector<std::pair<int, std::string>>;
    const auto tasks = remember<Tasks>("tasks", {{1, "Choose photos"}, {2, "Arrange the album"},
                                                {3, "Write a caption"}, {4, "Review the preview"}});
    const auto serial = remember<int>("task_seq", 4);
    std::vector<int> ids;
    for (const auto& task : tasks.get()) ids.push_back(task.first);
    const auto move = [tasks](int from, int to) {
        auto rows = tasks.get();
        auto item = std::move(rows.at(from));
        rows.erase(rows.begin() + from);
        rows.insert(rows.begin() + to, std::move(item));
        tasks.set(std::move(rows));
    };
    SortList(ids, card_face().height(std::min(4, int(ids.size())) *
             std::max(52.f, std::ceil(24 + 24 * fontScale()))).key("task_list"), move, [&](int id) {
        const auto pos = std::find(ids.begin(), ids.end(), id) - ids.begin();
        auto field = form_field();
        field.placeholder = "Enter a task";
        field.max_chars = 200;
        field.background = field.outline = {0, 0, 0, 0};
        BasicTextField(tasks.get()[pos].second, [tasks, id](std::string value) {
            auto rows = tasks.get();
            for (auto& task : rows) {
                if (task.first == id) {
                    task.second = std::move(value);
                    tasks.set(std::move(rows));
                    return;
                }
            }
        }, Modifier{}.weight(1).key("task_text_" + std::to_string(id)), field);
        IconButton(IconName::Close, [tasks, id] {
            auto rows = tasks.get();
            rows.erase(std::remove_if(rows.begin(), rows.end(), [id](const auto& task) {
                return task.first == id;
            }), rows.end());
            tasks.set(std::move(rows));
        }, Modifier{}.size(48, 48).key("task_drop_" + std::to_string(id)));
    }, reduced);
    TextButton([tasks, serial] {
        auto rows = tasks.get();
        serial.set(serial.get() + 1);
        rows.emplace_back(serial.get(), "");
        tasks.set(std::move(rows));
    }, Modifier{}.key("task_add"), [] { Text("Add a task", 15); });
}

void Inputs(bool reduced, Insets safe, const Action& blur) {
    const auto pass = remember<std::string>("password", "");
    TextFieldOptions opts;
    opts.label = "Password";
    opts.max_chars = 4096;
    opts.min_height = 56;
    opts.font_size = 17;
    opts.padding_x = opts.padding_y = 16;
    opts.corner = 8;
    opts.background = colorScheme().background;
    opts.ime_action = ImeAction::Done;
    opts.on_ime_action = [blur](ImeAction) { blur(); };
    opts.motion = !reduced;
    PassBox(pass, "show_pass", opts);

    const auto stamp = remember<std::int64_t>("plan_at", [] { return std::int64_t(std::time(nullptr)); });
    const auto clock24 = remember<bool>("clock24", true);
    enum class Picker { None, Day, Period, Hour };
    const auto pick = remember<Picker>("picker", Picker::None);
    const auto menu = remember<std::optional<Vec2>>("date_menu", {});
    const auto close = [pick] { pick.set(Picker::None); };
    const auto apply = [stamp, close](std::int64_t value) { stamp.set(value); close(); };
    Row(Modifier{}.fillMaxWidth(), [&] {
        Text(FullDate(stamp.get(), clock24.get()), 16, Modifier{}.weight(1));
        Gestures press;
        press.tap = [menu](TouchAt at) { menu.set(at.at); };
        Box(Modifier{}.size(48, 48).radius(24).gestures(std::move(press)).key("date_menu_btn"), [] {
            Icon(IconName::MoreVert);
        }, Alignment::Center);
    }, 6, Arrangement::Start, Alignment::CenterVertically);
    Row(Modifier{}.fillMaxWidth(), [&] {
        Text("24-hour time", 14, Modifier{}.weight(1));
        Switch(clock24.get(), [clock24](bool on) { clock24.set(on); }, Modifier{}.key("show_24h"));
    });
    DropdownMenu(bool(menu.get()), [menu] { menu.set({}); }, Modifier{}.width(196).radius(12).key("date_menu"), [&] {
        const auto item = [&](Picker value, const char* label, const char* tag) {
            DropdownMenuItem([label] { Text(label, 15); }, [=] { menu.set({}); pick.set(value); },
                             Modifier{}.key(tag));
        };
        item(Picker::Day, "Choose date", "pick_day");
        item(Picker::Period, "Date and time", "pick_at");
        item(Picker::Hour, "Choose time", "pick_hr");
    }, "date_menu_btn", false, MenuStyle::Glass, safe, menu.get());
    if (pick.get() == Picker::Day) DateNav(close, apply, 0);
    if (pick.get() == Picker::Period)
        PeriodDate("Date and time", stamp.get(), close, apply, 0, clock24.get());
    if (pick.get() == Picker::Hour) {
        std::tm day{};
        const std::time_t when = stamp.get();
        localtime_r(&when, &day);
        HourPick("Choose time", day.tm_hour * 60 + day.tm_min, 0, 1439, [day, apply](int minutes) mutable {
            day.tm_hour = minutes / 60;
            day.tm_min = minutes % 60;
            day.tm_sec = 0;
            day.tm_isdst = -1;
            apply(std::mktime(&day));
        }, 0, clock24.get());
    }
    Text("Checklist", 20, {}, inherit, FontWeight::Medium);
    TaskList(reduced);
}

void Plots() {
    // Sample counts from non-merge commits grouped by author date.
    static constexpr int counts[][3] = {{26,16,3}, {94,46,6}, {87,46,2}, {72,36,2},
        {52,29,1}, {32,26,4}, {51,39,5}, {20,18,4}, {4,4,1}, {0,0,0}, {33,29,2}, {25,18,10}};
    std::vector<StatView> series;
    std::vector<StatPt> totals;
    std::int64_t day = 1795910400;
    for (const auto& value : counts) {
        series.push_back({day, {value[1], value[2]}});
        totals.push_back({day, value[0]});
        day += 86400;
    }
    const PlotKeys keys{"dir_", {{"C++", Color::hex(0x438ecb)}, {"Java", Color::hex(0x4aa87b)}}};
    const StatPlot plot{"Commits by directory", "src_card", "src_plot", "src_range", colorScheme().primary,
                        true, "A commit can count in both series", false, true, true};
    StatChart(series, plot, keys);
    WeekPlot(totals, "Commits by weekday", "commit", "commits");
}

} // namespace

void Showcase(const m3::ScrollState& scroll, bool reduced, m3::Insets safe, const AssetRead& read,
              const m3::Action& blur, const MediaOps& media) {
    using namespace m3;
    const auto page = remember<int>("show_page", read ? 1 : 0);
    Column(Modifier{}.fillMaxSize(), [&] {
        TabRow(Modifier{}.fillMaxWidth(), [&] {
            constexpr const char* labels[] = {"Inputs", "Media", "Charts"};
            for (int i = 0; i < 3; ++i) {
                if (i == 1 && !read) continue;
                Tab(page.get() == i, [=] {
                    if (i == page.get()) return;
                    blur();
                    scroll.scrollBy(-scroll.value());
                    page.set(i);
                }, [label = labels[i]] { Text(label, 14); },
                Modifier{}.weight(1).key("show_tab_" + std::to_string(i)));
            }
        });
        if (page.get() == 1) MediaPane(scroll, read, reduced, safe, media, blur);
        else Column(Modifier{}.fillMaxWidth().weight(1).verticalScroll(scroll, true).padding(16, 12)
               .key("show_body"), [&] {
            if (page.get() == 0) Inputs(reduced, safe, blur);
            else Plots();
        }, 12);
    });
}

} // namespace demo
