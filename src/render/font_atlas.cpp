#include "render/font_atlas.hpp"

#include <algorithm>
#include <cmath>
#include <vector>

namespace cocoon {

bool FontAtlasManager::init(const std::string& regular_ttf, const std::string& bold_ttf) {
    if (FT_Init_FreeType(&ft_) != 0) return false;
    if (FT_New_Face(ft_, regular_ttf.c_str(), 0, &face_reg_) != 0) {
        face_reg_ = nullptr;
        return false;
    }
    if (FT_New_Face(ft_, bold_ttf.c_str(), 0, &face_bold_) != 0) {
        face_bold_ = face_reg_;
    }
    return true;
}

void FontAtlasManager::shutdown(IRenderer& renderer) {
    for (auto& [key, page] : pages_) {
        if (page.tex != kInvalidTexture) {
            renderer.destroy_texture(page.tex);
            page.tex = kInvalidTexture;
        }
    }
    pages_.clear();
    if (face_bold_ && face_bold_ != face_reg_) FT_Done_Face(face_bold_);
    if (face_reg_) FT_Done_Face(face_reg_);
    face_bold_ = nullptr;
    face_reg_ = nullptr;
    if (ft_) {
        FT_Done_FreeType(ft_);
        ft_ = nullptr;
    }
}

namespace {
int snap_font_bucket(int pixel_size) {
    // 2x supersampled buckets so linear GPU downsampling produces crisp, noise-free Cocoon typography!
    if (pixel_size <= 15) return 28;
    if (pixel_size <= 21) return 38;
    return 52;
}
}  // namespace

void FontAtlasManager::prebake_all(IRenderer& renderer) {
    static constexpr int kBuckets[3] = {14, 18, 26};
    for (int sz : kBuckets) {
        get_page(renderer, sz, false);
        get_page(renderer, sz, true);
    }
}

const FontAtlasPage* FontAtlasManager::get_page(IRenderer& renderer, int pixel_size, bool bold) {
    if (!face_reg_) return nullptr;
    int bucket = snap_font_bucket(pixel_size);
    uint32_t key = (static_cast<uint32_t>(bucket) << 1) | (bold ? 1u : 0u);
    auto it = pages_.find(key);
    if (it != pages_.end()) return &it->second;

    FT_Face face = (bold && face_bold_) ? face_bold_ : face_reg_;
    FT_Set_Pixel_Sizes(face, 0, static_cast<FT_UInt>(bucket));

    const int atlas_w = (bucket > 40) ? 1024 : 512;
    const int atlas_h = 512;
    // CRITICAL: Fill empty texels with (255, 255, 255, 0) instead of (0, 0, 0, 0) so GPU bilinear
    // filtering NEVER blends glyph edges with black RGB (eliminates dark/noisy fringes on light UI!).
    std::vector<uint8_t> rgba(static_cast<size_t>(atlas_w) * static_cast<size_t>(atlas_h) * 4, 255);
    for (size_t i = 3; i < rgba.size(); i += 4) rgba[i] = 0;

    FontAtlasPage page{};
    page.tex_w = atlas_w;
    page.tex_h = atlas_h;
    page.pixel_size = bucket;
    page.ascender = static_cast<float>(face->size->metrics.ascender) / 64.0f;
    page.line_height = static_cast<float>(face->size->metrics.height) / 64.0f;

    constexpr int kPad = 4;
    int pen_x = kPad;
    int pen_y = kPad;
    int row_h = 0;

    for (int c = 32; c < 127; ++c) {
        if (FT_Load_Char(face, static_cast<FT_ULong>(c), FT_LOAD_RENDER | FT_LOAD_TARGET_NORMAL) != 0) continue;
        FT_GlyphSlot g = face->glyph;
        int gw = static_cast<int>(g->bitmap.width);
        int gh = static_cast<int>(g->bitmap.rows);

        if (pen_x + gw + kPad >= atlas_w) {
            pen_x = kPad;
            pen_y += row_h + kPad;
            row_h = 0;
        }
        if (pen_y + gh + kPad >= atlas_h) break;

        for (int y = 0; y < gh; ++y) {
            for (int x = 0; x < gw; ++x) {
                uint8_t raw_a = g->bitmap.buffer[y * g->bitmap.pitch + x];
                if (raw_a == 0) continue;
                // Gentle Skia-like gamma lift (0.80) so Nunito strokes look full, smooth, and crisp
                float nf = static_cast<float>(raw_a) / 255.0f;
                uint8_t a = static_cast<uint8_t>(std::clamp(std::pow(nf, 0.80f) * 255.0f + 0.5f, 0.0f, 255.0f));
                size_t idx = (static_cast<size_t>(pen_y + y) * atlas_w + (pen_x + x)) * 4;
                rgba[idx + 3] = a;
            }
        }

        auto& m = page.glyphs[static_cast<size_t>(c)];
        m.u0 = static_cast<float>(pen_x) / atlas_w;
        m.v0 = static_cast<float>(pen_y) / atlas_h;
        m.u1 = static_cast<float>(pen_x + gw) / atlas_w;
        m.v1 = static_cast<float>(pen_y + gh) / atlas_h;
        m.w = static_cast<float>(gw);
        m.h = static_cast<float>(gh);
        m.bearing_x = static_cast<float>(g->bitmap_left);
        m.bearing_y = static_cast<float>(g->bitmap_top);
        m.advance = static_cast<float>(g->advance.x) / 64.0f;

        pen_x += gw + kPad;
        row_h = std::max(row_h, gh);
    }

    page.tex = renderer.create_texture_rgba(atlas_w, atlas_h, rgba.data());
    auto [inserted, _] = pages_.emplace(key, page);
    return &inserted->second;
}

float FontAtlasManager::measure(IRenderer& renderer, std::string_view text, float size_px, bool bold) {
    const auto* page = get_page(renderer, static_cast<int>(std::round(size_px)), bold);
    if (!page) return 0.0f;
    float scale = size_px / static_cast<float>(page->pixel_size);
    float w = 0.0f;
    for (unsigned char ch : text) {
        if (ch < 32 || ch >= 127) ch = '?';
        w += page->glyphs[ch].advance * scale;
    }
    return w;
}

}  // namespace cocoon
