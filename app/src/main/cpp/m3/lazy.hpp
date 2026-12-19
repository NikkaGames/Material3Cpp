#pragma once

#include <m3/ui.hpp>

#include <cstddef>
#include <cstdint>
#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace m3 {

namespace detail { struct LazyData; }
class LazyListScope;
class LazyGridScope;
enum class ListArrangement { Start, Center, End, SpaceBetween };
struct LazyItemInfo {
    std::size_t index = 0;
    float offset = 0;
    float size = 0;
};
struct LazyLayoutInfo {
    std::vector<LazyItemInfo> visibleItemsInfo;
    std::size_t totalItemsCount = 0;
    float viewportSize = 0;
};
struct ListMark {
    std::string key;
    float offset = 0;
};
struct GridItemSpan {
    explicit GridItemSpan(std::size_t count) : count(count) {}
    std::size_t count;
};
struct LazyGridItemSpanScope { std::size_t maxLineSpan, maxCurrentLineSpan; };

class LazyListState {
public:
    LazyListState() = default;
    std::size_t firstVisibleItemIndex() const;
    std::size_t last_visible() const;
    // Half-open bounds of the laid-out rows intersecting the viewport.
    std::pair<std::size_t, std::size_t> vis_range() const;
    float firstVisibleItemScrollOffset() const;
    float scrollOffset() const;
    bool canScrollBackward() const;
    bool canScrollForward() const;
    // Follow changes at the leading edge. A zero-index snap includes its padding.
    void pin_start() const;
    // Mount the viewport first and start prefetching beyond it after scrolling begins.
    void prefetch_on_scroll() const;
    // An empty key represents the leading edge. Unlaid or unkeyed rows have no mark.
    std::optional<ListMark> mark() const;
    void scrollToItem(std::size_t index, float scrollOffset = 0) const;
    // Align the item with the padded end of the viewport, above the list in reverse layout.
    void snap_end(std::size_t index) const;
    void animateScrollToItem(std::size_t index, float scrollOffset = 0, Action on_done = {}) const;
    void animateScrollBy(float distance) const;
    bool isScrollInProgress() const;
    LazyLayoutInfo layoutInfo() const;
    // Layout for compose-time readers that may lag a scroll. Changes reach
    // them at most every 150 ms while scrolling, and at once when it stops.
    LazyLayoutInfo coarseLayout() const;
    // Returns the supplied key for a layout index, or empty for an unkeyed item.
    std::string itemKey(std::size_t index) const;
private:
    void seek_item(std::size_t index, float offset, Action done) const;
    explicit LazyListState(std::shared_ptr<detail::LazyData> data) : data(std::move(data)) {}
    std::shared_ptr<detail::LazyData> data;
    friend class LazyListScope;
    friend LazyListState rememberLazyListState(const std::string&, std::size_t, float);
    friend void LazyColumn(const Modifier&, const LazyListState&,
                           const std::function<void(LazyListScope&)>&,
                           float, float, float, bool, ListArrangement);
    friend void LazyRow(const Modifier&, const LazyListState&,
                        const std::function<void(LazyListScope&)>&,
                        float, float, float, bool, ListArrangement);
};

LazyListState rememberLazyListState(const std::string& key,
                                    std::size_t initialIndex = 0,
                                    float initialScrollOffset = 0);

class LazyListScope {
public:
    // Reuse validated keys while the immutable snapshot defining their order is the same.
    void keys_from(std::shared_ptr<const void> snapshot) { key_src = std::move(snapshot); }
    // Measure vertical list items at their natural height, even in a shorter viewport.
    void natural_height() { full_item = true; }
    void item(const std::string& key, const Content& content);
    void item(const Content& content);
    void items(std::size_t count, const std::function<void(std::size_t)>& content);
    void items(std::size_t count, const std::function<void(std::size_t)>& content,
               const std::function<std::string(std::size_t)>& key);
    // Key storage must remain valid through the current list composition.
    void items_view(std::size_t count, const std::function<void(std::size_t)>& content,
                    const std::function<std::string_view(std::size_t)>& key);
    // Use a prefix to distinguish the same borrowed IDs in different sections.
    void items_view(std::size_t count, const std::function<void(std::size_t)>& content,
                    const std::function<std::string_view(std::size_t)>& key, std::string prefix);
    // While only the list has scrolled, rows of the last items call whose stamp
    // is unchanged are moved from the previous composition instead of rebuilt.
    // State writes, invalidation and animation still rebuild every row, and
    // neighboring keys join the stamp. Zero opts a row out.
    void reuse(std::function<std::uint64_t(std::size_t)> stamp);
    template<class T, class ContentFn>
    void items(const std::vector<T>& values, ContentFn content) {
        const auto* source = &values;
        const auto start = item_count;
        append_items(values.size(),
            [start](std::size_t index) { return "index:" + std::to_string(start + index); },
            [source, content](std::size_t index) { content((*source)[index]); }, true);
    }
    template<class T, class ContentFn, class KeyFn>
    void items(const std::vector<T>& values, ContentFn content, KeyFn key) {
        const auto* source = &values;
        append_items(values.size(),
            [source, key](std::size_t index) {
                auto value = key((*source)[index]);
                if (value.empty()) throw std::invalid_argument("empty lazy item key");
                return "key:" + value;
            }, [source, content](std::size_t index) {
                content((*source)[index]);
            }, false);
    }
private:
    bool full_item = false;
    std::shared_ptr<const void> key_src;
    using Span = std::function<std::size_t(std::size_t, std::size_t, std::size_t)>;
    struct Provider {
        std::size_t start = 0, count = 0;
        std::function<std::string(std::size_t)> key;
        std::function<void(std::size_t)> content;
        Span span;
        std::function<std::string_view(std::size_t)> view = {};
        std::string prefix = {};
        bool full_row = false;
        std::function<std::uint64_t(std::size_t)> stamp = {};
    };
    void append(std::string key, Content content, bool positional);
    void append_items(std::size_t count,
                      std::function<std::string(std::size_t)> key,
                      std::function<void(std::size_t)> content,
                      bool positional, Span span = {});
    std::size_t item_span(std::size_t index, std::size_t cols, std::size_t free) const;
    void compose_item(std::size_t index) const;
    std::uint64_t item_stamp(std::size_t index) const;
    void compose(const Modifier& modifier, const LazyListState& state,
                 bool horizontal, float spacedBy, float contentPaddingStart,
                 float contentPaddingEnd, bool reverseLayout,
                 ListArrangement arrangement, std::size_t grid_cols = 0, float grid_min = 0,
                 float col_gap = 0, float pad_left = 0, float pad_right = 0);
    std::vector<Provider> providers;
    std::size_t item_count = 0;
    bool positional_keys = true;
    std::vector<std::size_t> full_rows;
    friend class LazyGridScope;
    friend void LazyColumn(const Modifier&, const LazyListState&,
                           const std::function<void(LazyListScope&)>&,
                           float, float, float, bool, ListArrangement);
    friend void LazyRow(const Modifier&, const LazyListState&,
                        const std::function<void(LazyListScope&)>&,
                        float, float, float, bool, ListArrangement);
};

// Spacing and edge padding are in dp. Reverse layout starts content at the
// opposite edge while preserving ascending item indices.
void LazyColumn(const Modifier& modifier, const LazyListState& state,
                const std::function<void(LazyListScope&)>& content,
                float spacedBy = 0, float contentPaddingStart = 0,
                float contentPaddingEnd = 0, bool reverseLayout = false,
                ListArrangement arrangement = ListArrangement::Start);
void LazyRow(const Modifier& modifier, const LazyListState& state,
             const std::function<void(LazyListScope&)>& content,
             float spacedBy = 0, float contentPaddingStart = 0,
             float contentPaddingEnd = 0, bool reverseLayout = false,
             ListArrangement arrangement = ListArrangement::Start);

class GridCells {
public:
    static GridCells Fixed(std::size_t count);
    static GridCells Adaptive(float minSize);
private:
    GridCells(std::size_t count, float minSize) : count(count), minimum(minSize) {}
    std::size_t count;
    float minimum;
    friend class LazyGridScope;
};

struct GridPadding {
    float left = 0, top = 0, right = 0, bottom = 0;
};

using LazyGridState = LazyListState;
LazyGridState rememberLazyGridState(const std::string& key,
                                    std::size_t initialIndex = 0,
                                    float initialScrollOffset = 0);

class LazyGridScope : private LazyListScope {
public:
    using LazyListScope::keys_from;
    using LazyListScope::item;
    using LazyListScope::items;
    using LazyListScope::items_view;
    using ItemSpan = std::function<GridItemSpan(LazyGridItemSpanScope)>;
    using ItemsSpan = std::function<GridItemSpan(std::size_t, LazyGridItemSpanScope)>;

    // Keep fixed full-width headings in the cached layout between compositions.
    void full_row(const std::string& key, const Content& content);
    void item(const Content& content, const ItemSpan& span);
    void item(const std::string& key, const Content& content, const ItemSpan& span);
    void items(std::size_t count, const std::function<void(std::size_t)>& content,
               const ItemsSpan& span);
    void items(std::size_t count, const std::function<void(std::size_t)>& content,
               const std::function<std::string(std::size_t)>& key, const ItemsSpan& span);
    template<class T, class ContentFn, class KeyFn, class SpanFn>
    void items(const std::vector<T>& values, ContentFn content, KeyFn key, SpanFn span) {
        const auto* source = &values;
        items(values.size(), [source, content](std::size_t index) {
            content((*source)[index]);
        }, [source, key](std::size_t index) {
            return key((*source)[index]);
        }, [source, span](std::size_t index, LazyGridItemSpanScope scope) {
            return span((*source)[index], scope);
        });
    }
private:
    void span_last(const ItemSpan& span);
    void compose(const GridCells& columns, const Modifier& modifier, const LazyGridState& state,
                 float verticalSpacing, float horizontalSpacing, GridPadding contentPadding,
                 bool reverseLayout);
    friend void LazyVerticalGrid(const GridCells&, const Modifier&, const LazyGridState&,
                                 const std::function<void(LazyGridScope&)>&,
                                 float, float, GridPadding, bool);
};

void LazyVerticalGrid(const GridCells& columns, const Modifier& modifier, const LazyGridState& state,
                      const std::function<void(LazyGridScope&)>& content,
                      float verticalSpacing = 0, float horizontalSpacing = 0,
                      GridPadding contentPadding = {}, bool reverseLayout = false);

} // namespace m3
