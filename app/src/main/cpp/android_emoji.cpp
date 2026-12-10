#include "android_emoji.hpp"

#include "android_jni.hpp"
#include <m3/emo_paint.hpp>
#include <zlib.h>
#include <list>
#include <unordered_map>
#include <android/log.h>
#include <array>
#include <cmath>
#include <memory>
#include <utility>

namespace demo {
namespace {

constexpr float emo_em = 1275.f / 1024.f;
// EmojiArt centers its 128 px assets with the Android baseline at 99.13725 px.
constexpr float emo_base = 99.13725f / 128.f;

struct EmoArt {
    static constexpr int side = 64;

    struct Offset { std::uint32_t at, size; };
    using Frame = std::pair<std::uint32_t, m3::ImageBitmap>;

    std::vector<std::uint8_t> data;
    std::unordered_map<std::string_view, Offset> slots;
    std::list<Frame> recent;
    std::unordered_map<std::uint32_t, std::list<Frame>::iterator> frames;

    explicit EmoArt(std::vector<std::uint8_t> bytes) {
        constexpr std::uint32_t header = 8, record = 9;
        const auto bad = [] { throw std::runtime_error("Invalid Telegram emoji artwork"); };
        const auto u32 = [&](std::size_t at) {
            return std::uint32_t(bytes[at]) | (std::uint32_t(bytes[at + 1]) << 8) |
                (std::uint32_t(bytes[at + 2]) << 16) | (std::uint32_t(bytes[at + 3]) << 24);
        };
        if (bytes.size() < header || bytes.size() > 16 * 1024 * 1024 ||
            std::string_view(reinterpret_cast<const char*>(bytes.data()), 4) != "EMO1") bad();
        const auto count = u32(4);
        if (count == 0 || count > 8192) bad();
        decltype(slots) index;
        index.reserve(count);
        auto pos = header;
        auto first = bytes.size();
        for (std::uint32_t i = 0; i < count; ++i) {
            if (first - pos < record) bad();
            const auto length = bytes[pos];
            const auto at = u32(pos + 1), size = u32(pos + 5);
            pos += record;
            if (length == 0 || length > 96 || length > first - pos ||
                at < pos + length || at > bytes.size() || size == 0 || size > bytes.size() - at) bad();
            const std::string_view glyph(reinterpret_cast<const char*>(bytes.data() + pos), length);
            if (!index.emplace(glyph, Offset{at, size}).second) bad();
            pos += length;
            first = std::min(first, std::size_t(at));
        }
        if (pos != first) bad();
        data.swap(bytes);
        slots.swap(index);
    }

    m3::ImageBitmap get(std::string_view glyph) {
        if (glyph.empty() || glyph.size() > 96 || glyph.find("\ufe0e") != glyph.npos) return {};
        std::string bare;
        if (glyph.find("\ufe0f") != glyph.npos) {
            bare.assign(glyph);
            for (auto at = bare.find("\ufe0f"); at != bare.npos; at = bare.find("\ufe0f", at))
                bare.erase(at, 3);
            glyph = bare;
        }
        const auto slot = slots.find(glyph);
        if (slot == slots.end()) return {};
        const auto [at, size] = slot->second;
        if (const auto frame = frames.find(at); frame != frames.end()) {
            recent.splice(recent.begin(), recent, frame->second);
            return frame->second->second;
        }
        constexpr std::size_t cap = 256;
        std::vector<std::uint8_t> rgba(side * side * 4);
        uLongf length = rgba.size();
        if (uncompress(rgba.data(), &length, data.data() + at, size) != Z_OK || length != rgba.size())
            return {};
        if (recent.size() == cap) {
            frames.erase(recent.back().first);
            recent.pop_back();
        }
        recent.emplace_front(at, m3::ImageBitmap(side, side, std::move(rgba)));
        frames.emplace(at, recent.begin());
        return recent.front().second;
    }
};

class EmoPaint {
public:
    EmoPaint(JavaVM* vm, int sdk) : vm(vm) {
        JniEnv jni(vm);
        auto* env = jni.env;
        const auto paint = jni.type("android/graphics/Paint");
        const auto rect = jni.type("android/graphics/Rect");
        const auto canvas = jni.type("android/graphics/Canvas");
        const auto bitmap = jni.type("android/graphics/Bitmap");
        const auto config = jni.type("android/graphics/Bitmap$Config");
        const auto face = jni.type("android/graphics/Typeface");
        const auto def_id = env->GetStaticFieldID(face, "DEFAULT", "Landroid/graphics/Typeface;");
        jni.check("system typeface field");
        const auto face_obj = env->GetStaticObjectField(face, def_id);
        jni.check("read system typeface");
        if (!face_obj) throw std::runtime_error("System typeface is uninitialized");

        auto paint_obj = env->NewObject(paint, jni.method(paint, "<init>", "(I)V"),
                                       jint(1 | 128)); // ANTI_ALIAS_FLAG | SUBPIXEL_TEXT_FLAG
        jni.check("create emoji paint");
        env->CallObjectMethod(paint_obj, jni.method(paint, "setTypeface",
            "(Landroid/graphics/Typeface;)Landroid/graphics/Typeface;"), face_obj);
        jni.check("select system typeface");
        env->CallVoidMethod(paint_obj, jni.method(paint, "setTextSize", "(F)V"), sample);
        jni.check("set emoji size");
        env->CallVoidMethod(paint_obj, jni.method(paint, "setColor", "(I)V"), jint(-1));
        jni.check("set emoji ink");
        measure = jni.method(paint, "measureText", "(Ljava/lang/String;)F");
        bounds = jni.method(paint, "getTextBounds", "(Ljava/lang/String;IILandroid/graphics/Rect;)V");
        if (sdk >= 23) has_glyph = jni.method(paint, "hasGlyph", "(Ljava/lang/String;)Z");
        draw = jni.method(canvas, "drawText", "(Ljava/lang/String;FFLandroid/graphics/Paint;)V");
        erase = jni.method(bitmap, "eraseColor", "(I)V");
        pixels = jni.method(bitmap, "getPixels", "([IIIIIII)V");
        constexpr const char* sides[] = {"left", "top", "right", "bottom"};
        for (std::size_t i = 0; i < edges.size(); ++i) {
            edges[i] = env->GetFieldID(rect, sides[i], "I");
            jni.check("emoji bounds field");
        }

        const auto format_id = env->GetStaticFieldID(config, "ARGB_8888", "Landroid/graphics/Bitmap$Config;");
        jni.check("emoji bitmap format");
        const auto format = env->GetStaticObjectField(config, format_id);
        jni.check("read emoji bitmap format");
        const auto make = jni.static_method(bitmap, "createBitmap",
            "(IILandroid/graphics/Bitmap$Config;)Landroid/graphics/Bitmap;");
        const auto page = env->CallStaticObjectMethod(bitmap, make, side, side, format);
        jni.check("create emoji bitmap");
        const auto surface = env->NewObject(canvas, jni.method(canvas, "<init>", "(Landroid/graphics/Bitmap;)V"), page);
        jni.check("create emoji canvas");
        const auto area = env->NewObject(rect, jni.method(rect, "<init>", "()V"));
        jni.check("create emoji bounds");
        const auto array = env->NewIntArray(side * side);
        jni.check("create emoji pixel buffer");
        const std::array<jobject, 5> locals{{paint_obj, area, surface, page, array}};
        try {
            for (std::size_t i = 0; i < refs.size(); ++i) {
                refs[i] = env->NewGlobalRef(locals[i]);
                jni.check("retain emoji drawing resources");
                if (!refs[i]) throw std::runtime_error("Missing emoji drawing resource");
            }
        } catch (...) {
            for (auto ref : refs) if (ref) env->DeleteGlobalRef(ref);
            throw;
        }
    }

    ~EmoPaint() {
        try {
            JniEnv jni(vm);
            for (auto ref : refs) if (ref) jni.env->DeleteGlobalRef(ref);
        } catch (const std::exception& error) {
            __android_log_print(ANDROID_LOG_WARN, "m3cpp", "%s", error.what());
        }
    }

    m3::EmojiInk read(std::string_view seq, EmoArt& artwork) {
        const auto wide = to_u16(seq);
        JniEnv jni(vm);
        auto* env = jni.env;
        const auto count = static_cast<jsize>(wide.size());
        const auto text = env->NewString(reinterpret_cast<const jchar*>(wide.data()), count);
        jni.check("decode emoji text");
        if (has_glyph) {
            const bool found = env->CallBooleanMethod(refs[0], has_glyph, text);
            jni.check("find system emoji");
            if (!found) return {};
        }
        const float advance = env->CallFloatMethod(refs[0], measure, text);
        jni.check("measure system emoji");
        if (!std::isfinite(advance) || advance <= 0) return {};
        env->CallVoidMethod(refs[0], bounds, text, jint(0), count, refs[1]);
        jni.check("measure emoji bounds");
        const int left = env->GetIntField(refs[1], edges[0]) - 1;
        const int top = env->GetIntField(refs[1], edges[1]) - 1;
        const int width = env->GetIntField(refs[1], edges[2]) - left + 1;
        const int height = env->GetIntField(refs[1], edges[3]) - top + 1;
        jni.check("read emoji bounds");
        if (width <= 2 || height <= 2 || width > side || height > side) return {};
        const m3::Rect box{left / sample, top / sample, width / sample, height / sample};
        auto image = artwork.get(seq);
        if (!image.empty()) return {std::move(image), box, advance / sample};

        env->CallVoidMethod(refs[3], erase, jint(0));
        jni.check("clear emoji bitmap");
        env->CallVoidMethod(refs[2], draw, text, float(-left), float(-top), refs[0]);
        jni.check("draw system emoji");
        const auto array = static_cast<jintArray>(refs[4]);
        env->CallVoidMethod(refs[3], pixels, array, jint(0), width, jint(0), jint(0), width, height);
        jni.check("read emoji bitmap");
        argb.resize(static_cast<std::size_t>(width) * height);
        env->GetIntArrayRegion(array, 0, argb.size(), argb.data());
        jni.check("copy emoji bitmap");

        std::vector<std::uint8_t> rgba(argb.size() * 4);
        bool color = false, ink = false;
        for (std::size_t i = 0; i < argb.size(); ++i) {
            const auto px = static_cast<std::uint32_t>(argb[i]);
            const auto alpha = px >> 24;
            if (!alpha) continue;
            ink = true;
            color |= (px & 0xffffff) != 0xffffff;
            rgba[i * 4] = px >> 16;
            rgba[i * 4 + 1] = px >> 8;
            rgba[i * 4 + 2] = px;
            rgba[i * 4 + 3] = alpha;
        }
        if (!ink) return {};
        return {m3::ImageBitmap(width, height, std::move(rgba)), box, advance / sample, !color};
    }

private:
    static constexpr float sample = 96;
    static constexpr jint side = 256;
    JavaVM* vm;
    std::array<jobject, 5> refs{};
    std::array<jfieldID, 4> edges{};
    jmethodID measure = nullptr, bounds = nullptr, has_glyph = nullptr;
    jmethodID draw = nullptr, erase = nullptr, pixels = nullptr;
    std::vector<jint> argb;
};

} // namespace

void bind_emo(m3::GlCanvas& canvas, JavaVM* vm, int sdk, const AssetRead& read) {
    auto art = std::make_shared<EmoArt>(read("emoji.pack"));
    // These glyphs have registered metrics in the reference renderer.
    constexpr const char* fixed[]{
        "☕", "☺", "♂", "✌", "❤", "🌈", "🌭", "🍇", "🍉", "🍌", "🍎", "🍓",
        "🍔", "🍕", "🍜", "🍟", "🍣", "🍰", "🍿", "🎉", "🏳", "🐨", "🐭", "🐮",
        "🐯", "🐰", "🐱", "🐵", "🐶", "🐷", "🐸", "🐹", "🐻", "🐼", "👀", "👋",
        "👌", "👍", "👏", "👨", "👩", "👬", "👶", "👹", "💋", "💔", "💪", "📸",
        "🔥", "🔫", "🗣", "😀", "😁", "😂", "😃", "😄", "😅", "😆", "😇", "😉",
        "😊", "😋", "😍", "😎", "😒", "😗", "😘", "😙", "😚", "😛", "😜", "😝",
        "😭", "😮", "😱", "🙀", "🙂", "🙃", "🙌", "🙏", "🤑", "🤔", "🤗", "🤝",
        "🤣", "🤩", "🤪", "🤫", "🤭", "🤷", "🥤", "🥪", "🥰", "🥲", "🦁", "🦆",
        "🦊", "🧑", "🫨", "🫩", "👎", "🤯", "🤬", "😢", "🤮", "💩", "🕊️", "🤡",
        "🥱", "🥴", "🐳", "❤️‍🔥", "🌚", "💯", "⚡", "🏆", "🤨", "😐", "🍾", "🖕",
        "😈", "😴", "🤓", "👻", "👨‍💻", "🎃", "🙈", "😨", "✍️", "🫡", "🎅", "🎄",
        "☃️", "💅", "🗿", "🆒", "💘", "🙉", "🦄", "💊", "🙊", "👾", "🤷‍♂️", "🤷‍♀️",
        "😡", "🏳️‍🌈",
    };
    for (const auto* glyph : fixed) {
        auto image = art->get(glyph);
        if (image.empty()) {
            // The original 128px male sign predates the packed artwork.
            if (std::string_view(glyph) != "♂") throw std::runtime_error("Missing registered emoji");
            image = read_art(read, "emoji_2642.rgba");
            if (image.width() != 128 || image.height() != 128)
                throw std::runtime_error("Invalid fallback emoji");
        }
        canvas.setEmoji(glyph, image, emo_em, emo_base);
    }
    canvas.set_emo_read([vm, sdk, art, paint = std::shared_ptr<EmoPaint>{}, failed = false]
                        (std::string_view seq) mutable -> m3::EmojiInk {
        if (!failed) {
            try {
                if (!paint) paint = std::make_shared<EmoPaint>(vm, sdk);
                auto ink = paint->read(seq, *art);
                if (!ink.bitmap.empty()) return ink;
            } catch (const std::exception& error) {
                failed = true;
                __android_log_print(ANDROID_LOG_WARN, "m3cpp", "System emoji unavailable: %s", error.what());
            }
        }
        auto image = art->get(seq);
        if (image.empty()) return {};
        return {std::move(image), {0, -emo_em * emo_base, emo_em, emo_em}, emo_em};
    });
    m3::set_emo_paint(canvas, [art](std::string_view seq, int) -> m3::EmoFrame { return {art->get(seq)}; });
}

} // namespace demo
