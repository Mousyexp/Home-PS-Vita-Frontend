#include "render/image_loader.hpp"

#include <png.h>
#include <algorithm>
#include <cstdio>
#include <vector>

namespace cocoon {

bool load_png_rgba(const std::string& path, ImageRGBA& out) {
    FILE* fp = std::fopen(path.c_str(), "rb");
    if (!fp) return false;

    uint8_t sig[8]{};
    if (std::fread(sig, 1, 8, fp) != 8 || png_sig_cmp(sig, 0, 8) != 0) {
        std::fclose(fp);
        return false;
    }

    png_structp png = png_create_read_struct(PNG_LIBPNG_VER_STRING, nullptr, nullptr, nullptr);
    if (!png) {
        std::fclose(fp);
        return false;
    }
    png_infop info = png_create_info_struct(png);
    if (!info) {
        png_destroy_read_struct(&png, nullptr, nullptr);
        std::fclose(fp);
        return false;
    }
    if (setjmp(png_jmpbuf(png))) {
        png_destroy_read_struct(&png, &info, nullptr);
        std::fclose(fp);
        return false;
    }

    png_init_io(png, fp);
    png_set_sig_bytes(png, 8);
    png_read_info(png, info);

    int w = static_cast<int>(png_get_image_width(png, info));
    int h = static_cast<int>(png_get_image_height(png, info));
    if (w <= 0 || h <= 0 || w > 4096 || h > 4096) {
        png_destroy_read_struct(&png, &info, nullptr);
        std::fclose(fp);
        return false;
    }
    png_byte color_type = png_get_color_type(png, info);
    png_byte bit_depth = png_get_bit_depth(png, info);

    if (bit_depth == 16) png_set_strip_16(png);
    if (color_type == PNG_COLOR_TYPE_PALETTE) png_set_palette_to_rgb(png);
    if (color_type == PNG_COLOR_TYPE_GRAY && bit_depth < 8) png_set_expand_gray_1_2_4_to_8(png);
    if (png_get_valid(png, info, PNG_INFO_tRNS)) png_set_tRNS_to_alpha(png);
    if (color_type == PNG_COLOR_TYPE_RGB || color_type == PNG_COLOR_TYPE_GRAY ||
        color_type == PNG_COLOR_TYPE_PALETTE) {
        png_set_filler(png, 0xFF, PNG_FILLER_AFTER);
    }
    if (color_type == PNG_COLOR_TYPE_GRAY || color_type == PNG_COLOR_TYPE_GRAY_ALPHA) {
        png_set_gray_to_rgb(png);
    }
    png_read_update_info(png, info);

    std::vector<uint8_t> raw(static_cast<size_t>(w) * static_cast<size_t>(h) * 4);
    std::vector<png_bytep> rows(static_cast<size_t>(h));
    for (int y = 0; y < h; ++y) {
        rows[static_cast<size_t>(y)] = raw.data() + static_cast<size_t>(y) * static_cast<size_t>(w) * 4;
    }
    png_read_image(png, rows.data());

    png_destroy_read_struct(&png, &info, nullptr);
    std::fclose(fp);

    // Downsample oversized textures (>1024px) so huge RetroFlow/HD covers never exhaust PS Vita CDRAM
    while (w > 1024 || h > 1024) {
        int nw = std::max(1, w / 2);
        int nh = std::max(1, h / 2);
        std::vector<uint8_t> small(static_cast<size_t>(nw) * static_cast<size_t>(nh) * 4);
        for (int y = 0; y < nh; ++y) {
            for (int x = 0; x < nw; ++x) {
                int sx = x * 2;
                int sy = y * 2;
                int sx1 = std::min(w - 1, sx + 1);
                int sy1 = std::min(h - 1, sy + 1);
                const uint8_t* p00 = &raw[(static_cast<size_t>(sy) * w + sx) * 4];
                const uint8_t* p10 = &raw[(static_cast<size_t>(sy) * w + sx1) * 4];
                const uint8_t* p01 = &raw[(static_cast<size_t>(sy1) * w + sx) * 4];
                const uint8_t* p11 = &raw[(static_cast<size_t>(sy1) * w + sx1) * 4];
                uint8_t* dst = &small[(static_cast<size_t>(y) * nw + x) * 4];
                for (int c = 0; c < 4; ++c) {
                    dst[c] = static_cast<uint8_t>((int(p00[c]) + int(p10[c]) + int(p01[c]) + int(p11[c])) >> 2);
                }
            }
        }
        raw.swap(small);
        w = nw;
        h = nh;
    }

    out.width = w;
    out.height = h;
    out.pixels = std::move(raw);
    return true;
}

bool save_png_rgba(const std::string& path, int width, int height, const uint8_t* rgba_pixels, bool flip_y) {
    if (!rgba_pixels || width <= 0 || height <= 0) return false;
    FILE* fp = std::fopen(path.c_str(), "wb");
    if (!fp) return false;

    png_structp png = png_create_write_struct(PNG_LIBPNG_VER_STRING, nullptr, nullptr, nullptr);
    if (!png) {
        std::fclose(fp);
        return false;
    }
    png_infop info = png_create_info_struct(png);
    if (!info) {
        png_destroy_write_struct(&png, nullptr);
        std::fclose(fp);
        return false;
    }
    if (setjmp(png_jmpbuf(png))) {
        png_destroy_write_struct(&png, &info);
        std::fclose(fp);
        return false;
    }

    png_init_io(png, fp);
    png_set_IHDR(png, info, static_cast<png_uint_32>(width), static_cast<png_uint_32>(height),
                 8, PNG_COLOR_TYPE_RGBA, PNG_INTERLACE_NONE, PNG_COMPRESSION_TYPE_DEFAULT,
                 PNG_FILTER_TYPE_DEFAULT);
    png_write_info(png, info);

    std::vector<png_const_bytep> rows(static_cast<size_t>(height));
    for (int y = 0; y < height; ++y) {
        int sy = flip_y ? (height - 1 - y) : y;
        rows[static_cast<size_t>(y)] = rgba_pixels + static_cast<size_t>(sy) * static_cast<size_t>(width) * 4;
    }
    png_write_image(png, const_cast<png_bytepp>(rows.data()));
    png_write_end(png, nullptr);

    png_destroy_write_struct(&png, &info);
    std::fclose(fp);
    return true;
}

}  // namespace cocoon
