#pragma once

#include <m3/ui.hpp>

namespace m3 {

// Visibility only affects painting. The field retains its password input policy.
void pass_input(const std::string& value, std::function<void(std::string)> change,
                const Modifier& mod, TextFieldOptions options, bool visible, float tail);

} // namespace m3
