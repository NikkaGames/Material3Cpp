#include "gallery.hpp"
#include "screens.hpp"

#include <m3/nav.hpp>
#include <m3/theme.hpp>

namespace demo {
using namespace m3;

struct Gallery::Impl {
    Engine ui;
    NavController nav{"home"};
    bool target_dark = false, reduced = false;
    AssetRead read;
    MediaOps media;
    Insets safe;

    bool back() {
        const auto& stack = nav.entries();
        const bool popped = nav.back_live() && stack.size() > 1
            ? nav.popBackStack(stack[stack.size() - 2].route, NavStyle::BackDrag)
            : nav.popBackStack();
        if (!popped) return false;
        if (reduced) nav.settle();
        return true;
    }

    Impl(Canvas& canvas, AssetRead assets, MediaOps ops)
        : ui(canvas), read(std::move(assets)), media(std::move(ops)) {
        ui.setContent([this] {
            auto seed = remember<int>("seed", 0);
            auto dark = remember<bool>("dark", false);
            auto reduce = remember<bool>("reduce", false);
            auto home_scroll = rememberScrollState("home_scroll");
            auto motion_scroll = rememberScrollState("motion_scroll");
            auto components_scroll = rememberScrollState("components_scroll");
            auto show_scr = rememberScrollState("show_scr");
            target_dark = dark.get();
            reduced = reduce.get();
            if (reduced && nav.running() && !nav.page_live()) nav.settle();
            auto go = [this](const std::string& route, NavStyle style) {
                if (nav.current().route == route) return;
                if (!nav.popBackStack(route, style)) nav.navigate(route, style);
                if (reduced) nav.settle();
            };
            auto open = [go] { go("motion", NavStyle::Axis); };
            MaterialTheme(rememberColorScheme(SeedColor(seed.get()), dark.get()), [=] {
                Column(Modifier{}.fillMaxSize(), [=] {
                    auto host = Modifier{}.fillMaxWidth().weight(1).key("nav");
                    if (nav.entries().size() > 1)
                        host = host.gestures(BackSwipe(nav, ui, LocalSwipeStart.current(),
                                                       [this] { back(); }, reduced)).hitBlock();
                    NavHost(nav, host, [=](const NavEntry& entry) {
                        const auto& route = entry.route;
                        const auto scroll = route == "home" ? home_scroll : route == "motion" ? motion_scroll :
                                            route == "showcase" ? show_scr : components_scroll;
                        const auto behavior = TopAppBarDefaults::pinnedScrollBehavior(scroll, !reduce.get());
                        // The toolbar shares the page's translation, clip, and backdrop shade.
                        Scaffold(Modifier{}.background(colorScheme().background), [&] {
                            TopAppBar([&] {
                                Row(Modifier{}.fillMaxSize(), [&] {
                                    if (route != "home")
                                        IconButton(IconName::Back, [this] { back(); }, Modifier{}.key("back"));
                                    Text(route == "home" ? "Material" : route == "motion" ? "Motion" :
                                         route == "showcase" ? "Showcase" : "Components",
                                         TextOptions{1, false, TextAlign::Start, TextOverflow::Ellipsis}, 22,
                                         Modifier{}.weight(1));
                                });
                            }, Modifier{}.key("top"), {}, [dark] {
                                IconButton(dark.get() ? IconName::Light : IconName::Dark,
                                           [dark] { dark.set(!dark.get()); }, Modifier{}.key("theme"));
                            }, behavior);
                        }, {}, [&] {
                            if (route == "home") HomeScreen(seed, dark, reduce, scroll, open);
                            else if (route == "motion") MotionScreen(reduce.get(), scroll);
                            else if (route == "showcase")
                                Showcase(scroll, reduce.get(), safe, read, [this] { ui.clearFocus(); }, media);
                            else ComponentsScreen(scroll, reduce.get());
                        });
                    });
                    NavigationBar(Modifier{}.key("bottom"), [=] {
                        NavigationBarItem(nav.current().route == "home", IconName::Home, "Home",
                            [go] { go("home", NavStyle::Fade); },
                            Modifier{}.weight(1).key("home_tab"));
                        NavigationBarItem(nav.current().route == "motion", IconName::Motion, "Motion",
                            [go] { go("motion", NavStyle::Fade); }, Modifier{}.weight(1).key("motion_tab"));
                        NavigationBarItem(nav.current().route == "components", IconName::Widgets, "Components",
                            [go] { go("components", NavStyle::Fade); }, Modifier{}.weight(1).key("components_tab"));
                        NavigationBarItem(nav.current().route == "showcase", IconName::Palette, "Showcase",
                            [go] { go("showcase", NavStyle::Fade); }, Modifier{}.weight(1).key("show_tab"));
                    });
                });
            }, reduce.get() ? 0 : .3f);
        });
    }
};

Gallery::Gallery(Canvas& canvas) : Gallery(canvas, {}) {}
Gallery::Gallery(Canvas& canvas, AssetRead read, MediaOps media)
    : impl(new Impl(canvas, std::move(read), std::move(media))) {}
Gallery::~Gallery() = default;

void Gallery::resize(int width, int height, float density, m3::Insets insets, float font_scale) {
    impl->ui.resize(width, height, density);
    impl->ui.fontScale(font_scale);
    impl->safe = {insets.left / density, insets.top / density, insets.right / density, insets.bottom / density};
    impl->ui.insets(impl->safe);
}

bool Gallery::frame(double seconds) { return impl->ui.frame(seconds); }
double Gallery::nextWake() const { return impl->ui.nextWake(); }

void Gallery::pointer(int phase, float x, float y, double seconds) {
    if (phase < 0 || phase > 3) return;
    impl->ui.pointer(static_cast<Pointer>(phase), x, y, seconds);
}

bool Gallery::zoom(float factor, float x, float y, m3::Vec2 delta) {
    return impl->ui.zoom(factor, x, y, delta);
}
void Gallery::zoomEnd(bool canceled) { impl->ui.zoomEnd(canceled); }
bool Gallery::start_xform(m3::Vec2 at) { return impl->ui.startTransform(at); }
void Gallery::xform(m3::TransformAt sample) { impl->ui.transform(sample); }
void Gallery::end_xform(bool canceled) { impl->ui.endTransform(canceled); }
bool Gallery::empty_deletes(int count) { return impl->ui.empty_deletes(count); }

bool Gallery::back() { return impl->ui.back() || impl->back(); }
std::optional<EditState> Gallery::textInput() const { return impl->ui.textInput(); }
std::optional<TextCmd> Gallery::take_text_cmd() { return impl->ui.take_text_cmd(); }
bool Gallery::setTextInput(EditState value) { return impl->ui.setTextInput(std::move(value)); }
bool Gallery::textKey(TextKey key, bool extend) { return impl->ui.textKey(key, extend); }
bool Gallery::commitText(const std::string& text) { return impl->ui.commitText(text); }
bool Gallery::textAction() { return impl->ui.textKey(TextKey::Enter); }
bool Gallery::focusNext(bool reverse) { return impl->ui.focusNext(reverse); }
void Gallery::clearTextFocus() { impl->ui.clearFocus(); }
bool Gallery::dark() const { return impl->target_dark; }
bool Gallery::lightIcons() const { return impl->ui.lightStatusBarIcons(); }

void Gallery::pause() {
    impl->ui.settle();
    impl->nav.settle();
}

} // namespace demo
