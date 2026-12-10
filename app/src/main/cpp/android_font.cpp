#include "android_font.hpp"

#include <dlfcn.h>
#include <ft2build.h>
#include FT_FREETYPE_H

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdlib>
#include <fstream>
#include <iterator>
#include <limits>
#include <map>
#include <memory>
#include <string_view>

struct AFont;
struct AFontMatcher;

namespace demo {
namespace {

bool scalar(std::uint32_t cp) {
    return cp <= 0x10ffff && (cp < 0xd800 || cp > 0xdfff);
}

std::uint16_t weight(m3::FontWeight value) {
    if (value == m3::FontWeight::Bold || value == m3::FontWeight::BoldIt) return 700;
    if (value == m3::FontWeight::Medium) return 500;
    return 400;
}

bool italic(m3::FontWeight value) {
    return value == m3::FontWeight::Italic || value == m3::FontWeight::BoldIt;
}

class Cmap {
public:
    ~Cmap() { if (lib) FT_Done_FreeType(lib); }

    bool has(const m3::FontSrc& src, std::uint32_t cp) {
        auto [face, fresh] = data[src.path].try_emplace(src.index);
        if (fresh) face->second = ranges(src);
        const auto& all = face->second;
        const auto hit = std::lower_bound(all.begin(), all.end(), cp,
            [](const Range& span, std::uint32_t code) { return span.last < code; });
        return hit != all.end() && hit->first <= cp;
    }

private:
    struct Range { std::uint32_t first, last; };
    FT_Library lib = nullptr;
    std::map<std::string, std::map<std::size_t, std::vector<Range>>> data;

    std::vector<Range> ranges(const m3::FontSrc& src) {
        if (src.index > static_cast<std::size_t>(std::numeric_limits<FT_Long>::max()) ||
            (!lib && FT_Init_FreeType(&lib))) return {};
        FT_Face raw = nullptr;
        if (FT_New_Face(lib, src.path.c_str(), static_cast<FT_Long>(src.index), &raw)) return {};
        const std::unique_ptr<FT_FaceRec_, decltype(&FT_Done_Face)> face(raw, FT_Done_Face);
        if (FT_Select_Charmap(raw, FT_ENCODING_UNICODE)) return {};

        // Share coverage across weights and release the font stream after probing.
        std::vector<Range> spans;
        FT_UInt glyph;
        for (auto at = FT_Get_First_Char(raw, &glyph); glyph && at <= 0x10ffff;
             at = FT_Get_Next_Char(raw, at, &glyph)) {
            const auto cp = static_cast<std::uint32_t>(at);
            if (spans.empty() || cp != spans.back().last + 1) spans.push_back({cp, cp});
            else spans.back().last = cp;
        }
        return spans;
    }
};

struct FontApi {
    void* lib = dlopen("libandroid.so", RTLD_NOW | RTLD_LOCAL);
    template<class Fn> Fn load(const char* name) const {
        return lib ? reinterpret_cast<Fn>(dlsym(lib, name)) : nullptr;
    }
    AFontMatcher* (*create)() = load<decltype(create)>("AFontMatcher_create");
    void (*drop)(AFontMatcher*) = load<decltype(drop)>("AFontMatcher_destroy");
    void (*style)(AFontMatcher*, std::uint16_t, bool) = load<decltype(style)>("AFontMatcher_setStyle");
    void (*locales)(AFontMatcher*, const char*) = load<decltype(locales)>("AFontMatcher_setLocales");
    AFont* (*match)(const AFontMatcher*, const char*, const std::uint16_t*, std::uint32_t, std::uint32_t*) =
        load<decltype(match)>("AFontMatcher_match");
    void (*close)(AFont*) = load<decltype(close)>("AFont_close");
    const char* (*path)(const AFont*) = load<decltype(path)>("AFont_getFontFilePath");
    std::size_t (*index)(const AFont*) = load<decltype(index)>("AFont_getCollectionIndex");
    std::size_t (*axes)(const AFont*) = load<decltype(axes)>("AFont_getAxisCount");
    std::uint32_t (*tag)(const AFont*, std::uint32_t) = load<decltype(tag)>("AFont_getAxisTag");
    float (*value)(const AFont*, std::uint32_t) = load<decltype(value)>("AFont_getAxisValue");

    bool ready() const { return create && drop && style && locales && match && close && path &&
                                index && axes && tag && value; }
    ~FontApi() { if (lib) dlclose(lib); }
};

class Matcher {
public:
    Matcher(std::shared_ptr<const FontApi> code, const std::string& locale)
        : api(std::move(code)), match(api->create(), api->drop) {
        if (match && !locale.empty()) api->locales(match.get(), locale.c_str());
    }
    bool ready() const { return bool(match); }

    std::optional<m3::FontSrc> find(std::uint32_t cp, m3::FontWeight want) {
        if (!scalar(cp)) return {};
        std::array<std::uint16_t, 2> text{};
        std::uint32_t len = 1;
        if (cp <= 0xffff) text[0] = static_cast<std::uint16_t>(cp);
        else {
            const auto bits = cp - 0x10000;
            text[0] = 0xd800 + (bits >> 10);
            text[1] = 0xdc00 + (bits & 0x3ff);
            len = 2;
        }
        api->style(match.get(), weight(want), italic(want));
        auto* raw = api->match(match.get(), "sans-serif", text.data(), len, nullptr);
        if (!raw) return {};
        const std::unique_ptr<AFont, decltype(FontApi::close)> font(raw, api->close);
        const auto* path = api->path(raw);
        if (!path || !*path) return {};
        m3::FontSrc src{path, api->index(raw), {}};
        // Android returns its tofu font even for characters absent from the system.
        if (!cmap.has(src, cp)) return {};
        const auto count = api->axes(raw);
        if (count > std::numeric_limits<std::uint32_t>::max()) return {};
        src.axes.reserve(count);
        for (std::uint32_t i = 0; i < count; ++i)
            src.axes.push_back({api->tag(raw, i), api->value(raw, i)});
        return src;
    }

private:
    std::shared_ptr<const FontApi> api;
    std::unique_ptr<AFontMatcher, decltype(FontApi::drop)> match;
    Cmap cmap;
};

constexpr std::string_view ws = " \t\r\n";

std::string_view trim(std::string_view text) {
    const auto start = text.find_first_not_of(ws);
    if (start == std::string_view::npos) return {};
    return text.substr(start, text.find_last_not_of(ws) - start + 1);
}

struct XmlTag {
    std::string_view name, attrs, body;
    bool close = false, empty = false;

    std::string_view attr(std::string_view want) const {
        auto text = attrs;
        while (!text.empty()) {
            const auto key = text.substr(0, text.find_first_of(" \t\r\n="));
            text = trim(text.substr(key.size()));
            if (text.empty() || text.front() != '=') break;
            text = trim(text.substr(1));
            if (text.empty() || (text.front() != '"' && text.front() != '\'')) break;
            const auto end = text.find(text.front(), 1);
            if (end == std::string_view::npos) break;
            if (key == want) return text.substr(1, end - 1);
            text = trim(text.substr(end + 1));
        }
        return {};
    }
};

bool xml_tag(std::string_view& text, XmlTag& tag) {
    for (auto start = text.find('<'); start != std::string_view::npos; start = text.find('<')) {
        text.remove_prefix(start);
        if (text.substr(0, 4) == "<!--" || text.substr(0, 2) == "<?") {
            const auto term = text[1] == '!' ? std::string_view("-->") : std::string_view("?>");
            const auto end = text.find(term, 2);
            if (end == std::string_view::npos) return false;
            text.remove_prefix(end + term.size());
            continue;
        }
        char quote = 0;
        std::size_t end = 1;
        for (; end < text.size(); ++end) {
            const auto ch = text[end];
            if (quote) {
                if (ch == quote) quote = 0;
            } else if (ch == '"' || ch == '\'') quote = ch;
            else if (ch == '>') break;
        }
        if (end == text.size()) return false;
        auto head = trim(text.substr(1, end - 1));
        text.remove_prefix(end + 1);
        if (head.empty() || head.front() == '!') continue;
        tag = {};
        tag.close = head.front() == '/';
        tag.empty = head.back() == '/';
        if (tag.close) head.remove_prefix(1);
        if (tag.empty && !head.empty()) head.remove_suffix(1);
        tag.name = head.substr(0, head.find_first_of(ws));
        tag.attrs = trim(head.substr(tag.name.size()));
        tag.body = trim(text.substr(0, text.find('<')));
        return true;
    }
    return false;
}

std::vector<std::string> langs(std::string_view text) {
    std::vector<std::string> all;
    while (!text.empty()) {
        const auto comma = text.find(',');
        if (const auto part = trim(text.substr(0, comma)); !part.empty()) {
            auto& tag = all.emplace_back(part);
            for (auto& ch : tag) {
                if (ch >= 'A' && ch <= 'Z') ch += 'a' - 'A';
                if (ch == '_') ch = '-';
            }
        }
        if (comma == std::string_view::npos) break;
        text.remove_prefix(comma + 1);
    }
    return all;
}

std::string_view script(std::string_view tag) {
    const auto split = tag.find('-');
    const auto tail = split == std::string_view::npos ? std::string_view{} : tag.substr(split + 1);
    const auto part = tail.substr(0, tail.find('-'));
    if (part.size() == 4) return part;
    if (tag.substr(0, split) == "zh")
        return part == "tw" || part == "hk" || part == "mo" ? "hant" : "hans";
    return {};
}

int lang_fit(std::string_view want, std::string_view have) {
    if (want == have) return 4;
    const auto a = script(want), b = script(have);
    if (!a.empty() && !b.empty() && a != b) return 0;
    if (want.substr(0, want.find('-')) == have.substr(0, have.find('-')))
        return a.empty() || a != b ? 2 : 3;
    return !a.empty() && a == b ? 1 : 0;
}

using Rank = std::pair<std::size_t, int>;

Rank lang_rank(const std::vector<std::string>& want, std::string_view langs_attr) {
    const auto have = langs(langs_attr);
    for (std::size_t i = 0; i < want.size(); ++i) {
        int fit = 0;
        for (const auto& tag : have) fit = std::max(fit, lang_fit(want[i], tag));
        if (fit) return {i, -fit};
    }
    return {want.size(), 0};
}

int number(std::string_view text, int omit) {
    if (text.empty()) return omit;
    const std::string ascii(text);
    char* end = nullptr;
    const auto value = std::strtol(ascii.c_str(), &end, 10);
    return end == ascii.c_str() + ascii.size() && value >= 0 && value <= std::numeric_limits<int>::max()
        ? static_cast<int>(value) : omit;
}

void add_axis(m3::FontSrc& font, const XmlTag& xml) {
    const auto tag = xml.attr("tag");
    const std::string value(xml.attr("stylevalue"));
    if (tag.size() != 4 || value.empty()) return;
    char* end = nullptr;
    const auto coord = std::strtof(value.c_str(), &end);
    if (end != value.c_str() + value.size() || !std::isfinite(coord)) return;
    std::uint32_t code = 0;
    for (const unsigned char c : tag) code = (code << 8) | c;
    font.axes.push_back({code, coord});
}

struct CfgFont {
    m3::FontSrc src;
    int weight;
    bool italic;
};

struct Family {
    std::vector<CfgFont> fonts;
    Rank rank;
    bool sans = false, elegant = false;
};

void read_cfg(const char* path, const char* dir, const std::vector<std::string>& want,
              std::vector<Family>& groups) {
    std::ifstream file(path, std::ios::binary);
    if (!file) return;
    const std::string xml(std::istreambuf_iterator<char>(file), {});
    std::string_view input(xml);
    XmlTag tag;
    Family family;
    bool in_group = false, in_font = false;
    while (xml_tag(input, tag)) {
        if (tag.name == "family") {
            if (tag.close) {
                if (!family.fonts.empty()) groups.push_back(std::move(family));
                family = {};
                in_group = in_font = false;
            } else {
                const auto name = tag.attr("name");
                family = {};
                family.sans = name == "sans-serif";
                family.rank = lang_rank(want, tag.attr("lang"));
                family.elegant = tag.attr("variant") == "elegant";
                in_group = !tag.empty && (name.empty() || family.sans);
                in_font = false;
            }
        } else if (in_group && tag.name == "font") {
            in_font = false;
            if (tag.close || tag.body.empty() || tag.empty) continue;
            const auto target = tag.attr("fallbackFor");
            if (!target.empty() && target != "sans-serif") continue;
            const auto index = number(tag.attr("index"), 0);
            const auto wgt = number(tag.attr("weight"), 400);
            const auto font = std::string(tag.body);
            const bool italic = tag.attr("style") == "italic";
            family.fonts.push_back({{font.front() == '/' ? font : dir + font,
                                     static_cast<std::size_t>(index), {}}, std::min(wgt, 1000), italic});
            in_font = true;
        } else if (in_font && tag.name == "axis" && !tag.close) {
            add_axis(family.fonts.back().src, tag);
        }
    }
}

class Legacy {
public:
    explicit Legacy(const std::string& locale) {
        const auto want = langs(locale);
        read_cfg("/system/etc/fonts.xml", "/system/fonts/", want, groups);
        read_cfg("/vendor/etc/fonts.xml", "/vendor/fonts/", want, groups);
        std::stable_sort(groups.begin(), groups.end(), [](const Family& a, const Family& b) {
            if (a.sans != b.sans) return a.sans;
            if (a.rank != b.rank) return a.rank < b.rank;
            return a.elegant < b.elegant;
        });
    }

    std::optional<m3::FontSrc> find(std::uint32_t cp, m3::FontWeight want) {
        if (!scalar(cp)) return {};
        const int wgt = weight(want);
        for (const auto& group : groups) {
            const CfgFont* face = nullptr;
            int best = std::numeric_limits<int>::max();
            for (const auto& font : group.fonts) {
                const int diff = std::abs(wgt - font.weight) + (font.italic != italic(want) ? 1001 : 0);
                if (diff >= best || !cmap.has(font.src, cp)) continue;
                face = &font;
                best = diff;
            }
            if (face) return face->src;
        }
        return {};
    }

private:
    std::vector<Family> groups;
    Cmap cmap;
};

} // namespace

m3::FontFind font_find(int sdk, std::string locale) {
    if (sdk >= 29) {
        static const auto api = std::make_shared<const FontApi>();
        if (api->ready()) {
            auto matcher = std::make_shared<Matcher>(api, locale);
            if (matcher->ready())
                return [matcher = std::move(matcher)](std::uint32_t cp, m3::FontWeight want) {
                    return matcher->find(cp, want);
                };
        }
    }
    auto legacy = std::make_shared<Legacy>(locale);
    return [legacy = std::move(legacy)](std::uint32_t cp, m3::FontWeight want) {
        return legacy->find(cp, want);
    };
}

} // namespace demo
