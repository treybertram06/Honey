#pragma once

#include <cstdint>
#include <filesystem>
#include <span>
#include <string>

namespace Honey::ImageWriter {

    // Writes tightly packed RGBA8 pixels (top row first) as a PNG, creating missing folders. An existing file is
    // replaced only once the new one is complete. False with a readable reason in `error` otherwise. Callable
    // from any thread.
    bool write_png(const std::filesystem::path& path, uint32_t width, uint32_t height,
                   std::span<const uint8_t> rgba, std::string& error);
}
