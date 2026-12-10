#include "screens.hpp"

namespace demo {
using namespace m3;

void MotionScreen(bool reduce, const ScrollState& scroll) {
    auto toward = remember<bool>("toward", false);
    auto colors = colorScheme();
    float goal = toward.get() ? 1.f : 0.f;
    float travel = std::max(0.f, windowSize().w - 48 - 40 - 56);
    float position = reduce ? animateFloatAsState(goal, "orb", 0.f)
                            : animateFloatAsState(goal, "orb", SpringSpec{380, .8});
    float corner = animateFloatAsState(toward.get() ? 16.f : 28.f, "orb_shape", reduce ? 0 : .3f);
    auto orb_ink = animateColorAsState(toward.get() ? colors.secondary : colors.primary,
                                      "orb_color", reduce ? 0 : .3f);
    Column(Modifier{}.fillMaxSize().verticalScroll(scroll).key("motion_scroll").padding(24, 20), [&] {
        Text("A little momentum", 32, {}, inherit, FontWeight::Bold);
        Text("Tap again while the shape is moving.\nIt carries its momentum with it.",
             16, {}, colors.onSurfaceVariant);
        Spacer(Modifier{}.height(12));
        Card(Modifier{}.fillMaxWidth().padding(20).radius(28).background(colors.primaryContainer), [&] {
            Text("Spring playground", 20, {}, colors.onPrimaryContainer, FontWeight::Bold);
            Spacer(Modifier{}.height(28));
            Box(Modifier{}.fillMaxWidth().height(80).clip(), [&] {
                Spacer(Modifier{}.fillMaxWidth().height(4).offset(0, 26).radius(2)
                        .background(colors.onPrimaryContainer.opacity(.16f)));
                Spacer(Modifier{}.size(56, 56).radius(corner).offset(position * travel, 0).background(orb_ink));
            });
            Text(toward.get() ? "On its way over." : "Back to the beginning.", 14, {}, colors.onPrimaryContainer);
        });
        Button([toward] { toward.set(!toward.get()); }, Modifier{}.fillMaxWidth().key("move"), [] {
            Text("Move again", 14, {}, inherit, FontWeight::Bold);
        });
        Card(Modifier{}.fillMaxWidth().padding(20).radius(24), [&] {
            Text("Color follows you", 22, {}, inherit, FontWeight::Bold);
            Spacer(Modifier{}.height(8));
            Text("Your palette, settings, and tap count stay with you when you go back.", 16, {}, colors.onSurfaceVariant);
        });
        Text("Keep the momentum", 24, {}, inherit, FontWeight::Bold);
        Text("A longer trail to explore. Try a quick flick, a gentle swipe, or change direction.",
             16, {}, colors.onSurfaceVariant);
        Cards(16);
        Spacer(Modifier{}.height(24));
    }, 16);
}

} // namespace demo
