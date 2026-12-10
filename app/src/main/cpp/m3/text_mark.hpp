#pragma once

#include <m3/ui.hpp>

namespace m3 {

struct TextMark {
    std::size_t first, last;
    std::function<void(Canvas&, const std::vector<Rect>&, float)> paint;
};

void MarkedText(const std::string& text, TextOptions options, float size, const Modifier& mod, Color ink,
                FontWeight weight, std::shared_ptr<const TextMark> mark);
void mark_spans(std::vector<Rect>& rects, const TextMap& map, std::size_t first, std::size_t last, Rect line);
void mark_line(std::vector<Rect>& rects, Canvas& canvas, const std::string& text, std::size_t first,
               std::size_t last, Rect line, float size, FontWeight weight, FontFamily family, TextDir dir);
void TrackBox(const std::function<void(Rect)>& track);

} // namespace m3
