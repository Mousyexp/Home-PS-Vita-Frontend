#pragma once

#include <cstdint>
#include <string>
#include <vector>

namespace cocoon {

struct ImageRGBA {
    int width = 0;
    int height = 0;
    std::vector<uint8_t> pixels;
};

bool load_png_rgba(const std::string& path, ImageRGBA& out);
bool save_png_rgba(const std::string& path, int width, int height, const uint8_t* rgba_pixels, bool flip_y = false);

}  // namespace cocoon
