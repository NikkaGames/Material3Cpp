#pragma once

#include <algorithm>
#include <cstdint>
#include <iterator>
#include <string_view>

namespace m3::detail {

inline std::uint32_t next_cp(std::string_view text, std::size_t& pos) {
    if (pos >= text.size()) return 0;
    const auto first = static_cast<unsigned char>(text[pos++]);
    if (first < 0x80) return first;
    const unsigned need = first >= 0xc2 && first <= 0xdf ? 1 :
                          first >= 0xe0 && first <= 0xef ? 2 :
                          first >= 0xf0 && first <= 0xf4 ? 3 : 0;
    if (!need || need > text.size() - pos) return 0xfffd;
    std::uint32_t code = first & ((1u << (6 - need)) - 1);
    const auto stop = pos + need;
    for (auto i = pos; i < stop; ++i) {
        const auto byte = static_cast<unsigned char>(text[i]);
        if ((byte & 0xc0) != 0x80) return 0xfffd;
        code = (code << 6) | (byte & 0x3f);
    }
    pos = stop;
    if (code < (need == 1 ? 0x80u : need == 2 ? 0x800u : 0x10000u) ||
        code > 0x10ffff || (code >= 0xd800 && code <= 0xdfff)) return 0xfffd;
    return code;
}

inline std::uint32_t peek_cp(std::string_view text, std::size_t pos) { return next_cp(text, pos); }

struct EmoRange { std::uint32_t from, to; unsigned bits; };
inline constexpr EmoRange emo_ranges[]{
#include <m3/vendor/emoji/ranges.inc>
};
constexpr unsigned emo_pic = 2, emo_tone = 4;

inline unsigned emo_bits(std::uint32_t cp) {
    if (cp < 0xa9 || (cp > 0xae && cp < 0x203c) || cp > 0x1faff) return 0;
    const auto found = std::lower_bound(std::begin(emo_ranges), std::end(emo_ranges), cp,
        [](const EmoRange& row, std::uint32_t code) { return row.to < code; });
    return found != std::end(emo_ranges) && cp >= found->from ? found->bits : 0;
}

inline bool flag_cp(std::uint32_t cp) { return cp >= 0x1f1e6 && cp <= 0x1f1ff; }

inline std::size_t emo_tail(std::string_view text, std::size_t pos, unsigned bits) {
    const auto variant = peek_cp(text, pos);
    if (variant == 0xfe0f) pos += 3;
    if (bits & emo_tone) {
        const auto tone = peek_cp(text, pos);
        if (tone >= 0x1f3fb && tone <= 0x1f3ff) pos += 4;
    }
    return pos;
}

// Return the end of an emoji sequence given the byte after its first scalar.
inline std::size_t emoji_end(std::string_view text, std::size_t pos, std::uint32_t cp, unsigned bits) {
    if (pos >= text.size() || static_cast<unsigned char>(text[pos]) < 0x80) return pos;
    if (cp == '#' || cp == '*' || (cp >= '0' && cp <= '9')) {
        const auto key = emo_tail(text, pos, 0);
        return peek_cp(text, key) == 0x20e3 ? key + 3 : pos;
    }
    if (!bits) return pos;
    if (flag_cp(cp)) return flag_cp(peek_cp(text, pos)) ? pos + 4 : pos;
    if (cp == 0x1f3f4) {
        auto tag = pos;
        for (int i = 0; i < 32; ++i) {
            const auto mark = peek_cp(text, tag);
            if (mark == 0xe007f && tag != pos) return tag + 4;
            if (mark < 0xe0020 || mark > 0xe007e) break;
            tag += 4;
        }
    }
    auto end = emo_tail(text, pos, bits);
    while (end - pos < 96 && peek_cp(text, end) == 0x200d) {
        auto after = end + 3;
        const auto base = next_cp(text, after);
        const auto more = emo_bits(base);
        if (!more || flag_cp(base)) break;
        end = emo_tail(text, after, more);
    }
    return end;
}

enum class Grapheme : unsigned {
    Other, CR, LF, Control, Extend, ZWJ, Regional, Prepend, Spacing, L, V, T, LV, LVT
};
constexpr unsigned inc_mask = 48, inc_cons = 16, inc_link = 48, pic_mask = 64;
inline constexpr EmoRange graph_ranges[]{
#include <m3/vendor/emoji/grapheme.inc>
};

inline unsigned graph_prop(std::uint32_t cp) {
    if (cp == '\r') return static_cast<unsigned>(Grapheme::CR);
    if (cp == '\n') return static_cast<unsigned>(Grapheme::LF);
    if (cp < 0x20 || cp == 0x7f) return static_cast<unsigned>(Grapheme::Control);
    if (cp < 0x80) return 0;
    if (cp >= 0xac00 && cp <= 0xd7a3)
        return static_cast<unsigned>((cp - 0xac00) % 28 ? Grapheme::LVT : Grapheme::LV);
    const auto found = std::lower_bound(std::begin(graph_ranges), std::end(graph_ranges), cp,
        [](const EmoRange& row, std::uint32_t code) { return row.to < code; });
    return found != std::end(graph_ranges) && cp >= found->from ? found->bits : 0;
}

inline bool graph_join(Grapheme a, Grapheme b) {
    using G = Grapheme;
    if (a == G::L) return b == G::L || b == G::V || b == G::LV || b == G::LVT;
    if (a == G::LV || a == G::V) return b == G::V || b == G::T;
    return (a == G::LVT || a == G::T) && b == G::T;
}

inline std::size_t glyph_end(std::string_view text, std::size_t pos) {
    using G = Grapheme;
    unsigned prop = graph_prop(next_cp(text, pos));
    auto prev = static_cast<G>(prop & 15);
    unsigned regional = prev == G::Regional;
    bool pict = prop & pic_mask, pict_zwj = false;
    bool indic = (prop & inc_mask) == inc_cons, linked = false;
    while (pos < text.size()) {
        auto next = pos;
        prop = graph_prop(next_cp(text, next));
        const auto curr = static_cast<G>(prop & 15);
        const auto inc = prop & inc_mask;
        if (prev == G::CR && curr == G::LF) return next;
        if ((prev >= G::CR && prev <= G::Control) || (curr >= G::CR && curr <= G::Control))
            break;
        if (!(graph_join(prev, curr) || curr == G::Extend || curr == G::ZWJ || curr == G::Spacing ||
              prev == G::Prepend || (indic && linked && inc == inc_cons) ||
              (pict_zwj && (prop & pic_mask)) || (curr == G::Regional && (regional & 1))))
            break;
        pict_zwj = pict && curr == G::ZWJ;
        if (curr != G::Extend || (prop & pic_mask)) pict = prop & pic_mask;
        if (inc == inc_link && indic) linked = true;
        if (!inc || inc == inc_cons) {
            indic = inc == inc_cons;
            linked = false;
        }
        regional = curr == G::Regional ? regional + 1 : 0;
        pos = next;
        prev = curr;
    }
    return pos;
}

inline std::size_t glyph_prev(std::string_view text, std::size_t pos) {
    if (!pos) return 0;
    if (pos == 1) return 0;
    if (text[pos - 1] == '\n') return text[pos - 2] == '\r' ? pos - 2 : pos - 1;
    if (static_cast<unsigned char>(text[pos - 1]) < 0x80 &&
        static_cast<unsigned char>(text[pos - 2]) < 0x80) return pos - 1;
    const auto line = text.rfind('\n', pos - 1);
    auto at = line == std::string_view::npos ? 0 : line + 1;
    while (at < pos) {
        const auto next = glyph_end(text, at);
        if (next >= pos) break;
        at = next;
    }
    return at;
}
}
