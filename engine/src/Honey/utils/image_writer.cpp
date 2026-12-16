#include "hnpch.h"
#include "image_writer.h"

#include <fstream>

// The engine's only copy of the implementation (tinygltf is built with TINYGLTF_NO_STB_IMAGE_WRITE).
#define STB_IMAGE_WRITE_IMPLEMENTATION
#define STBI_WRITE_NO_STDIO
#include "vendor/tinygltf/stb_image_write.h"

namespace Honey::ImageWriter {

    bool write_png(const std::filesystem::path& path, uint32_t width, uint32_t height,
                   std::span<const uint8_t> rgba, std::string& error) {
        HN_PROFILE_FUNCTION();

        if (width == 0 || height == 0 || rgba.size() != static_cast<size_t>(width) * height * 4) {
            error = "image size doesn't match its pixel data";
            return false;
        }

        std::error_code ec;
        if (path.has_parent_path()) {
            std::filesystem::create_directories(path.parent_path(), ec);
            if (ec) {
                error = "could not create " + path.parent_path().string() + ": " + ec.message();
                return false;
            }
        }

        // Written to <path>.tmp and renamed, so a failed write never damages an existing image. Through a stream
        // rather than stb's own file writing, so non-ASCII paths work on Windows.
        auto tmp = path;
        tmp += ".tmp";
        std::ofstream out(tmp, std::ios::binary | std::ios::trunc);
        if (!out) {
            error = "could not open " + tmp.string() + " for writing";
            return false;
        }
        const auto write = [](void* context, void* data, int size) {
            static_cast<std::ofstream*>(context)->write(static_cast<const char*>(data), size);
        };
        const int encoded = stbi_write_png_to_func(write, &out, static_cast<int>(width), static_cast<int>(height), 4,
                                                   rgba.data(), static_cast<int>(width * 4));
        out.close();
        if (!encoded || !out) {
            error = "could not write " + tmp.string();
            std::filesystem::remove(tmp, ec);
            return false;
        }
        std::filesystem::rename(tmp, path, ec);
        if (ec) {
            error = "could not replace " + path.string() + ": " + ec.message();
            std::error_code ignored;
            std::filesystem::remove(tmp, ignored);
            return false;
        }
        return true;
    }
}
