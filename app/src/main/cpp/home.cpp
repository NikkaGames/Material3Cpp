#include "screens.hpp"

#include <cmath>

namespace demo {
using namespace m3;

void HomeScreen(const State<int>& seed, const State<bool>& dark, const State<bool>& reduce,
                const ScrollState& scroll, const Action& open) {
    auto count = remember<int>("taps", 0);
    auto alerts = remember<bool>("alerts", true);
    auto level = remember<float>("level", .6f);
    auto colors = colorScheme();
    Column(Modifier{}.fillMaxSize().verticalScroll(scroll).key("home_scroll").padding(24, 20), [&] {
        Text("Your colors. Your rhythm.", 16, {}, colors.onSurfaceVariant);
        Spacer(Modifier{}.height(8));
        Card(Modifier{}.fillMaxWidth().padding(20).radius(28).background(colors.primaryContainer), [&] {
            Text("Hello, Material You", 26, {}, colors.onPrimaryContainer, FontWeight::Bold);
            Spacer(Modifier{}.height(4));
            Text("A little playground for touch.", 14, {}, colors.onPrimaryContainer);
            Spacer(Modifier{}.height(16));
            Button([count] { count.set(count.get() + 1); }, Modifier{}.key("tap"), [&] {
                Text("Tap me  " + std::to_string(count.get()), 14, {}, inherit, FontWeight::Bold);
            });
            Spacer(Modifier{}.height(4));
            Text("Press and hold to see the ripple.", 12, {}, colors.onPrimaryContainer);
        });
        Text("Make it yours", 22, {}, inherit, FontWeight::Bold);
        Row(Modifier{}.fillMaxWidth(), [&] {
            const char* names[] = {"Violet", "Jade", "Blue", "Rose"};
            for (int i = 0; i < 4; ++i) {
                Button([seed, i] { seed.set(i); },
                       Modifier{}.weight(1).padding(8, 0).key("seed_" + std::to_string(i)),
                       [&, i] { Text(names[i], 12, {}, inherit, FontWeight::Bold); },
                       i == seed.get() ? ButtonKind::Filled : ButtonKind::Outlined);
            }
        }, 8);
        Card(Modifier{}.fillMaxWidth().padding(16).radius(24), [&] {
            Row(Modifier{}.fillMaxWidth(), [&] {
                SettingLabel("Notifications", alerts.get() ? "Keeping you in the loop" : "A little peace and quiet");
                Switch(alerts.get(), [alerts](bool value) { alerts.set(value); }, Modifier{}.key("alerts"));
            }, 8);
            Spacer(Modifier{}.height(12));
            Divider();
            Spacer(Modifier{}.height(12));
            Row(Modifier{}.fillMaxWidth(), [&] {
                SettingLabel("Reduce motion", "Gentler screen changes");
                Checkbox(reduce.get(), [reduce](bool value) { reduce.set(value); }, Modifier{}.key("reduce"));
            }, 8);
            Spacer(Modifier{}.height(8));
            Row(Modifier{}.fillMaxWidth(), [&] {
                Text("Intensity", 14, Modifier{}.weight(1));
                Text(std::to_string(static_cast<int>(std::round(level.get() * 100))) + "%", 14, {}, colors.primary);
            });
            Slider(level.get(), [level](float value) { level.set(value); },
                   Modifier{}.fillMaxWidth().key("intensity"));
        });
        Button(open, Modifier{}.fillMaxWidth().key("open_motion"), [] {
            Text("Explore motion", 14, {}, inherit, FontWeight::Bold);
        });
        Row(Modifier{}.fillMaxWidth(), [&] {
            Button([count] { count.set(0); }, Modifier{}.weight(1).key("reset"), [] {
                Text("Reset taps", 14, {}, inherit, FontWeight::Bold);
            }, ButtonKind::Outlined);
            Button([dark] { dark.set(!dark.get()); }, Modifier{}.weight(1).key("alt_theme"), [] {
                Text("Change theme", 14, {}, inherit, FontWeight::Bold);
            }, ButtonKind::Text);
        }, 8);
        Text("Take your time. Everything here responds to you.", 12, {}, colors.onSurfaceVariant);
        Spacer(Modifier{}.height(16));
        Text("The long way down", 28, {}, inherit, FontWeight::Bold);
        Text("32 little moments. Give the page a flick, let it glide, or touch it to pause.",
             16, {}, colors.onSurfaceVariant);
        Cards(32);
        Spacer(Modifier{}.height(16));
    }, 12);
}

} // namespace demo
