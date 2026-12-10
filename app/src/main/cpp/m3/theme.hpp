#pragma once

#include <m3/ui.hpp>

namespace m3 {

// Material HCT tonal-spot scheme. RGB seed is 0xRRGGBB; contrast is [-1, 1].
Scheme colorScheme(std::uint32_t seed, bool dark = false, double contrast = 0);
// Memoizes palette generation in the current composition.
Scheme rememberColorScheme(std::uint32_t seed, bool dark = false, double contrast = 0,
                           const std::string& key = "colors");

} // namespace m3
