#pragma once

#include <SDL2/SDL.h>

#include <cstdint>
#include <string>
#include <unordered_map>
#include <vector>

#include "render/font_atlas.hpp"
#include "render/renderer.hpp"

namespace cocoon {

class Gl3Renderer final : public IRenderer {
public:
    explicit Gl3Renderer(SDL_Window* window);
    ~Gl3Renderer() override;

    bool init(const std::string& asset_root) override;
    void shutdown() override;

    void begin_frame(Color clear_color) override;
    void end_frame() override;

    TextureId create_texture_rgba(int width, int height, const uint8_t* rgba_pixels) override;
    TextureId load_texture_png(const std::string& path) override;
    void destroy_texture(TextureId id) override;

    bool supports_gpu_blur() const override { return blur_ready_; }
    bool begin_blur_capture() override;
    void end_blur_capture_and_blur(float radius_scale = 1.25f) override;

    void draw_rect(Rect r, Color color, float corner_radius = 0.0f) override;
    void draw_gradient_rect(Rect r, Color top, Color bottom, float corner_radius = 0.0f) override;
    void draw_rect_outline(Rect r, Color color, float thickness, float corner_radius = 0.0f) override;
    float aspect(TextureId) const override;
    void draw_crop(Rect,TextureId,Color,float,Rect) override;
    void draw_textured_rect(Rect r, TextureId tex, Color tint = {1, 1, 1, 1}, float corner_radius = 0.0f) override;
    void draw_glass_panel(Rect r, Color tint, Color rim_color, float corner_radius,
                          SurfaceMaterial material) override;
    void draw_quad_perspective(const Vec2 pts[4], TextureId tex, Color tint = {1, 1, 1, 1}) override;

    float measure_text(std::string_view text, float size_px, bool bold = false) override;
    void draw_text(float x, float y, std::string_view text, float size_px,
                   Color color, TextAlign align = TextAlign::Left, bool bold = false) override;

    void push_clip(Rect r) override;
    void pop_clip() override;

    bool capture_screenshot_png(const std::string& out_path) override;
    const char* backend_name() const override { return "Desktop OpenGL 3.3 (GLSL)"; }

private:
    struct GlTex {
        uint32_t gl_id = 0;
        int w = 0;
        int h = 0;
    };
    struct Vertex {
        float x, y;
        float u, v;
        float r, g, b, a;
    };

    void draw_quad_internal(const Vertex verts[6], uint32_t gl_tex, int mode,
                            Rect rect, float radius, Color rim_color);
    void apply_clip_stack();

    SDL_Window* window_ = nullptr;
    SDL_GLContext gl_ctx_ = nullptr;
    std::string asset_root_;

    uint32_t quad_prog_ = 0;
    uint32_t blur_prog_ = 0;
    uint32_t quad_vao_ = 0;
    uint32_t quad_vbo_ = 0;
    uint32_t fs_vao_ = 0;
    uint32_t fs_vbo_ = 0;
    uint32_t white_tex_ = 0;

    uint32_t blur_fbo_[2]{0, 0};
    uint32_t blur_tex_[2]{0, 0};
    bool blur_ready_ = false;
    bool in_blur_capture_ = false;

    TextureId next_tex_id_ = 1;
    std::unordered_map<TextureId, GlTex> textures_;
    std::vector<Rect> clip_stack_;
    FontAtlasManager fonts_;
};

}  // namespace cocoon
