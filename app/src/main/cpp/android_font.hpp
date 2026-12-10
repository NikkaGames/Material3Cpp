#pragma once

#include <m3/gl.hpp>

namespace demo {

// Create and use the resolver on the Android render thread.
m3::FontFind font_find(int sdk, std::string locale = {});

} // namespace demo
