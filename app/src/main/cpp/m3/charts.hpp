#pragma once

#include <m3/ui.hpp>

namespace m3 {

struct StatPt {
    std::int64_t day, value;
};

// Counts use the same series order as PlotKeys. A negative first value hides a series.
struct StatView {
    std::int64_t day;
    std::array<std::int64_t, 16> counts{};
};

struct StatPlot {
    std::string title, card, plot, range;
    Color ink;
    bool line;
    std::string note{};
    bool hourly = false;
    bool line_pick = false;
    bool fit_min = false;
};

struct PlotKey { std::string label; Color ink; };
struct PlotKeys { std::string prefix; std::vector<PlotKey> rows; bool used_only = false; };

void StatChart(std::vector<StatPt> days, const StatPlot& plot);
void StatChart(const std::vector<StatView>& days, const StatPlot& plot, const PlotKeys& keys);
void WeekPlot(const std::vector<StatPt>& days, const std::string& title, const std::string& unit,
              const std::string& plural);

} // namespace m3
