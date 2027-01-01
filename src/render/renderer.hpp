#pragma once

#include <cstdint>
#include <vector>
#include <string>
#include <string_view>

#include "core/types.hpp"

namespace cocoon {

using TextureId = uint32_t;
inline constexpr TextureId kInvalidTexture = 0;

// Small unified renderer interface:
// - Desktop implementation: OpenGL 3.3 Core + GLSL (src/render/gl3_renderer.cpp)
// - PS Vita implementation: Native SceGxm + precompiled .gxp shaders (src/render/gxm_renderer.cpp)
class IRenderer {
public:
    virtual ~IRenderer() = default;

    virtual bool init(const std::string& asset_root) = 0;
    virtual void shutdown() = 0;

    virtual void begin_frame(Color clear_color) = 0;
    virtual void end_frame() = 0;

    // Texture lifecycle (Vita backend defers frees by 4 frames for Vita3K safety).
    virtual TextureId create_texture_rgba(int width, int height, const uint8_t* rgba_pixels) = 0;
    // Coverage masks sample as white RGB with the supplied alpha.
    virtual TextureId create_coverage(int w,int h,const uint8_t* mask) {
        if(w<=0 || h<=0 || !mask)return kInvalidTexture;
        const size_t count=size_t(w)*h;
        std::vector<uint8_t> pixels(count*4,255);
        for(size_t i=0;i<count;++i)pixels[i*4+3]=mask[i];
        return create_texture_rgba(w,h,pixels.data());
    }
    virtual TextureId load_texture_png(const std::string& path) = 0;
    virtual void destroy_texture(TextureId id) = 0;

    // Low-resolution cached blur pipeline (240x136).
    // Callers render backdrop geometry between begin_blur_capture() / end_blur_capture_and_blur()
    // ONLY when backdrop content changes (dirty flag), keeping blur cost near zero while idle.
    virtual bool supports_gpu_blur() const = 0;
    virtual bool begin_blur_capture() = 0;
    virtual void end_blur_capture_and_blur(float radius_scale = 1.25f) = 0;

    // Draw primitives (logical 960x544 coordinate space, top-left origin).
    virtual void draw_rect(Rect r, Color color, float corner_radius = 0.0f) = 0;
    virtual void draw_gradient_rect(Rect r, Color top, Color bottom, float corner_radius = 0.0f) = 0;
    virtual void draw_rect_outline(Rect r, Color color, float thickness, float corner_radius = 0.0f) = 0;
    virtual float aspect(TextureId) const { return 1.f; }
    virtual void draw_crop(Rect box,TextureId tex,Color tint,float radius,Rect) {
        draw_textured_rect(box,tex,tint,radius);
    }
    virtual void draw_textured_rect(Rect r, TextureId tex, Color tint = {1, 1, 1, 1}, float corner_radius = 0.0f) = 0;

    // Draws a Frosted Glass panel sampling the cached low-res blurred backdrop when material==Glass
    // and GPU blur is available; cleanly falls back to a solid translucent panel in Solid mode.
    virtual void draw_glass_panel(Rect r, Color tint, Color rim_color, float corner_radius,
                                  SurfaceMaterial material) = 0;

    // 3D perspective quad (tl, tr, br, bl in screen pixels) for Cover Flow / Carousel tiles.
    virtual void draw_quad_perspective(const Vec2 pts[4], TextureId tex, Color tint = {1, 1, 1, 1}) = 0;

    // Crisp FreeType glyph-atlas text rendering.
    virtual float measure_text(std::string_view text, float size_px, bool bold = false) = 0;
    virtual void draw_text(float x, float y, std::string_view text, float size_px,
                           Color color, TextAlign align = TextAlign::Left, bool bold = false) = 0;

    virtual void push_clip(Rect r) = 0;
    virtual void pop_clip() = 0;

    // Optional desktop screenshot helper for automated visual verification.
    virtual bool capture_screenshot_png(const std::string& /*out_path*/) { return false; }
    virtual const char* backend_name() const = 0;
};

}  // namespace cocoon
