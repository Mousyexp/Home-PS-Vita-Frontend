#pragma once

#include <ft2build.h>
#include FT_FREETYPE_H

#include <array>
#include <cstdint>
#include <string>
#include <string_view>
#include <unordered_map>

#include "render/renderer.hpp"

namespace cocoon {

struct GlyphMetrics {
    float u0 = 0, v0 = 0, u1 = 0, v1 = 0;
    float w = 0, h = 0;
    float bearing_x = 0, bearing_y = 0;
    float advance = 0;
};

struct FontAtlasPage {
    TextureId tex = kInvalidTexture;
    int tex_w = 0;
    int tex_h = 0;
    int pixel_size = 0;
    float ascender = 0;
    float line_height = 0;
    std::array<GlyphMetrics, 128> glyphs{};
};

// Shared FreeType atlas manager used by both OpenGL 3.3 and Vita GXM backends.
class FontAtlasManager {
public:
    bool init(const std::string& regular_ttf, const std::string& bold_ttf);
    void shutdown(IRenderer& renderer);

    void prebake_all(IRenderer& renderer);
    const FontAtlasPage* get_page(IRenderer& renderer, int pixel_size, bool bold);
    float measure(IRenderer& renderer, std::string_view text, float size_px, bool bold);

private:
    FT_Library ft_ = nullptr;
    FT_Face face_reg_ = nullptr;
    FT_Face face_bold_ = nullptr;
    std::unordered_map<uint32_t, FontAtlasPage> pages_;
};

}  // namespace cocoon
