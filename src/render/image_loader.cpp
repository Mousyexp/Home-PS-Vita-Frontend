#include "render/image_loader.hpp"

#include <jpeglib.h>
#include <png.h>
#include <algorithm>
#include <csetjmp>
#include <cstdio>
#include <vector>

namespace cocoon {

namespace {

void downsample_if_oversized(std::vector<uint8_t>& raw, int& w, int& h, int max_dim) {
    while (w > max_dim || h > max_dim) {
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
}

struct JpegErrMgr {
    jpeg_error_mgr pub;
    jmp_buf setjmp_buffer;
};

void jpeg_error_exit_cb(j_common_ptr cinfo) {
    auto* err = reinterpret_cast<JpegErrMgr*>(cinfo->err);
    longjmp(err->setjmp_buffer, 1);
}

// Own the buffers outside the libjpeg recovery frame so corrupt scans cannot
// jump past live C++ destructors and leak a full image on each failure.
bool decode_jpeg(FILE* fp, ImageRGBA& out, int max_dim, jpeg_decompress_struct& cinfo,
                 std::vector<uint8_t>& raw, std::vector<uint8_t>& row_rgb) {
    std::fseek(fp, 0, SEEK_SET);
    JpegErrMgr jerr{};
    cinfo.err = jpeg_std_error(&jerr.pub);
    jerr.pub.error_exit = jpeg_error_exit_cb;

    if (setjmp(jerr.setjmp_buffer)) {
        jpeg_destroy_decompress(&cinfo);
        return false;
    }

    jpeg_create_decompress(&cinfo);
    jpeg_stdio_src(&cinfo, fp);
    if (jpeg_read_header(&cinfo, TRUE) != JPEG_HEADER_OK) {
        jpeg_destroy_decompress(&cinfo);
        return false;
    }

    // Use fast DCT scaling on huge IGDB/LaunchBox banners/artworks so PS Vita never spikes RAM!
    if (uint64_t(cinfo.image_width)*cinfo.image_height > 24000000ULL) {
        jpeg_destroy_decompress(&cinfo);
        return false;
    }
    cinfo.scale_num = cinfo.scale_denom = 1;
    while (cinfo.scale_denom < 8 &&
           std::max(cinfo.image_width,cinfo.image_height) > 2u*max_dim*cinfo.scale_denom)
        cinfo.scale_denom *= 2;
    cinfo.out_color_space = JCS_RGB;
    cinfo.dct_method = JDCT_FASTEST;

    jpeg_start_decompress(&cinfo);
    int w = static_cast<int>(cinfo.output_width);
    int h = static_cast<int>(cinfo.output_height);
    if (w <= 0 || h <= 0 || w > 4096 || h > 4096) {
        jpeg_destroy_decompress(&cinfo);
        return false;
    }

    raw.resize(static_cast<size_t>(w)*h*4);
    row_rgb.resize(static_cast<size_t>(w)*3);
    while (cinfo.output_scanline < cinfo.output_height) {
        int y = static_cast<int>(cinfo.output_scanline);
        JSAMPROW row_ptr = row_rgb.data();
        jpeg_read_scanlines(&cinfo, &row_ptr, 1);
        uint8_t* dst = raw.data() + static_cast<size_t>(y) * static_cast<size_t>(w) * 4;
        for (int x = 0; x < w; ++x) {
            dst[x * 4 + 0] = row_rgb[x * 3 + 0];
            dst[x * 4 + 1] = row_rgb[x * 3 + 1];
            dst[x * 4 + 2] = row_rgb[x * 3 + 2];
            dst[x * 4 + 3] = 255;
        }
    }

    jpeg_finish_decompress(&cinfo);
    jpeg_destroy_decompress(&cinfo);

    downsample_if_oversized(raw, w, h, max_dim);
    out.width = w;
    out.height = h;
    out.pixels = std::move(raw);
    return true;
}

bool load_jpeg_rgba_fp(FILE* fp, ImageRGBA& out, int max_dim) {
    jpeg_decompress_struct cinfo{};
    std::vector<uint8_t> raw,row;
    return decode_jpeg(fp,out,max_dim,cinfo,raw,row);
}

// Some VitaSDK libpng builds have a smaller internal jmp_buf than the
// application runtime. Using png_jmpbuf then allocates a separate buffer
// and crashes in png_free_jmpbuf during teardown, even for a valid PNG.
// Keep recovery storage in our own ABI, per call, including on the art worker.
struct PngError {
    std::jmp_buf recovery;
};

void PNGCBAPI on_png_error(png_structp png, png_const_charp) {
    auto* error = static_cast<PngError*>(png_get_error_ptr(png));
    std::longjmp(error->recovery, 1);
}

// Own vectors in the caller so an image error never jumps past a destructor.
bool read_pixels(FILE* fp, png_structp png, png_infop info, PngError& error,
                 int& w, int& h, std::vector<uint8_t>& raw, std::vector<png_bytep>& rows) {
    if (setjmp(error.recovery)) return false;
    png_init_io(png, fp);
    png_set_sig_bytes(png, 8);
    png_read_info(png, info);

    w = static_cast<int>(png_get_image_width(png, info));
    h = static_cast<int>(png_get_image_height(png, info));
    if (w <= 0 || h <= 0 || w > 4096 || h > 4096) {
        return false;
    }
    if (uint64_t(w)*h > 8388608ULL) return false;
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

    if (png_get_rowbytes(png, info) != static_cast<size_t>(w) * 4) return false;
    raw.resize(static_cast<size_t>(w) * static_cast<size_t>(h) * 4);
    rows.resize(static_cast<size_t>(h));
    for (int y = 0; y < h; ++y) {
        rows[static_cast<size_t>(y)] = raw.data() + static_cast<size_t>(y) * static_cast<size_t>(w) * 4;
    }
    png_read_image(png, rows.data());

    return true;
}

bool write_pixels(FILE* fp, png_structp png, png_infop info, PngError& error,
                  int width, int height, const uint8_t* rgba_pixels, bool flip_y) {
    if (setjmp(error.recovery)) return false;
    png_init_io(png, fp);
    png_set_IHDR(png, info, static_cast<png_uint_32>(width), static_cast<png_uint_32>(height),
                 8, PNG_COLOR_TYPE_RGBA, PNG_INTERLACE_NONE, PNG_COMPRESSION_TYPE_DEFAULT,
                 PNG_FILTER_TYPE_DEFAULT);
    png_write_info(png, info);

    for (int y = 0; y < height; ++y) {
        const int sy = flip_y ? height - 1 - y : y;
        png_write_row(png, rgba_pixels + static_cast<size_t>(sy) * width * 4);
    }
    png_write_end(png, nullptr);
    return true;
}

}  // namespace

// Decodes both PNG and JPEG images transparently (keeping existing function name for zero churn).
bool load_png_rgba(const std::string& path, ImageRGBA& out) {
    // Prefilter large box scans before linear sampling on the 102px icon surface.
    // Preserve native Vita icons and keep room for the larger details view.
    int max_dim = path.find("/art/covers/") != std::string::npos ? 384 : 960;
    FILE* fp = std::fopen(path.c_str(), "rb");
    if (!fp) return false;

    uint8_t sig[8]{};
    size_t got = std::fread(sig, 1, 8, fp);
    if (got < 3) {
        std::fclose(fp);
        return false;
    }

    // JPEG magic bytes (FF D8 FF) — used by IGDB, LaunchBox, and Silk Pod previews!
    if (sig[0] == 0xFF && sig[1] == 0xD8 && sig[2] == 0xFF) {
        bool ok = load_jpeg_rgba_fp(fp, out, max_dim);
        std::fclose(fp);
        return ok;
    }

    if (got != 8 || png_sig_cmp(sig, 0, 8) != 0) {
        std::fclose(fp);
        return false;
    }

    PngError error{};
    png_structp png = png_create_read_struct(PNG_LIBPNG_VER_STRING, nullptr, nullptr, nullptr);
    png_infop info = png ? png_create_info_struct(png) : nullptr;
    int w = 0, h = 0;
    std::vector<uint8_t> raw;
    std::vector<png_bytep> rows;
    if (info) png_set_error_fn(png, &error, on_png_error, nullptr);
    const bool ok = info && read_pixels(fp, png, info, error, w, h, raw, rows);
    if (png) png_destroy_read_struct(&png, &info, nullptr);
    std::fclose(fp);
    if (!ok) return false;

    // Downsample oversized textures (>960px) so huge scraped banners/covers never exhaust PS Vita CDRAM
    downsample_if_oversized(raw, w, h, max_dim);

    out.width = w;
    out.height = h;
    out.pixels = std::move(raw);
    return true;
}

bool save_png_rgba(const std::string& path, int width, int height, const uint8_t* rgba_pixels, bool flip_y) {
    if (!rgba_pixels || width <= 0 || height <= 0) return false;
    FILE* fp = std::fopen(path.c_str(), "wb");
    if (!fp) return false;

    PngError error{};
    png_structp png = png_create_write_struct(PNG_LIBPNG_VER_STRING, nullptr, nullptr, nullptr);
    png_infop info = png ? png_create_info_struct(png) : nullptr;
    if (info) png_set_error_fn(png, &error, on_png_error, nullptr);
    const bool ok = info && write_pixels(fp, png, info, error, width, height, rgba_pixels, flip_y);
    if (png) png_destroy_write_struct(&png, &info);
    return std::fclose(fp) == 0 && ok;
}

}  // namespace cocoon
