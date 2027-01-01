#pragma once

#include <psp2/gxm.h>
#include <vita2d.h>

#include <cstdint>
#include <string>
#include <unordered_map>
#include <vector>

#include "render/font_atlas.hpp"
#include "render/renderer.hpp"

namespace cocoon {

// Native PS Vita SceGxm renderer implementing IRenderer.
// Uses libvita2d solely for display/context/shader-patcher bootstrap and base 2D fallback;
// custom shaders (Kawase blur + SDF Frosted Glass) load precompiled .gxp binaries embedded
// in the VPK (compiled offline via tools/shaderc inside Vita3K).
class GxmRenderer final : public IRenderer {
public:
    GxmRenderer() = default;
    ~GxmRenderer() override;

    bool init(const std::string& asset_root) override;
    void shutdown() override;

    void begin_frame(Color clear_color) override;
    void end_frame() override;

    TextureId create_coverage(int w,int h,const uint8_t* mask) override;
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

    const char* backend_name() const override {
        if (blur_ready_ && glass_ready_) return "PS Vita Native SceGxm (.gxp Blur + SDF Glass)";
        if (blur_ready_) return "PS Vita Native SceGxm (.gxp Blur Active)";
        return "PS Vita Native SceGxm (Solid Fallback - Compile .gxp)";
    }

private:
    struct PendingFree {
        vita2d_texture* tex = nullptr;
        int frames_left = 4;  // 4-frame deferral prevents Vita3K host read-after-free
    };

    bool init_blur_gxp(const std::string& asset_root);
    bool init_glass_gxp(const std::string& asset_root);
    void shutdown_custom_gxp();
    void run_blur_pass(vita2d_texture* src, vita2d_texture* dst, float step_scale);
    void drain_deferred_frees(bool force_all);
    void apply_clip_stack();
    Rect map_rect(Rect r) const;

    bool initialized_ = false;
    bool in_main_scene_ = false;
    bool in_blur_capture_ = false;
    bool blur_ready_ = false;
    bool glass_ready_ = false;

    // Blur shader (.gxp)
    std::vector<uint8_t> blur_vp_bytes_;
    std::vector<uint8_t> blur_fp_bytes_;
    SceGxmShaderPatcherId blur_vp_id_ = nullptr;
    SceGxmShaderPatcherId blur_fp_id_ = nullptr;
    SceGxmVertexProgram* blur_vp_ = nullptr;
    SceGxmFragmentProgram* blur_fp_ = nullptr;
    const SceGxmProgramParameter* blur_texel_param_ = nullptr;

    // SDF Rounded Glass shader (.gxp)
    std::vector<uint8_t> glass_vp_bytes_;
    std::vector<uint8_t> glass_fp_bytes_;
    SceGxmShaderPatcherId glass_vp_id_ = nullptr;
    SceGxmShaderPatcherId glass_fp_id_ = nullptr;
    SceGxmVertexProgram* glass_vp_ = nullptr;
    SceGxmFragmentProgram* glass_fp_ = nullptr;
    const SceGxmProgramParameter* glass_screen_param_ = nullptr;
    const SceGxmProgramParameter* glass_rect_param_ = nullptr;
    const SceGxmProgramParameter* glass_tint_param_ = nullptr;
    const SceGxmProgramParameter* glass_rim_param_ = nullptr;
    const SceGxmProgramParameter* glass_params_param_ = nullptr;

    vita2d_texture* blur_rt_[2]{nullptr, nullptr};
    SceUID blur_vb_uid_ = -1;
    SceUID blur_ib_uid_ = -1;
    void* blur_vb_ = nullptr;
    uint16_t* blur_ib_ = nullptr;

    TextureId next_tex_id_ = 1;
    std::unordered_map<TextureId, vita2d_texture*> textures_;
    std::vector<PendingFree> pending_frees_;
    std::vector<Rect> clip_stack_;
    FontAtlasManager fonts_;
};

}  // namespace cocoon
