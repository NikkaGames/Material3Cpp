#pragma once

#include <m3/canvas.hpp>

namespace demo {

using AssetRead = std::function<std::vector<std::uint8_t>(const char*)>;

inline m3::ImageBitmap read_art(const AssetRead& read, const char* path) {
    auto bytes = read(path);
    if (bytes.size() < 12 || std::memcmp(bytes.data(), "CMI1", 4) != 0)
        throw std::runtime_error(std::string("Invalid image header: ") + path);
    const auto word = [&](std::size_t at) {
        return std::uint32_t(bytes[at]) | (std::uint32_t(bytes[at + 1]) << 8) |
               (std::uint32_t(bytes[at + 2]) << 16) | (std::uint32_t(bytes[at + 3]) << 24);
    };
    const auto w = word(4), h = word(8);
    if (!w || !h || w > 4096 || h > 4096 || bytes.size() != 12 + std::size_t(w) * h * 4)
        throw std::runtime_error(std::string("Invalid image dimensions: ") + path);
    bytes.erase(bytes.begin(), bytes.begin() + 12);
    return {static_cast<int>(w), static_cast<int>(h), std::move(bytes)};
}

} // namespace demo
