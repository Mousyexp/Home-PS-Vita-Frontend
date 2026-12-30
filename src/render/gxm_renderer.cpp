#include "render/gxm_renderer.hpp"

#include <psp2/kernel/sysmem.h>

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <fstream>

#include "core/config.hpp"
#include "render/image_loader.hpp"

namespace cocoon {

namespace {

struct QuadVertex {
    float x, y;
    float u, v;
};

bool load_binary_file(const std::string& path, std::vector<uint8_t>& out) {
    std::ifstream ifs(path, std::ios::binary | std::ios::ate);
    if (!ifs) return false;
    std::streamsize sz = ifs.tellg();
    if (sz <= 0) return false;
    ifs.seekg(0, std::ios::beg);
    out.resize(static_cast<size_t>(sz));
    return static_cast<bool>(ifs.read(reinterpret_cast<char*>(out.data()), sz));
}

void* alloc_gxm_mem(SceKernelMemBlockType type, size_t size, SceGxmMemoryAttribFlags attrib, SceUID* out_uid) {
    size_t aligned = (size + 4095u) & ~4095u;
    if (type == SCE_KERNEL_MEMBLOCK_TYPE_USER_CDRAM_RW) {
        aligned = (size + 0x3FFFFu) & ~0x3FFFFu;
    }
    SceUID uid = sceKernelAllocMemBlock("cocoon_gxm", type, aligned, nullptr);
    if (uid < 0) return nullptr;
    void* mem = nullptr;
    if (sceKernelGetMemBlockBase(uid, &mem) < 0) {
        sceKernelFreeMemBlock(uid);
        return nullptr;
    }
    if (sceGxmMapMemory(mem, aligned, attrib) < 0) {
        sceKernelFreeMemBlock(uid);
        return nullptr;
    }
    *out_uid = uid;
    return mem;
}

void free_gxm_mem(SceUID& uid, void*& mem) {
    if (mem) {
        sceGxmUnmapMemory(mem);
        mem = nullptr;
    }
    if (uid >= 0) {
        sceKernelFreeMemBlock(uid);
        uid = -1;
    }
}

}  // namespace

GxmRenderer::~GxmRenderer() { shutdown(); }

bool GxmRenderer::init(const std::string& asset_root) {
    if (initialized_) return true;
    vita2d_init_advanced(8 * 1024 * 1024);
    vita2d_set_vblank_wait(1);
    initialized_ = true;

    if (init_blur_gxp(asset_root)) {
        init_glass_gxp(asset_root);
    }
    if (fonts_.init(asset_root + "/fonts/ui_regular.ttf", asset_root + "/fonts/ui_bold.ttf")) {
        fonts_.prebake_all(*this);
    }
    return true;
}

bool GxmRenderer::init_blur_gxp(const std::string& asset_root) {
    std::string vp_path = asset_root + "/../shaders/gxp/blur_v.gxp";
    std::string fp_path = asset_root + "/../shaders/gxp/blur_f.gxp";
    if (!load_binary_file(vp_path, blur_vp_bytes_)) {
        if (!load_binary_file("app0:shaders/gxp/blur_v.gxp", blur_vp_bytes_)) return false;
    }
    if (!load_binary_file(fp_path, blur_fp_bytes_)) {
        if (!load_binary_file("app0:shaders/gxp/blur_f.gxp", blur_fp_bytes_)) return false;
    }

    auto* vp_prog = reinterpret_cast<const SceGxmProgram*>(blur_vp_bytes_.data());
    auto* fp_prog = reinterpret_cast<const SceGxmProgram*>(blur_fp_bytes_.data());
    if (sceGxmProgramCheck(vp_prog) != 0 || sceGxmProgramCheck(fp_prog) != 0) return false;

    SceGxmShaderPatcher* patcher = vita2d_get_shader_patcher();
    if (!patcher) return false;

    if (sceGxmShaderPatcherRegisterProgram(patcher, vp_prog, &blur_vp_id_) != 0) return false;
    if (sceGxmShaderPatcherRegisterProgram(patcher, fp_prog, &blur_fp_id_) != 0) return false;

    const SceGxmProgramParameter* param_pos = sceGxmProgramFindParameterByName(vp_prog, "a_pos");
    const SceGxmProgramParameter* param_uv  = sceGxmProgramFindParameterByName(vp_prog, "a_uv");
    blur_texel_param_ = sceGxmProgramFindParameterByName(fp_prog, "u_texel_size");
    if (!param_pos || !param_uv || !blur_texel_param_) return false;

    SceGxmVertexAttribute attrs[2]{};
    attrs[0].streamIndex = 0;
    attrs[0].offset = 0;
    attrs[0].format = SCE_GXM_ATTRIBUTE_FORMAT_F32;
    attrs[0].componentCount = 2;
    attrs[0].regIndex = sceGxmProgramParameterGetResourceIndex(param_pos);

    attrs[1].streamIndex = 0;
    attrs[1].offset = sizeof(float) * 2;
    attrs[1].format = SCE_GXM_ATTRIBUTE_FORMAT_F32;
    attrs[1].componentCount = 2;
    attrs[1].regIndex = sceGxmProgramParameterGetResourceIndex(param_uv);

    SceGxmVertexStream stream{};
    stream.stride = sizeof(QuadVertex);
    stream.indexSource = SCE_GXM_INDEX_SOURCE_INDEX_16BIT;

    if (sceGxmShaderPatcherCreateVertexProgram(
            patcher, blur_vp_id_, attrs, 2, &stream, 1, &blur_vp_) != 0) {
        return false;
    }
    if (sceGxmShaderPatcherCreateFragmentProgram(
            patcher, blur_fp_id_, SCE_GXM_OUTPUT_REGISTER_FORMAT_UCHAR4,
            SCE_GXM_MULTISAMPLE_NONE, nullptr, vp_prog, &blur_fp_) != 0) {
        return false;
    }

    // Two low-resolution (240x136) render targets in CDRAM for ping-pong Kawase blur
    vita2d_texture_set_alloc_memblock_type(SCE_KERNEL_MEMBLOCK_TYPE_USER_CDRAM_RW);
    blur_rt_[0] = vita2d_create_empty_texture_rendertarget(
        config::kBlurWidth, config::kBlurHeight, SCE_GXM_TEXTURE_FORMAT_A8B8G8R8);
    blur_rt_[1] = vita2d_create_empty_texture_rendertarget(
        config::kBlurWidth, config::kBlurHeight, SCE_GXM_TEXTURE_FORMAT_A8B8G8R8);
    if (!blur_rt_[0] || !blur_rt_[1]) return false;

    for (int i = 0; i < 2; ++i) {
        vita2d_texture_set_filters(blur_rt_[i], SCE_GXM_TEXTURE_FILTER_LINEAR, SCE_GXM_TEXTURE_FILTER_LINEAR);
    }

    blur_vb_ = alloc_gxm_mem(SCE_KERNEL_MEMBLOCK_TYPE_USER_RW_UNCACHE, sizeof(QuadVertex) * 4,
                             SCE_GXM_MEMORY_ATTRIB_READ, &blur_vb_uid_);
    void* ib_raw = alloc_gxm_mem(SCE_KERNEL_MEMBLOCK_TYPE_USER_RW_UNCACHE, sizeof(uint16_t) * 6,
                                 SCE_GXM_MEMORY_ATTRIB_READ, &blur_ib_uid_);
    blur_ib_ = static_cast<uint16_t*>(ib_raw);
    if (!blur_vb_ || !blur_ib_) return false;

    auto* verts = static_cast<QuadVertex*>(blur_vb_);
    verts[0] = {-1.0f,  1.0f, 0.0f, 0.0f};
    verts[1] = { 1.0f,  1.0f, 1.0f, 0.0f};
    verts[2] = { 1.0f, -1.0f, 1.0f, 1.0f};
    verts[3] = {-1.0f, -1.0f, 0.0f, 1.0f};
    blur_ib_[0] = 0; blur_ib_[1] = 1; blur_ib_[2] = 2;
    blur_ib_[3] = 0; blur_ib_[4] = 2; blur_ib_[5] = 3;

    blur_ready_ = true;
    return true;
}

bool GxmRenderer::init_glass_gxp(const std::string& asset_root) {
    std::string vp_path = asset_root + "/../shaders/gxp/glass_v.gxp";
    std::string fp_path = asset_root + "/../shaders/gxp/glass_f.gxp";
    if (!load_binary_file(vp_path, glass_vp_bytes_)) {
        if (!load_binary_file("app0:shaders/gxp/glass_v.gxp", glass_vp_bytes_)) return false;
    }
    if (!load_binary_file(fp_path, glass_fp_bytes_)) {
        if (!load_binary_file("app0:shaders/gxp/glass_f.gxp", glass_fp_bytes_)) return false;
    }

    auto* vp_prog = reinterpret_cast<const SceGxmProgram*>(glass_vp_bytes_.data());
    auto* fp_prog = reinterpret_cast<const SceGxmProgram*>(glass_fp_bytes_.data());
    if (sceGxmProgramCheck(vp_prog) != 0 || sceGxmProgramCheck(fp_prog) != 0) return false;

    SceGxmShaderPatcher* patcher = vita2d_get_shader_patcher();
    if (!patcher) return false;

    if (sceGxmShaderPatcherRegisterProgram(patcher, vp_prog, &glass_vp_id_) != 0) return false;
    if (sceGxmShaderPatcherRegisterProgram(patcher, fp_prog, &glass_fp_id_) != 0) return false;

    const SceGxmProgramParameter* param_pos = sceGxmProgramFindParameterByName(vp_prog, "a_pos");
    const SceGxmProgramParameter* param_uv  = sceGxmProgramFindParameterByName(vp_prog, "a_uv");
    glass_screen_param_ = sceGxmProgramFindParameterByName(vp_prog, "u_screen_size");
    glass_rect_param_   = sceGxmProgramFindParameterByName(fp_prog, "u_rect");
    glass_tint_param_   = sceGxmProgramFindParameterByName(fp_prog, "u_tint");
    glass_rim_param_    = sceGxmProgramFindParameterByName(fp_prog, "u_rim_color");
    glass_params_param_ = sceGxmProgramFindParameterByName(fp_prog, "u_params");
    if (!param_pos || !param_uv || !glass_screen_param_ || !glass_rect_param_ ||
        !glass_tint_param_ || !glass_rim_param_ || !glass_params_param_) {
        return false;
    }

    SceGxmVertexAttribute attrs[2]{};
    attrs[0].streamIndex = 0;
    attrs[0].offset = 0;
    attrs[0].format = SCE_GXM_ATTRIBUTE_FORMAT_F32;
    attrs[0].componentCount = 2;
    attrs[0].regIndex = sceGxmProgramParameterGetResourceIndex(param_pos);

    attrs[1].streamIndex = 0;
    attrs[1].offset = sizeof(float) * 2;
    attrs[1].format = SCE_GXM_ATTRIBUTE_FORMAT_F32;
    attrs[1].componentCount = 2;
    attrs[1].regIndex = sceGxmProgramParameterGetResourceIndex(param_uv);

    SceGxmVertexStream stream{};
    stream.stride = sizeof(QuadVertex);
    stream.indexSource = SCE_GXM_INDEX_SOURCE_INDEX_16BIT;

    SceGxmBlendInfo blend{};
    blend.colorFunc = SCE_GXM_BLEND_FUNC_ADD;
    blend.alphaFunc = SCE_GXM_BLEND_FUNC_ADD;
    blend.colorSrc = SCE_GXM_BLEND_FACTOR_SRC_ALPHA;
    blend.colorDst = SCE_GXM_BLEND_FACTOR_ONE_MINUS_SRC_ALPHA;
    blend.alphaSrc = SCE_GXM_BLEND_FACTOR_ONE;
    blend.alphaDst = SCE_GXM_BLEND_FACTOR_ONE_MINUS_SRC_ALPHA;
    blend.colorMask = SCE_GXM_COLOR_MASK_ALL;

    if (sceGxmShaderPatcherCreateVertexProgram(
            patcher, glass_vp_id_, attrs, 2, &stream, 1, &glass_vp_) != 0) {
        return false;
    }
    if (sceGxmShaderPatcherCreateFragmentProgram(
            patcher, glass_fp_id_, SCE_GXM_OUTPUT_REGISTER_FORMAT_UCHAR4,
            SCE_GXM_MULTISAMPLE_NONE, &blend, vp_prog, &glass_fp_) != 0) {
        return false;
    }

    glass_ready_ = true;
    return true;
}

void GxmRenderer::shutdown_custom_gxp() {
    blur_ready_ = false;
    glass_ready_ = false;
    SceGxmShaderPatcher* patcher = vita2d_get_shader_patcher();
    if (patcher) {
        if (glass_vp_) { sceGxmShaderPatcherReleaseVertexProgram(patcher, glass_vp_); glass_vp_ = nullptr; }
        if (glass_fp_) { sceGxmShaderPatcherReleaseFragmentProgram(patcher, glass_fp_); glass_fp_ = nullptr; }
        if (glass_vp_id_) { sceGxmShaderPatcherUnregisterProgram(patcher, glass_vp_id_); glass_vp_id_ = nullptr; }
        if (glass_fp_id_) { sceGxmShaderPatcherUnregisterProgram(patcher, glass_fp_id_); glass_fp_id_ = nullptr; }

        if (blur_vp_) { sceGxmShaderPatcherReleaseVertexProgram(patcher, blur_vp_); blur_vp_ = nullptr; }
        if (blur_fp_) { sceGxmShaderPatcherReleaseFragmentProgram(patcher, blur_fp_); blur_fp_ = nullptr; }
        if (blur_vp_id_) { sceGxmShaderPatcherUnregisterProgram(patcher, blur_vp_id_); blur_vp_id_ = nullptr; }
        if (blur_fp_id_) { sceGxmShaderPatcherUnregisterProgram(patcher, blur_fp_id_); blur_fp_id_ = nullptr; }
    }
    for (int i = 0; i < 2; ++i) {
        if (blur_rt_[i]) {
            vita2d_free_texture(blur_rt_[i]);
            blur_rt_[i] = nullptr;
        }
    }
    void* ib_raw = blur_ib_;
    free_gxm_mem(blur_vb_uid_, blur_vb_);
    free_gxm_mem(blur_ib_uid_, ib_raw);
    blur_ib_ = nullptr;
}

void GxmRenderer::shutdown() {
    if (!initialized_) return;
    vita2d_wait_rendering_done();
    fonts_.shutdown(*this);
    for (auto& [id, tex] : textures_) {
        if (tex) vita2d_free_texture(tex);
    }
    textures_.clear();
    drain_deferred_frees(true);
    shutdown_custom_gxp();
    vita2d_fini();
    initialized_ = false;
}

void GxmRenderer::begin_frame(Color clear_color) {
    clip_stack_.clear();
    vita2d_set_clear_color(clear_color.to_abgr8());
    vita2d_start_drawing();
    vita2d_clear_screen();
    in_main_scene_ = true;
}

void GxmRenderer::end_frame() {
    if (in_main_scene_) {
        vita2d_disable_clipping();
        vita2d_end_drawing();
        in_main_scene_ = false;
    }
    vita2d_swap_buffers();
    drain_deferred_frees(false);
}

void GxmRenderer::drain_deferred_frees(bool force_all) {
    for (auto it = pending_frees_.begin(); it != pending_frees_.end();) {
        it->frames_left--;
        if (force_all || it->frames_left <= 0) {
            if (it->tex) vita2d_free_texture(it->tex);
            it = pending_frees_.erase(it);
        } else {
            ++it;
        }
    }
}

TextureId GxmRenderer::create_texture_rgba(int width, int height, const uint8_t* rgba_pixels) {
    if (width <= 0 || height <= 0 || !rgba_pixels) return kInvalidTexture;
    // Prefer USER_RW_UNCACHE to avoid PS Vita CDRAM 256KiB alignment fragmentation/exhaustion;
    // only place large 960x544 backdrops (>1 MiB) in CDRAM with automatic USER_RW_UNCACHE fallback.
    const size_t approx_bytes = static_cast<size_t>(width) * static_cast<size_t>(height) * 4;
    const bool try_cdram = (approx_bytes >= (1024u * 1024u));
    vita2d_texture_set_alloc_memblock_type(
        try_cdram ? SCE_KERNEL_MEMBLOCK_TYPE_USER_CDRAM_RW
                  : SCE_KERNEL_MEMBLOCK_TYPE_USER_RW_UNCACHE);

    vita2d_texture* tex = vita2d_create_empty_texture_format(
        static_cast<unsigned int>(width), static_cast<unsigned int>(height),
        SCE_GXM_TEXTURE_FORMAT_A8B8G8R8);
    if (!tex && try_cdram) {
        vita2d_texture_set_alloc_memblock_type(SCE_KERNEL_MEMBLOCK_TYPE_USER_RW_UNCACHE);
        tex = vita2d_create_empty_texture_format(
            static_cast<unsigned int>(width), static_cast<unsigned int>(height),
            SCE_GXM_TEXTURE_FORMAT_A8B8G8R8);
    }
    if (!tex) return kInvalidTexture;

    vita2d_texture_set_filters(tex, SCE_GXM_TEXTURE_FILTER_LINEAR, SCE_GXM_TEXTURE_FILTER_LINEAR);
    uint8_t* dst = static_cast<uint8_t*>(vita2d_texture_get_datap(tex));
    const unsigned int stride = vita2d_texture_get_stride(tex);
    const size_t row_bytes = static_cast<size_t>(width) * 4;
    for (int y = 0; y < height; ++y) {
        std::memcpy(dst + static_cast<size_t>(y) * stride,
                    rgba_pixels + static_cast<size_t>(y) * row_bytes, row_bytes);
    }

    TextureId tid = next_tex_id_++;
    textures_[tid] = tex;
    return tid;
}

TextureId GxmRenderer::load_texture_png(const std::string& path) {
    ImageRGBA img;
    if (!load_png_rgba(path, img)) return kInvalidTexture;
    return create_texture_rgba(img.width, img.height, img.pixels.data());
}

void GxmRenderer::destroy_texture(TextureId id) {
    auto it = textures_.find(id);
    if (it == textures_.end()) return;
    pending_frees_.push_back(PendingFree{it->second, 6});
    textures_.erase(it);
}

bool GxmRenderer::begin_blur_capture() {
    if (!blur_ready_) return false;
    if (in_main_scene_) {
        vita2d_disable_clipping();
        vita2d_end_drawing();
        in_main_scene_ = false;
    }
    vita2d_start_drawing_advanced(blur_rt_[0], SCE_GXM_SCENE_VERTEX_WAIT_FOR_DEPENDENCY);
    vita2d_clear_screen();
    in_blur_capture_ = true;
    return true;
}

void GxmRenderer::run_blur_pass(vita2d_texture* src, vita2d_texture* dst, float step_scale) {
    vita2d_start_drawing_advanced(dst, SCE_GXM_SCENE_VERTEX_WAIT_FOR_DEPENDENCY);
    SceGxmContext* ctx = vita2d_get_context();

    sceGxmSetVertexProgram(ctx, blur_vp_);
    sceGxmSetFragmentProgram(ctx, blur_fp_);

    void* uniform_buf = nullptr;
    if (sceGxmReserveFragmentDefaultUniformBuffer(ctx, &uniform_buf) == 0 && uniform_buf) {
        float texel[2] = {
            (step_scale / static_cast<float>(config::kBlurWidth)),
            (step_scale / static_cast<float>(config::kBlurHeight)),
        };
        sceGxmSetUniformDataF(uniform_buf, blur_texel_param_, 0, 2, texel);
    }

    sceGxmSetFragmentTexture(ctx, 0, &src->gxm_tex);
    sceGxmSetVertexStream(ctx, 0, blur_vb_);
    sceGxmDraw(ctx, SCE_GXM_PRIMITIVE_TRIANGLES, SCE_GXM_INDEX_FORMAT_U16, blur_ib_, 6);

    vita2d_end_drawing();
}

void GxmRenderer::end_blur_capture_and_blur(float radius_scale) {
    if (!in_blur_capture_) return;
    in_blur_capture_ = false;
    vita2d_end_drawing();

    run_blur_pass(blur_rt_[0], blur_rt_[1], 1.0f * radius_scale);
    run_blur_pass(blur_rt_[1], blur_rt_[0], 2.0f * radius_scale);

    vita2d_start_drawing_advanced(nullptr, SCE_GXM_SCENE_VERTEX_WAIT_FOR_DEPENDENCY);
    in_main_scene_ = true;
    apply_clip_stack();
}

Rect GxmRenderer::map_rect(Rect r) const {
    if (!in_blur_capture_) return r;
    const float sx = static_cast<float>(config::kBlurWidth) / config::kScreenWidth;
    const float sy = static_cast<float>(config::kBlurHeight) / config::kScreenHeight;
    return {r.x * sx, r.y * sy, r.w * sx, r.h * sy};
}

void GxmRenderer::draw_rect(Rect r, Color color, float corner_radius) {
    Rect m = map_rect(r);
    uint32_t c = color.to_abgr8();
    float rad = std::min(corner_radius, std::min(m.w, m.h) * 0.5f);
    if (rad <= 2.0f || in_blur_capture_) {
        vita2d_draw_rectangle(m.x, m.y, m.w, m.h, c);
        return;
    }
    vita2d_draw_rectangle(m.x + rad, m.y, m.w - 2.0f * rad, m.h, c);
    vita2d_draw_rectangle(m.x, m.y + rad, rad, m.h - 2.0f * rad, c);
    vita2d_draw_rectangle(m.x + m.w - rad, m.y + rad, rad, m.h - 2.0f * rad, c);
    vita2d_draw_fill_circle(m.x + rad, m.y + rad, rad, c);
    vita2d_draw_fill_circle(m.x + m.w - rad, m.y + rad, rad, c);
    vita2d_draw_fill_circle(m.x + rad, m.y + m.h - rad, rad, c);
    vita2d_draw_fill_circle(m.x + m.w - rad, m.y + m.h - rad, rad, c);
}

void GxmRenderer::draw_gradient_rect(Rect r, Color top, Color bottom, float corner_radius) {
    Rect m = map_rect(r);
    uint32_t c_top = top.to_abgr8();
    uint32_t c_bot = bottom.to_abgr8();
    float rad = std::min(corner_radius, std::min(m.w, m.h) * 0.5f);

    if (rad <= 2.0f || in_blur_capture_) {
        // 1-draw-call hardware linear gradient quad (zero banding, huge 60fps speedup on Vita!)
        auto* v = static_cast<vita2d_color_vertex*>(
            vita2d_pool_memalign(sizeof(vita2d_color_vertex) * 4, sizeof(vita2d_color_vertex)));
        if (v) {
            v[0] = {m.x,       m.y,       0.5f, c_top};
            v[1] = {m.x + m.w, m.y,       0.5f, c_top};
            v[2] = {m.x,       m.y + m.h, 0.5f, c_bot};
            v[3] = {m.x + m.w, m.y + m.h, 0.5f, c_bot};
            vita2d_draw_array(SCE_GXM_PRIMITIVE_TRIANGLE_STRIP, v, 4);
            return;
        }
    }

    // Rounded vertical gradient in 3 lightweight strips + 4 corner circles (1/3 the vertex cost of 8 bands!)
    Color mid{
        (top.r + bottom.r) * 0.5f,
        (top.g + bottom.g) * 0.5f,
        (top.b + bottom.b) * 0.5f,
        (top.a + bottom.a) * 0.5f,
    };
    uint32_t c_mid = mid.to_abgr8();
    vita2d_draw_fill_circle(m.x + rad,       m.y + rad,       rad, c_top);
    vita2d_draw_fill_circle(m.x + m.w - rad, m.y + rad,       rad, c_top);
    vita2d_draw_fill_circle(m.x + rad,       m.y + m.h - rad, rad, c_bot);
    vita2d_draw_fill_circle(m.x + m.w - rad, m.y + m.h - rad, rad, c_bot);
    vita2d_draw_rectangle(m.x + rad, m.y, m.w - 2.0f * rad, rad + 0.5f, c_top);
    vita2d_draw_rectangle(m.x + rad, m.y + m.h - rad, m.w - 2.0f * rad, rad, c_bot);

    auto* v = static_cast<vita2d_color_vertex*>(
        vita2d_pool_memalign(sizeof(vita2d_color_vertex) * 4, sizeof(vita2d_color_vertex)));
    if (v) {
        v[0] = {m.x,       m.y + rad,       0.5f, c_top};
        v[1] = {m.x + m.w, m.y + rad,       0.5f, c_top};
        v[2] = {m.x,       m.y + m.h - rad, 0.5f, c_bot};
        v[3] = {m.x + m.w, m.y + m.h - rad, 0.5f, c_bot};
        vita2d_draw_array(SCE_GXM_PRIMITIVE_TRIANGLE_STRIP, v, 4);
    } else {
        vita2d_draw_rectangle(m.x, m.y + rad, m.w, m.h - 2.0f * rad, c_mid);
    }
}

void GxmRenderer::draw_rect_outline(Rect r, Color color, float thickness, float corner_radius) {
    float t = std::max(1.0f, thickness);
    float rad = std::min(corner_radius, std::min(r.w, r.h) * 0.5f);
    if (rad <= 2.0f || in_blur_capture_) {
        draw_rect({r.x, r.y, r.w, t}, color);
        draw_rect({r.x, r.y + r.h - t, r.w, t}, color);
        draw_rect({r.x, r.y + t, t, std::max(0.0f, r.h - 2.0f * t)}, color);
        draw_rect({r.x + r.w - t, r.y + t, t, std::max(0.0f, r.h - 2.0f * t)}, color);
        return;
    }
    // Straight segments between corner tangents + smooth quarter-circle arcs
    draw_rect({r.x + rad, r.y, std::max(0.0f, r.w - 2.0f * rad), t}, color);
    draw_rect({r.x + rad, r.y + r.h - t, std::max(0.0f, r.w - 2.0f * rad), t}, color);
    draw_rect({r.x, r.y + rad, t, std::max(0.0f, r.h - 2.0f * rad)}, color);
    draw_rect({r.x + r.w - t, r.y + rad, t, std::max(0.0f, r.h - 2.0f * rad)}, color);

    const uint32_t abgr = color.to_abgr8();
    const float mid_r = std::max(1.0f, rad - t * 0.5f);
    const float half_t = t * 0.5f;
    const float cx[4] = {r.x + rad, r.x + r.w - rad, r.x + r.w - rad, r.x + rad};
    const float cy[4] = {r.y + rad, r.y + rad, r.y + r.h - rad, r.y + r.h - rad};
    const float a0[4] = {3.14159265f, 4.71238898f, 0.0f, 1.57079633f};
    constexpr int kSteps = 3;
    for (int corner = 0; corner < 4; ++corner) {
        for (int s = 0; s <= kSteps; ++s) {
            float ang = a0[corner] + (1.57079633f * static_cast<float>(s) / kSteps);
            float px = cx[corner] + std::cos(ang) * mid_r;
            float py = cy[corner] + std::sin(ang) * mid_r;
            vita2d_draw_fill_circle(px, py, half_t, abgr);
        }
    }
}

void GxmRenderer::draw_textured_rect(Rect r, TextureId tex, Color tint, float corner_radius) {
    auto it = textures_.find(tex);
    if (it == textures_.end() || !it->second) {
        draw_rect(r, tint, corner_radius);
        return;
    }
    Rect m = map_rect(r);
    vita2d_texture* vt = it->second;
    float tw = static_cast<float>(vita2d_texture_get_width(vt));
    float th = static_cast<float>(vita2d_texture_get_height(vt));
    if (tw <= 0 || th <= 0) return;
    vita2d_draw_texture_tint_scale(vt, m.x, m.y, m.w / tw, m.h / th, tint.to_abgr8());
}

void GxmRenderer::draw_glass_panel(Rect r, Color tint, Color rim_color, float corner_radius,
                                   SurfaceMaterial material) {
    if (material == SurfaceMaterial::Glass && blur_ready_ && blur_rt_[0] && !in_blur_capture_) {
        if (glass_ready_ && glass_vp_ && glass_fp_) {
            // Hardware SDF rounded-rect Frosted Glass composite (.gxp)!
            auto* verts = static_cast<QuadVertex*>(
                vita2d_pool_memalign(sizeof(QuadVertex) * 4, sizeof(QuadVertex)));
            if (verts) {
                verts[0] = {r.x, r.y, 0.0f, 0.0f};
                verts[1] = {r.x + r.w, r.y, 1.0f, 0.0f};
                verts[2] = {r.x + r.w, r.y + r.h, 1.0f, 1.0f};
                verts[3] = {r.x, r.y + r.h, 0.0f, 1.0f};

                SceGxmContext* ctx = vita2d_get_context();
                sceGxmSetVertexProgram(ctx, glass_vp_);
                sceGxmSetFragmentProgram(ctx, glass_fp_);

                void* vbuf = nullptr;
                if (sceGxmReserveVertexDefaultUniformBuffer(ctx, &vbuf) == 0 && vbuf) {
                    float scr[2] = {static_cast<float>(config::kScreenWidth),
                                    static_cast<float>(config::kScreenHeight)};
                    sceGxmSetUniformDataF(vbuf, glass_screen_param_, 0, 2, scr);
                }
                void* fbuf = nullptr;
                if (sceGxmReserveFragmentDefaultUniformBuffer(ctx, &fbuf) == 0 && fbuf) {
                    float rect_u[4] = {r.x, r.y, r.w, r.h};
                    float tint_u[4] = {tint.r, tint.g, tint.b, tint.a};
                    float rim_u[4]  = {rim_color.r, rim_color.g, rim_color.b, rim_color.a};
                    float par_u[4]  = {corner_radius,
                                       static_cast<float>(config::kScreenWidth),
                                       static_cast<float>(config::kScreenHeight),
                                       0.006f};
                    sceGxmSetUniformDataF(fbuf, glass_rect_param_, 0, 4, rect_u);
                    sceGxmSetUniformDataF(fbuf, glass_tint_param_, 0, 4, tint_u);
                    sceGxmSetUniformDataF(fbuf, glass_rim_param_, 0, 4, rim_u);
                    sceGxmSetUniformDataF(fbuf, glass_params_param_, 0, 4, par_u);
                }

                sceGxmSetFragmentTexture(ctx, 0, &blur_rt_[0]->gxm_tex);
                sceGxmSetVertexStream(ctx, 0, verts);
                sceGxmDraw(ctx, SCE_GXM_PRIMITIVE_TRIANGLES, SCE_GXM_INDEX_FORMAT_U16, blur_ib_, 6);
                return;
            }
        }

        // Blur-only .gxp fallback (if blur_{v,f}.gxp compiled before glass_{v,f}.gxp)
        float sx = static_cast<float>(config::kBlurWidth) / config::kScreenWidth;
        float sy = static_cast<float>(config::kBlurHeight) / config::kScreenHeight;
        float tx = std::clamp(r.x * sx, 0.0f, static_cast<float>(config::kBlurWidth - 1));
        float ty = std::clamp(r.y * sy, 0.0f, static_cast<float>(config::kBlurHeight - 1));
        float tw = std::clamp(r.w * sx, 1.0f, static_cast<float>(config::kBlurWidth) - tx);
        float th = std::clamp(r.h * sy, 1.0f, static_cast<float>(config::kBlurHeight) - ty);

        vita2d_draw_texture_tint_part_scale(
            blur_rt_[0], r.x, r.y, tx, ty, tw, th,
            r.w / tw, r.h / th, Color{1, 1, 1, 1}.to_abgr8());
        draw_rect(r, tint, corner_radius);
        if (rim_color.a > 0.01f) {
            draw_rect_outline(r, rim_color, 1.5f, corner_radius);
        }
        return;
    }

    // Solid performance mode (or .gxp blur shader not yet compiled)
    Color solid = tint.with_alpha(std::clamp(tint.a + 0.38f, 0.72f, 0.96f));
    draw_rect(r, solid, corner_radius);
    if (rim_color.a > 0.01f) {
        draw_rect_outline(r, rim_color.with_alpha(rim_color.a * 0.7f), 1.5f, corner_radius);
    }
}

void GxmRenderer::draw_quad_perspective(const Vec2 pts[4], TextureId tex, Color tint) {
    auto it = textures_.find(tex);
    if (it == textures_.end() || !it->second) return;
    vita2d_texture* vt = it->second;
    float tw = static_cast<float>(vita2d_texture_get_width(vt));
    float th = static_cast<float>(vita2d_texture_get_height(vt));
    if (tw <= 0 || th <= 0) return;

    // Render smooth perspective-tapered vertical slices (12 strips) for real 3D Cover Flow tilt on Vita!
    constexpr int kSlices = 12;
    uint32_t abgr = tint.to_abgr8();
    for (int s = 0; s < kSlices; ++s) {
        float u0 = static_cast<float>(s) / kSlices;
        float u1 = static_cast<float>(s + 1) / kSlices;
        float um = (u0 + u1) * 0.5f;

        float x0 = pts[0].x + (pts[1].x - pts[0].x) * u0;
        float x1 = pts[0].x + (pts[1].x - pts[0].x) * u1;
        float top_y = pts[0].y + (pts[1].y - pts[0].y) * um;
        float bot_y = pts[3].y + (pts[2].y - pts[3].y) * um;

        float sw = std::max(1.0f, x1 - x0 + 0.5f);
        float sh = std::max(1.0f, bot_y - top_y);
        float src_x = u0 * tw;
        float src_w = std::max(1.0f, (u1 - u0) * tw);

        vita2d_draw_texture_tint_part_scale(
            vt, x0, top_y, src_x, 0.0f, src_w, th,
            sw / src_w, sh / th, abgr);
    }
}

float GxmRenderer::measure_text(std::string_view text, float size_px, bool bold) {
    return fonts_.measure(*this, text, size_px, bold);
}

void GxmRenderer::draw_text(float x, float y, std::string_view text, float size_px,
                            Color color, TextAlign align, bool bold) {
    const auto* page = fonts_.get_page(*this, static_cast<int>(std::round(size_px)), bold);
    if (!page || page->tex == kInvalidTexture) return;
    auto it = textures_.find(page->tex);
    if (it == textures_.end() || !it->second) return;

    float scale = size_px / static_cast<float>(page->pixel_size);
    if (align != TextAlign::Left) {
        float w = measure_text(text, size_px, bold);
        if (align == TextAlign::Center) x -= w * 0.5f;
        else if (align == TextAlign::Right) x -= w;
    }

    float baseline = y + page->ascender * scale;
    float pen_x = x;
    uint32_t abgr = color.to_abgr8();
    vita2d_texture* vt = it->second;

    for (unsigned char ch : text) {
        if (ch < 32 || ch >= 127) ch = '?';
        const auto& g = page->glyphs[ch];
        if (g.w > 0 && g.h > 0) {
            float dx = pen_x + g.bearing_x * scale;
            float dy = baseline - g.bearing_y * scale;
            float tx = g.u0 * page->tex_w;
            float ty = g.v0 * page->tex_h;
            vita2d_draw_texture_tint_part_scale(
                vt, dx, dy, tx, ty, g.w, g.h, scale, scale, abgr);
        }
        pen_x += g.advance * scale;
    }
}

void GxmRenderer::apply_clip_stack() {
    if (clip_stack_.empty() || in_blur_capture_) {
        vita2d_disable_clipping();
        return;
    }
    Rect r = clip_stack_.back();
    vita2d_enable_clipping();
    vita2d_set_clip_rectangle(
        static_cast<int>(std::floor(r.x)),
        static_cast<int>(std::floor(r.y)),
        static_cast<int>(std::ceil(r.x + r.w)),
        static_cast<int>(std::ceil(r.y + r.h)));
}

void GxmRenderer::push_clip(Rect r) {
    clip_stack_.push_back(r);
    apply_clip_stack();
}

void GxmRenderer::pop_clip() {
    if (!clip_stack_.empty()) clip_stack_.pop_back();
    apply_clip_stack();
}

}  // namespace cocoon
