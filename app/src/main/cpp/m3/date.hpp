#pragma once

#include <m3/ui.hpp>

namespace m3 {

void PlanIcon(float size, m3::Color ink);
void DateNav(const m3::Action& close, const std::function<void(std::int64_t)>& jump, float gesture);
std::string FullDate(std::int64_t when, bool clock24);
void PeriodDate(const std::string& title, std::int64_t initial, const m3::Action& close,
                const std::function<void(std::int64_t)>& apply, float gesture, bool clock24);
void HourPick(const std::string& title, int initial, int low, int high,
              const std::function<void(int)>& apply, float gesture, bool clock24);

} // namespace m3
