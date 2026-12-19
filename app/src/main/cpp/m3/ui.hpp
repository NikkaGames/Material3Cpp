#pragma once

#include <m3/canvas.hpp>
#include <m3/effects.hpp>
#include <m3/animation.hpp>
#include <m3/runtime_state.hpp>
#include <cmath>
#include <cstdint>
#include <functional>
#include <memory>
#include <optional>
#include <stdexcept>
#include <typeindex>
#include <tuple>
#include <type_traits>
#include <utility>

namespace m3 {

using Content = std::function<void()>;
using Action = std::function<void()>;

namespace detail { struct ScrollData; struct Life; void retainScope(); }

class ScrollState {
public:
    ScrollState() = default;
    float value() const;
    float maxValue() const;
    float scrollBy(float delta) const;
private:
    explicit ScrollState(std::shared_ptr<detail::ScrollData> value) : data(std::move(value)) {}
    std::shared_ptr<detail::ScrollData> data;
    friend class Modifier;
    friend struct TopAppBarScrollBehavior;
    friend ScrollState rememberScrollState(const std::string&, float);
};

ScrollState rememberScrollState(const std::string& key, float initial = 0);

struct TopAppBarScrollBehavior {
    ScrollState state;
    bool animate = true;
    bool scrolled() const;
};

namespace TopAppBarDefaults {
TopAppBarScrollBehavior pinnedScrollBehavior(const ScrollState& state, bool animate = true);
}

struct SpringSpec {
    double stiffness = 400, damping = .8;
};

struct TextStyle {
    float size = 16, line_height = 24;
    FontWeight weight = FontWeight::Normal;
};

enum class KeyboardType { Text, Number, Decimal, Email, Uri, Password };
enum class ImeAction { Default, Done, Go, Search, Send, Next };
enum class TextAlign { Start, Center, End };
enum class TextKey { Backspace, Delete, Left, Right, Up, Down, Home, End, Enter, SelectAll, Copy, Cut, Paste };
enum class TextCmdKind { Copy, Cut, Paste };

struct TextCmd {
    TextCmdKind kind = TextCmdKind::Copy;
    std::string value;
};

struct TextRule { Rect box; Color ink; };

struct TextArt {
    Rect box;
    std::optional<Rect> clip;
    ImageBitmap image;
    Color tint;
    static Rect fit(Rect slot) {
        const auto side = std::min(slot.w, slot.h);
        return {slot.x + (slot.w - side) * .5f, slot.y + (slot.h - side) * .5f, side, side};
    }
};

struct FieldInk {
    struct Line {
        Vec2 at;
        std::string text;
        TextDir dir;
        std::vector<Rect> marks;
        std::vector<FontSpan> fonts = {};
        std::vector<Rect> cuts = {};
    };
    std::string value;
    Rect box, clip;
    float size = 0;
    Color color;
    FontWeight weight = FontWeight::Normal;
    std::vector<Line> lines;
    std::vector<TextRule> rules;
    std::vector<TextArt> art;
    std::optional<std::pair<std::size_t, std::size_t>> selection;
};

struct TextInk {
    struct Run {
        Vec2 at;
        std::string text;
        std::optional<Rect> clip;
        float size;
        Color color;
        FontWeight weight;
        FontFamily family;
        TextDir dir;
        std::vector<FontSpan> spans = {};
        std::size_t row = 0, first = 0;
    };
    Rect box, view;
    std::vector<Run> runs;
    struct Dot { Vec2 at; float radius; Color ink; };
    std::vector<Dot> dots;
    std::vector<TextRule> rules;
    float size = 0;
    std::vector<Rect> rows;
    using Art = TextArt;
    std::vector<Art> art;
    bool empty() const { return runs.empty() && dots.empty() && art.empty(); }
};

struct FieldMark {
    struct Art {
        using Paint = std::pair<ImageBitmap, Color>;
        std::size_t first, last;
        std::function<ImageBitmap(float)> frame;
        bool tint;
        std::function<Paint(Color)> thumb = {};
        Paint resolve(float side, Color ink) const {
            const auto image = frame ? frame(side) : ImageBitmap{};
            if (!image.empty()) return {image, tint ? ink : Color{1, 1, 1, 1}};
            return thumb ? thumb(ink) : Paint{};
        }
    };
    struct Rule {
        std::size_t first, last;
        bool strike;
        Color ink;
    };
    struct Block {
        std::size_t first, last;
        float inset, font, gap, short_gap;
        std::size_t limit = 0;
        bool folded = false;
        Size control = {};
        float edge = 0, reserve = 0;
    };
    struct BlockInk {
        std::size_t first;
        Rect panel, control;
        bool folded, rtl, pressed;
    };
    std::vector<std::pair<std::size_t, std::size_t>> spans;
    std::string label;
    std::function<void(std::size_t, std::size_t)> toggle;
    std::function<void(const std::string&, std::size_t, std::size_t, std::size_t)> replace;
    std::vector<FontSpan> fonts;
    std::vector<Rule> rules;
    std::vector<Art> art;
    std::vector<Block> blocks;
    std::function<void(Canvas&, const BlockInk&, float)> block_art;
    std::function<void(std::size_t)> block_tap;
    std::function<void(std::size_t, std::size_t, Rect)> format;
};

struct TextFieldOptions {
    std::string placeholder;
    int min_lines = 1, max_lines = 1, max_chars = 0;
    float font_size = 16, line_height = 24, padding_x = 12, padding_y = 8, corner = 4;
    FontWeight weight = FontWeight::Normal;
    Color color = {0, 0, 0, -1};
    Color cursor_color = {0, 0, 0, -1};
    Color selection_color = {0, 0, 0, -1};
    Color placeholder_color = {0, 0, 0, -1};
    Color background = {0, 0, 0, -1};
    // An explicit zero-alpha outline also stays hidden during focus.
    Color outline = {0, 0, 0, -1};
    KeyboardType keyboard_type = KeyboardType::Text;
    ImeAction ime_action = ImeAction::Default;
    std::function<void(ImeAction)> on_ime_action;
    bool single_line = true, enabled = true, read_only = false;
    bool motion = true;
    // A label gives the field a Material outline and floats on focus or entry.
    std::string label;
    float min_height = 48;
    // Receives pointer focus requests, including taps on an already focused field.
    Action on_focus;
    bool show_ime = true;
    std::function<void(FieldInk)> on_ink;
    std::shared_ptr<const FieldMark> marks;
    std::optional<std::size_t> caret_at;
    FontFamily family = FontFamily::Default;
    TextAlign align = TextAlign::Start;
    std::function<void(Canvas&, const std::vector<Rect>&, float)> line_bg;
    Action on_empty_delete = {};
};

struct EditState {
    std::string key, value;
    std::size_t selection_start = 0, selection_end = 0;
    std::size_t composing_start = 0, composing_end = 0;
    int max_chars = 0;
    KeyboardType keyboard_type = KeyboardType::Text;
    ImeAction ime_action = ImeAction::Default;
    bool single_line = true, read_only = false;
    bool show_ime = true;
    // Changes for actual pointer focus requests, including another tap on the
    // focused field. Programmatic focus and text updates leave this unchanged.
    std::uint64_t focus_request = 0;
};

struct Scheme {
    Color primary, onPrimary, primaryContainer, onPrimaryContainer;
    Color secondary, secondaryContainer, onSecondaryContainer;
    Color surface, surfaceContainer, surfaceVariant;
    Color onSurface, onSurfaceVariant, outline, error, onError;
    Color onSecondary, tertiary, onTertiary, tertiaryContainer, onTertiaryContainer;
    Color errorContainer, onErrorContainer, outlineVariant, inverseSurface, inverseOnSurface;
    Color surfaceTint, surfaceContainerLowest, surfaceContainerLow, surfaceContainerHigh;
    Color surfaceContainerHighest, background, onBackground, surfaceDim, surfaceBright, scrim;
    Color inversePrimary;
    static Scheme light();
    static Scheme dark();
};

struct Brush {
    std::vector<GradientStop> stops;
    Vec2 start{0, 0};
    Vec2 end{0, 1};
    float radius = 0;
    bool radial = false;

    // Gradient endpoints are normalized to the painted bounds.
    static Brush linearGradient(std::vector<GradientStop> stops, Vec2 start, Vec2 end);
    static Brush radialGradient(std::vector<GradientStop> stops, Vec2 center, float radius);
    static Brush verticalGradient(Color from, Color to);
    static Brush horizontalGradient(Color from, Color to);
};

enum class Alignment {
    TopStart, TopCenter, TopEnd,
    CenterStart, Center, CenterEnd,
    BottomStart, BottomCenter, BottomEnd,
    CenterHorizontally, CenterVertically
};

struct TouchAt {
    Rect box;
    Vec2 at;
    double time = 0;
};

enum class Pointer { Down, Move, Up, Cancel };

struct TransformAt {
    Vec2 at, shift;
    float scale = 1, radians = 0;
    int fingers = 2;
    Rect box = {};
};

struct Gestures {
    std::function<void(TouchAt)> tap, hold, twice;
    std::function<void(float)> drag;
    std::function<void(Vec2)> pan;
    std::function<void(bool)> drag_end, press;
    // Scale change, centroid and incremental translation in dp.
    std::function<void(float, Vec2, Vec2)> zoom;
    std::function<void(bool)> zoom_end;
    std::function<void(bool)> release;
    // Leave horizontal drags outside this touch region to the parent.
    std::function<bool(TouchAt)> drag_from;
    // Pan or nested scroll release with velocity along the active axis in dp/s.
    std::function<void(bool, float)> pan_end;
    // Claims this pointer sequence from Down and supplies unslopped samples.
    std::function<void(Pointer, TouchAt)> track;
    // Receives moves after the hold wins. A self-only hold leaves descendant controls alone.
    std::function<void(TouchAt)> hold_move;
    int hold_ms = 500;
    bool hold_self = false;
    // Starts on the first finger's target and keeps it through contact changes.
    std::function<void(Pointer, TransformAt)> transform;
    std::optional<float> pan_slop = {};
    // Observes the initial contact without claiming the gesture.
    std::function<void(TouchAt)> press_at = {};
    bool pan_y = false;
    // Receives the release point after a recognized hold.
    std::function<void(TouchAt)> hold_up = {};
    // Keep a held drag on its scroll container if the original item leaves the layout.
    bool hold_scroll = false;
    // Accept this initial displacement, otherwise let an ancestor handle the drag.
    std::function<bool(Vec2)> drag_when = {};
    // A qualifying release velocity can also claim this drag. pan_end receives its horizontal speed.
    std::function<bool(Vec2)> drag_fling = {};
};

class Modifier {
public:
    Modifier padding(float all) const&;
    Modifier padding(float all) &&;
    Modifier padding(float horizontal, float vertical) const&;
    Modifier padding(float horizontal, float vertical) &&;
    Modifier width(float value) const&;
    Modifier width(float value) &&;
    Modifier height(float value) const&;
    Modifier height(float value) &&;
    Modifier aspectRatio(float ratio, bool matchHeightFirst = false) const&;
    Modifier aspectRatio(float ratio, bool matchHeightFirst = false) &&;
    // Sets a Button's painted face height without shrinking its layout or hit target.
    Modifier visualHeight(float value) const&;
    Modifier visualHeight(float value) &&;
    Modifier visualSize(float width, float height) const&;
    Modifier visualSize(float width, float height) &&;
    Modifier visualOffset(float x, float y) const&;
    Modifier visualOffset(float x, float y) &&;
    Modifier minSize(float width, float height) const&;
    Modifier minSize(float width, float height) &&;
    Modifier widthIn(float minimum, float maximum) const&;
    Modifier widthIn(float minimum, float maximum) &&;
    Modifier heightIn(float minimum, float maximum) const&;
    Modifier heightIn(float minimum, float maximum) &&;
    Modifier size(float width, float height) const&;
    Modifier size(float width, float height) &&;
    Modifier fillMaxWidth() const&;
    Modifier fillMaxWidth() &&;
    Modifier fillMaxWidth(float fraction) const&;
    Modifier fillMaxWidth(float fraction) &&;
    Modifier fillMaxHeight() const&;
    Modifier fillMaxHeight() &&;
    Modifier fillMaxHeight(float fraction) const&;
    Modifier fillMaxHeight(float fraction) &&;
    Modifier fillMaxSize() const&;
    Modifier fillMaxSize() &&;
    Modifier weight(float value, bool fill = true) const&;
    Modifier weight(float value, bool fill = true) &&;
    Modifier scrollable() const&;
    Modifier scrollable() &&;
    // Optionally reveal a focused editor when focus moves or the viewport shrinks.
    Modifier verticalScroll(const ScrollState& state, bool reveal_focus = false) const&;
    Modifier verticalScroll(const ScrollState& state, bool reveal_focus = false) &&;
    Modifier horizontalScroll(const ScrollState& state) const&;
    Modifier horizontalScroll(const ScrollState& state) &&;
    Modifier key(std::string value) const&;
    Modifier key(std::string value) &&;
    Modifier background(Color value) const&;
    Modifier background(Color value) &&;
    Modifier background(Brush value) const&;
    Modifier background(Brush value) &&;
    Modifier contentColor(Color value) const&;
    Modifier contentColor(Color value) &&;
    Modifier border(Color color, float width = 1) const&;
    Modifier border(Color color, float width = 1) &&;
    Modifier border(Brush brush, float width = 1) const&;
    Modifier border(Brush brush, float width = 1) &&;
    Modifier radius(float value) const&;
    Modifier radius(float value) &&;
    Modifier corners(float top_left, float top_right, float bottom_right, float bottom_left) const&;
    Modifier corners(float top_left, float top_right, float bottom_right, float bottom_left) &&;
    Modifier elevation(float value) const&;
    Modifier elevation(float value) &&;
    Modifier clickable(Action click, bool enabled = true) const&;
    Modifier clickable(Action click, bool enabled = true) &&;
    Modifier gestures(Gestures events) const&;
    Modifier gestures(Gestures events) &&;
    Modifier nestedScroll(std::function<float(float)> pre,
                          std::function<float(float)> post = {}, Action stop = {}) const&;
    Modifier nestedScroll(std::function<float(float)> pre,
                          std::function<float(float)> post = {}, Action stop = {}) &&;
    // Dispatch frame-sampled drag and fling deltas through the nested scroll callbacks.
    Modifier scrollChain(bool enabled = true) const&;
    Modifier scrollChain(bool enabled = true) &&;
    Modifier preserveFocus() const&;
    Modifier preserveFocus() &&;
    Modifier alpha(float value) const&;
    Modifier alpha(float value) &&;
    Modifier scale(float value) const&;
    Modifier scale(float value) &&;
    // Interpolate painted placement from an absolute box while retaining layout.
    Modifier drawFrom(Rect source, float remaining) const&;
    Modifier drawFrom(Rect source, float remaining) &&;
    Modifier offset(float x, float y) const&;
    Modifier offset(float x, float y) &&;
    Modifier input(bool allowed) const&;
    Modifier input(bool allowed) &&;
    // Claims hits inside the layout bound after its child controls.
    Modifier hitBlock() const&;
    Modifier hitBlock() &&;
    Modifier align(Alignment value) const&;
    Modifier align(Alignment value) &&;
    // Centers children across a Row/Column, or on both axes in a Box.
    Modifier center() const&;
    Modifier center() &&;
    // Clips descendant drawing and input to this rectangular layout bound.
    Modifier clip() const&;
    Modifier clip() &&;

    float pad_x = 0, pad_y = 0, req_w = -1, req_h = -1, aspect_ratio = 0;
    float visual_w = -1, visual_h = -1;
    float max_w = -1, max_h = -1, fill_w_fraction = 1, fill_h_fraction = 1;
    float min_w = 0, min_h = 0, elev = 0;
    float visual_x = 0, visual_y = 0;
    float stroke_width = 0;
    float flex = 0, corner = -1, opacity = 1, magnify = 1, shift_x = 0, shift_y = 0;
    bool fill_w = false, fill_h = false, scroll = false, scroll_horizontal = false;
    bool clipped = false, input_on = true, centered = false, aspect_height_first = false, flex_fill = true;
    Alignment child_alignment = Alignment::TopStart;
    Color fill = {0, 0, 0, -1};
    Color ink = {0, 0, 0, -1};
    Color stroke = {0, 0, 0, -1};
    std::optional<Brush> brush;
    std::optional<Brush> stroke_brush;
    Rect from_box;
    float from_part = 0;
    std::array<float, 4> radii{{-1, -1, -1, -1}};
    Action click;
    Gestures gesture;
    std::function<float(float)> pre_scroll, post_scroll;
    Action scroll_stop;
    bool scroll_chain = false;
    bool pad_set = false, click_on = true, align_set = false, preserve_focus = false, hit_block = false;
    bool reveal_focus = false;
    std::string tag;
    std::shared_ptr<detail::ScrollData> scroll_data;
};

enum class ButtonKind { Filled, Tonal, Outlined, Text };
enum class TextOverflow { Clip, Ellipsis, Visible };
struct TextOptions {
    int max_lines = 0;
    bool soft_wrap = true;
    TextAlign align = TextAlign::Start;
    TextOverflow overflow = TextOverflow::Clip;
    FontFamily family = FontFamily::Default;
    float line_height = 0;
    bool raster_scale = false;
};
class Arrangement {
public:
    enum class Mode { Start, Center, End, SpaceBetween, SpaceEvenly, SpaceAround };
    constexpr Arrangement(Mode value = Mode::Start, float space = 0)
        : mode(value), spacing(space) {}
    static const Arrangement Start;
    static const Arrangement Center;
    static const Arrangement End;
    static const Arrangement SpaceBetween;
    static const Arrangement SpaceEvenly;
    static const Arrangement SpaceAround;
    static Arrangement spacedBy(float space) {
        if (!std::isfinite(space)) throw std::invalid_argument("arrangement spacing");
        return {Mode::Start, space};
    }
    Mode mode;
    float spacing;
};
inline const Arrangement Arrangement::Start{Arrangement::Mode::Start};
inline const Arrangement Arrangement::Center{Arrangement::Mode::Center};
inline const Arrangement Arrangement::End{Arrangement::Mode::End};
inline const Arrangement Arrangement::SpaceBetween{Arrangement::Mode::SpaceBetween};
inline const Arrangement Arrangement::SpaceEvenly{Arrangement::Mode::SpaceEvenly};
inline const Arrangement Arrangement::SpaceAround{Arrangement::Mode::SpaceAround};
struct ButtonColors {
    Color container = {0, 0, 0, -1};
    Color content = {0, 0, 0, -1};
    Color outline = {0, 0, 0, -1};
    int state = 0;
};

namespace detail {
struct Signal {
    bool dirty = true;
    bool recompose_on_frame = false;
    // Every mark since the last composition came from list scrolling, so
    // unchanged rows can be moved instead of rebuilt.
    bool only_scroll = false;
    TaskSignal wake;
    // A row's own reads land here; invalidating them reruns this composition.
    std::weak_ptr<Signal> parent;
};
struct Slot {
    virtual ~Slot() = default;
    virtual std::type_index type() const = 0;
    // The composition pass that last claimed this slot.
    std::uint64_t pass = 0;
};
template<class T> struct Cell : Slot {
    explicit Cell(T initial) : value(std::move(initial)) {}
    std::type_index type() const override { return typeid(T); }
    T value;
    mutable StateObservers observers;
    bool track = false;
};
template<class T, class Tuple> struct KeyCell : Cell<T> {
    KeyCell(T value, Tuple keys) : Cell<T>(std::move(value)), keys(std::move(keys)) {}
    Tuple keys;
};
template<class T, class = void> struct has_eq : std::false_type {};
template<class T> struct has_eq<T, std::void_t<
    decltype(std::declval<const T&>() == std::declval<const T&>())>> : std::true_type {};
template<class T, class = void> struct factory_result {};
template<class T> struct factory_result<T, std::void_t<
    decltype(std::declval<T&>()())>> {
    using type = decltype(std::declval<T&>()());
};
template<class T, class = void> struct is_factory : std::false_type {};
template<class T> struct is_factory<T, std::void_t<
    typename factory_result<std::decay_t<T>>::type>> : std::true_type {};
std::pair<std::shared_ptr<Slot>, std::weak_ptr<Signal>> remember_slot(
    const std::string& key, std::type_index type,
    const std::function<std::shared_ptr<Slot>()>& create);
std::pair<std::shared_ptr<Slot>, std::weak_ptr<Signal>> remember_positional(
    std::type_index type, const std::function<std::shared_ptr<Slot>()>& create);
std::weak_ptr<Signal> currentSignal() noexcept;
Slot* local_value(const void* token, std::type_index type);
std::size_t local_mark();
void local_provide(const void* token, std::shared_ptr<Slot> value);
void local_restore(std::size_t mark);
void side_effect(Action action);
void disposable_effect(std::string key, Action enter, Action leave);
void back_handler(bool enabled, Action action);
double frameTime();
std::weak_ptr<Signal> compositionSignal();
struct LayerPlacement {
    float x, alpha;
    bool moving;
    float dp = 0;
    float shade = 0;
};
void movingBox(const Modifier& modifier, const Content& content, Alignment alignment,
               std::function<LayerPlacement(double)> sample, bool prefetch, bool window);
void list_layout(const Modifier& modifier, const Content& content);
void snack_layer(const Modifier& modifier, const Content& content, double timeout, Action onDismiss);
} // namespace detail

// State and UI operations belong to the host's UI thread. Handles remain safe
// after their composition is removed; captures never point into stack frames.
template<class T> class State {
public:
    const T& get() const {
        cell->observers.observe();
        return cell->value;
    }
    operator T() const { return get(); }
    void set(T value) const {
        if constexpr (detail::has_eq<T>::value) {
            if (cell->value == value) return;
        }
        cell->value = std::move(value);
        auto live = signal.lock();
        if (live) {
            live->dirty = true;
            live->only_scroll = false;
        }
        cell->observers.invalidate();
    }
    State(std::shared_ptr<detail::Cell<T>> data, std::weak_ptr<detail::Signal> live)
        : cell(std::move(data)), signal(std::move(live)) {}
private:
    std::shared_ptr<detail::Cell<T>> cell;
    std::weak_ptr<detail::Signal> signal;
};

template<class T, std::enable_if_t<!detail::is_factory<T>::value, int> = 0>
State<T> remember(const std::string& key, T initial) {
    auto slot = detail::remember_slot(key, typeid(T), [&] {
        return std::make_shared<detail::Cell<T>>(std::move(initial));
    });
    return State<T>(std::static_pointer_cast<detail::Cell<T>>(slot.first), slot.second);
}

template<class T, class... Keys,
         std::enable_if_t<(sizeof...(Keys) > 0) && !detail::is_factory<T>::value, int> = 0>
State<T> remember(
    const std::string& key, T initial, const Keys&... keys) {
    if (key.empty()) throw std::invalid_argument("empty state key");
    using KeyTuple = std::tuple<Keys...>;
    auto slot = detail::remember_slot(key, typeid(T), [&] {
        return std::make_shared<detail::KeyCell<T, KeyTuple>>(std::move(initial), KeyTuple(keys...));
    });
    auto cell = std::dynamic_pointer_cast<detail::KeyCell<T, KeyTuple>>(slot.first);
    if (!cell) throw std::logic_error("remember key storage type changed: " + key);
    // Compare through references so unchanged keys are never copied.
    if (cell->keys != std::tie(keys...)) {
        cell->keys = KeyTuple(keys...);
        cell->value = std::move(initial);
    }
    return State<T>(std::static_pointer_cast<detail::Cell<T>>(cell), slot.second);
}

template<class T, class Factory> State<T> rememberLazy(
    const std::string& key, Factory&& factory) {
    if (key.empty()) throw std::invalid_argument("empty state key");
    auto slot = detail::remember_slot(key, typeid(T), [&] {
        return std::make_shared<detail::Cell<T>>(factory());
    });
    return State<T>(std::static_pointer_cast<detail::Cell<T>>(slot.first), slot.second);
}

template<class T, class Factory,
         std::enable_if_t<detail::is_factory<Factory>::value &&
                          std::is_convertible<
                              typename detail::factory_result<std::decay_t<Factory>>::type, T>::value,
                          int> = 0>
State<T> remember(const std::string& key, Factory&& factory) {
    return rememberLazy<T>(key, std::forward<Factory>(factory));
}

template<class Factory,
         class T = typename detail::factory_result<std::decay_t<Factory>>::type,
         std::enable_if_t<detail::is_factory<Factory>::value, int> = 0>
State<T> remember(const std::string& key, Factory&& factory) {
    return remember<T>(key, std::forward<Factory>(factory));
}

template<class T, class Factory, class... Keys,
         std::enable_if_t<(sizeof...(Keys) > 0) && detail::is_factory<Factory>::value &&
                          std::is_convertible<
                              typename detail::factory_result<std::decay_t<Factory>>::type, T>::value,
                          int> = 0>
State<T> remember(
    const std::string& key, Factory&& factory, const Keys&... keys) {
    if (key.empty()) throw std::invalid_argument("empty state key");
    using KeyTuple = std::tuple<Keys...>;
    auto slot = detail::remember_slot(key, typeid(T), [&] {
        return std::make_shared<detail::KeyCell<T, KeyTuple>>(factory(), KeyTuple(keys...));
    });
    auto cell = std::dynamic_pointer_cast<detail::KeyCell<T, KeyTuple>>(slot.first);
    if (!cell) throw std::logic_error("remember key storage type changed: " + key);
    if (cell->keys != std::tie(keys...)) {
        cell->keys = KeyTuple(keys...);
        cell->value = factory();
    }
    return State<T>(std::static_pointer_cast<detail::Cell<T>>(cell), slot.second);
}

template<class Factory,
         class T = typename detail::factory_result<std::decay_t<Factory>>::type,
         class... Keys,
         std::enable_if_t<(sizeof...(Keys) > 0) && detail::is_factory<Factory>::value, int> = 0>
State<T> remember(const std::string& key, Factory&& factory, const Keys&... keys) {
    return remember<T>(key, std::forward<Factory>(factory), keys...);
}

template<class T> State<T> mutableStateOf(T initial) {
    auto cell = std::make_shared<detail::Cell<T>>(std::move(initial));
    cell->track = true;
    return State<T>(std::move(cell), {});
}

template<class T> State<T> rememberUpdatedState(T value) {
    auto slot = detail::remember_positional(typeid(T), [&] {
        return std::make_shared<detail::Cell<T>>(value);
    });
    auto cell = std::static_pointer_cast<detail::Cell<T>>(slot.first);
    cell->value = std::move(value);
    return State<T>(std::move(cell), slot.second);
}

template<class T> class CompositionLocal {
public:
    explicit CompositionLocal(T fallback)
        : token(std::make_shared<unsigned char>(0)), default_value(std::move(fallback)) {}
    const T& current() const {
        auto* slot = detail::local_value(token.get(), typeid(T));
        if (!slot) return default_value;
        return static_cast<detail::Cell<T>*>(slot)->value;
    }
private:
    std::shared_ptr<unsigned char> token;
    T default_value;
    template<class U> friend void CompositionLocalProvider(
        const CompositionLocal<U>&, U, const Content&);
};

template<class T> CompositionLocal<T> compositionLocalOf(T fallback) {
    return CompositionLocal<T>(std::move(fallback));
}

inline void CompositionLocalProvider(const Content& content) {
    if (content) content();
}

template<class T> void CompositionLocalProvider(
    const CompositionLocal<T>& local, T value, const Content& content) {
    const auto mark = detail::local_mark();
    detail::local_provide(local.token.get(),
                          std::make_shared<detail::Cell<T>>(std::move(value)));
    try { if (content) content(); }
    catch (...) { detail::local_restore(mark); throw; }
    detail::local_restore(mark);
}

template<class T, class... Rest,
         std::enable_if_t<(sizeof...(Rest) >= 3), int> = 0> void CompositionLocalProvider(
    const CompositionLocal<T>& local, T value, Rest&&... rest) {
    CompositionLocalProvider(local, std::move(value), [&] {
        CompositionLocalProvider(std::forward<Rest>(rest)...);
    });
}

void SideEffect(Action effect);
void DisposableEffect(const std::string& key, Action enter, Action leave);
void BackHandler(Action handler, bool enabled = true);
void BackHandler(bool enabled, Action handler);
void LaunchedEffect(const std::string& key, Task task,
                    TaskCallback on_cancel = {}, TaskErrorCallback on_error = {});
CoroutineScope rememberCoroutineScope(const std::string& key);
CoroutineScope rememberCoroutineScope();

void key(const std::string& value, const Content& content);
const Scheme& colorScheme();
Size windowSize();
// The render surface in dp, including space reserved by SafeArea.
Size fullSize();
float density();
float fontScale();
float status_h();
Size textSize(const std::string& text, float size, FontWeight weight = FontWeight::Normal,
              FontFamily family = FontFamily::Default);
Size spanSize(const std::string& text, float size, FontWeight weight, FontFamily family,
              const std::vector<FontSpan>& spans);
float textLine(float size, FontWeight weight = FontWeight::Normal, FontFamily family = FontFamily::Default);
// Scoped palette; interrupted changes continue from the currently displayed colors.
void MaterialTheme(const Scheme& target, const Content& content, float duration = .3f);
float animateFloatAsState(float target, const std::string& key, float duration = .3f);
float animateFloatAsState(float target, const std::string& key, TweenSpec spec);
float animateFloatAsState(float target, const std::string& key, SpringSpec spring);
float animateDpAsState(float target, const std::string& key, TweenSpec spec = {});
Color animateColorAsState(Color target, const std::string& key, float duration = .3f);
Color animateColorAsState(Color target, const std::string& key, TweenSpec spec);
void Column(const Modifier& modifier, const Content& content, float gap = 0);
void Column(const Modifier& modifier, const Content& content, float gap,
            Arrangement verticalArrangement, Alignment horizontalAlignment = Alignment::TopStart);
void Column(const Modifier& modifier, const Content& content, Arrangement verticalArrangement,
            Alignment horizontalAlignment = Alignment::TopStart);
void Row(const Modifier& modifier, const Content& content, float gap = 0);
void Row(const Modifier& modifier, const Content& content, float gap,
         Arrangement horizontalArrangement, Alignment verticalAlignment = Alignment::TopStart);
void Row(const Modifier& modifier, const Content& content, Arrangement horizontalArrangement,
         Alignment verticalAlignment = Alignment::TopStart);
void Box(const Modifier& modifier, const Content& content);
void Box(const Modifier& modifier, const Content& content, Alignment contentAlignment);
void ClipBox(const Modifier& modifier, const Content& content);
void FadeEdges(const Modifier& modifier, EdgeMask mask, const Content& content);
struct TurnPose {
    float radians = 0;
    Vec2 offset;
    Vec2 pivot; // Relative to the layer center.
};
using TurnAnim = std::function<TurnPose(double)>;
void TurnLayer(const Modifier& modifier, TurnAnim turn, const Content& content);
void ScatterLayer(const Modifier& modifier, std::function<float(double)> age, const Content& content);
// Turn a full-viewport page about the edge nearest the adjoining page. The
// signed position gives its translation in page widths and its rotation in quarter turns.
void PerspectivePage(float position, const Modifier& modifier, const Content& content);
// Paints a directly contained LazyColumn under the measured bars. The bottom
// edge of the top bar may overlap the list's scroll viewport by over_top dp.
// End actions float above the measured footer without shrinking the list.
void EdgeList(const Modifier& modifier, const Content& list,
              const Content& top, const Content& bottom, bool under_end, float over_top = 0,
              std::function<void(Canvas&, Rect, float)> backdrop = {}, const Content& end_actions = {});
// Keeps the panel's scroll viewport above the footer while painting its rows
// beneath it. Footer measurement supplies the underpaint extent in this layout.
void DockPane(const Modifier& modifier, const Content& panel, const Content& footer);
void Surface(const Modifier& modifier, const Content& content);
void Card(const Modifier& modifier, const Content& content);
void AnimatedVisibility(bool visible, const Modifier& modifier, const Content& content,
                        VisibilityTransition enter = fadeIn() + expandVertically(),
                        VisibilityTransition exit = fadeOut() + shrinkVertically());
inline void AnimatedVisibility(bool visible, const Content& content,
                               VisibilityTransition enter = fadeIn() + expandVertically(),
                               VisibilityTransition exit = fadeOut() + shrinkVertically()) {
    AnimatedVisibility(visible, Modifier{}, content, std::move(enter), std::move(exit));
}
void ProvideTextStyle(TextStyle style, const Content& content);
void Text(const std::string& text, float size = -1,
          const Modifier& modifier = {}, Color color = {0, 0, 0, -1},
          FontWeight weight = FontWeight::Normal);
void Text(const std::string& text, TextOptions options, float size = -1,
          const Modifier& modifier = {}, Color color = {0, 0, 0, -1},
          FontWeight weight = FontWeight::Normal);
void Image(const ImageBitmap& bitmap, const Modifier& modifier = {},
           ContentScale content_scale = ContentScale::Fit,
           Color tint = {1, 1, 1, 1});
// Paints in normal sibling order after layout. Bounds use canvas dp coordinates;
// the supplied alpha includes ancestor opacity and visibility transitions.
enum class DrawTime { Frame, Content };
void CanvasDraw(const Modifier& modifier,
                const std::function<void(Canvas&, Rect, float)>& paint,
                const Content& content = {}, DrawTime time = DrawTime::Frame);
// Lays out content and reports its text runs for painting in another layer.
void LayoutInk(const Modifier& modifier, const std::function<void(TextInk)>& sample,
               const Content& content);
// Sets the backdrop beneath system status icons from a Scaffold top slot.
void StatusBg(const ImageBitmap& bitmap);
// Use this node's painted surface to choose system status icon contrast.
void StatusTone();
void BasicTextField(const std::string& value, std::function<void(std::string)> on_value_change,
                    const Modifier& modifier = {}, TextFieldOptions options = {});
// Layout at the given dp main width, using the same shaping and wrapping as a field.
TextInk fieldInk(Canvas& canvas, const std::string& value, float width, const TextFieldOptions& options);
void Icon(IconName name, float size = 24, const Modifier& modifier = {}, Color color = {0, 0, 0, -1});
void IconButton(IconName name, Action click, const Modifier& modifier = {}, bool enabled = true);
// Reserves fixed top/bottom slots and draws the top slot's surface behind system icons.
void Scaffold(const Modifier& modifier, const Content& top_bar,
              const Content& bottom_bar, const Content& content);
// Small Material top bar; the host supplies safe-area insets separately.
void TopAppBar(const Content& title, const Modifier& modifier = {},
               const Content& nav_icon = {}, const Content& actions = {},
               const TopAppBarScrollBehavior& scroll_behavior = {});
void NavigationBar(const Modifier& modifier, const Content& content);
void NavigationBarItem(bool selected, IconName name, const std::string& label,
                       Action click, const Modifier& modifier = {}, bool enabled = true);
void Spacer(const Modifier& modifier);
void Divider(const Modifier& modifier = {});
// Apply scene-local insets without moving other scenes during navigation.
void SafeArea(Insets insets, const Modifier& modifier, const Content& content);
void Button(Action click, const Modifier& modifier, const Content& content,
            ButtonKind kind = ButtonKind::Filled, bool enabled = true,
            ButtonColors colors = {});
void Switch(bool checked, std::function<void(bool)> change,
            const Modifier& modifier = {}, bool enabled = true);
void Checkbox(bool checked, std::function<void(bool)> change,
              const Modifier& modifier = {}, bool enabled = true);
void RadioButton(bool selected, Action click,
                 const Modifier& modifier = {}, bool enabled = true);
void Slider(float value, std::function<void(float)> change,
            const Modifier& modifier = {}, float min = 0, float max = 1,
            bool enabled = true);
// A negative progress value selects the indeterminate Material indicator.
void LinearProgressIndicator(float progress = -1, const Modifier& modifier = {}, bool enabled = true);
void CircularProgressIndicator(float progress = -1, const Modifier& modifier = {}, bool enabled = true);
void Badge(const std::string& label = {}, const Modifier& modifier = {});
void BadgedBox(const Content& content, const Content& badge, const Modifier& modifier = {});
// These surfaces are rendered in window layers and capture input above their caller.
void Dialog(Action onDismiss, const Modifier& modifier, const Content& content);
void Fullscreen(Action onDismiss, const Modifier& modifier, const Content& content);
void FullscreenPaint(const Modifier& modifier, const Content& content);
enum class MenuStyle { Plain, Glass, Split };
void DropdownMenu(bool expanded, Action onDismiss, const Modifier& modifier,
                  const Content& content, const std::string& anchor = {}, bool from_top = false,
                  MenuStyle style = MenuStyle::Plain, Insets safe = {}, std::optional<Vec2> point = {});
struct SheetMotion {
    TweenSpec enter, exit;
    float delay = 0, scrim = .32f;
    bool fill_window = false, edge_to_edge = false;
};
void ModalBottomSheet(Action onDismiss, const Modifier& modifier, const Content& content,
                      const Content& handle = {}, std::optional<SheetMotion> motion = {});
void ModalBottomSheet(Action onDismiss, const Modifier& modifier, const Content& content,
                      const Content& handle, std::optional<SheetMotion> motion, Action onBack);

// Profiling: called with each animation key or state write that asks for
// another composition, and with "compose" for each composition. Empty to stop.
void traceMotion(std::function<void(const std::string&)> note);

class Engine {
public:
    explicit Engine(Canvas& canvas);
    ~Engine();
    Engine(const Engine&) = delete;
    Engine& operator=(const Engine&) = delete;
    void setContent(Content content);
    void resize(int width, int height, float density = 1);
    void fontScale(float value);
    // Insets are density-independent; pointer coordinates remain window pixels.
    void insets(Insets value);
    void scheme(const Scheme& value);
    const Scheme& scheme() const;
    void invalidate();
    // frame owns begin/end; draw permits compositing into an existing frame.
    bool frame(double seconds);
    bool draw(double seconds);
    // Absolute monotonic deadline for timed UI work, or -1 when none is pending.
    double nextWake() const;
    // Event times use the same monotonic seconds as frame(); omit for hosts
    // without timestamps. Accurate event times enable velocity-based flings.
    void pointer(Pointer phase, float x, float y, double seconds = -1);
    bool zoom(float factor, float x, float y, Vec2 delta = {});
    void zoomEnd(bool canceled);
    bool startTransform(Vec2 center);
    void transform(TransformAt value);
    void endTransform(bool canceled);
    std::optional<EditState> textInput() const;
    bool focused(const std::string& key) const;
    std::optional<TextCmd> take_text_cmd();
    bool setTextInput(EditState value);
    bool commitText(const std::string& text);
    bool setComposingText(const std::string& text);
    bool finishComposingText();
    bool deleteSurroundingText(std::size_t before, std::size_t after);
    bool empty_deletes(int count);
    bool textKey(TextKey key, bool extend = false);
    bool requestFocus(const std::string& key, bool reopen_ime = false);
    bool focusNext(bool reverse = false);
    void clearFocus();
    void cancel();
    // Dismisses the uppermost modal before the host handles scene navigation.
    bool back();
    bool modal() const;
    bool fullscreenAbove(const std::string& layer_key) const;
    bool localBack() const;
    // Cancels input and settles composition animations at the next draw.
    void settle();
    bool lightStatusBarIcons() const;
    Rect bounds(const std::string& key) const;
    // Current vertical scroll position in density-independent pixels.
    float scrollY(const std::string& key) const;
private:
    struct Impl;
    std::unique_ptr<Impl> impl;
};

} // namespace m3

#include <m3/lazy.hpp>
