#define GL_GLEXT_PROTOTYPES
#include "render/gl3_renderer.hpp"

#include <GL/gl.h>
#include <GL/glext.h>

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <fstream>
#include <sstream>

#include "core/config.hpp"
#include "render/image_loader.hpp"

namespace cocoon {

namespace {

std::string read_text_file(const std::string& path) {
    std::ifstream ifs(path);
    if (!ifs) return {};
    std::ostringstream oss;
    oss << ifs.rdbuf();
    return oss.str();
}

GLuint compile_shader(GLenum type, const std::string& src, const char* label) {
    GLuint sh = glCreateShader(type);
    const char* ptr = src.c_str();
    glShaderSource(sh, 1, &ptr, nullptr);
    glCompileShader(sh);
    GLint ok = 0;
    glGetShaderiv(sh, GL_COMPILE_STATUS, &ok);
    if (!ok) {
        char log[1024]{};
        glGetShaderInfoLog(sh, sizeof(log), nullptr, log);
        std::fprintf(stderr, "[GL3] Shader compile error (%s): %s\n", label, log);
        glDeleteShader(sh);
        return 0;
    }
    return sh;
}

GLuint link_program(const std::string& vs_src, const std::string& fs_src, const char* label) {
    GLuint vs = compile_shader(GL_VERTEX_SHADER, vs_src, label);
    GLuint fs = compile_shader(GL_FRAGMENT_SHADER, fs_src, label);
    if (!vs || !fs) {
        if (vs) glDeleteShader(vs);
        if (fs) glDeleteShader(fs);
        return 0;
    }
    GLuint prog = glCreateProgram();
    glAttachShader(prog, vs);
    glAttachShader(prog, fs);
    glLinkProgram(prog);
    glDeleteShader(vs);
    glDeleteShader(fs);

    GLint ok = 0;
    glGetProgramiv(prog, GL_LINK_STATUS, &ok);
    if (!ok) {
        char log[1024]{};
        glGetProgramInfoLog(prog, sizeof(log), nullptr, log);
        std::fprintf(stderr, "[GL3] Program link error (%s): %s\n", label, log);
        glDeleteProgram(prog);
        return 0;
    }
    return prog;
}

}  // namespace

Gl3Renderer::Gl3Renderer(SDL_Window* window) : window_(window) {}

Gl3Renderer::~Gl3Renderer() { shutdown(); }

bool Gl3Renderer::init(const std::string& asset_root) {
    asset_root_ = asset_root;
    gl_ctx_ = SDL_GL_CreateContext(window_);
    if (!gl_ctx_) {
        std::fprintf(stderr, "[GL3] SDL_GL_CreateContext failed: %s\n", SDL_GetError());
        return false;
    }
    SDL_GL_SetSwapInterval(1);

    // Load GLSL shaders (look next to asset_root or parent shaders/glsl)
    auto find_shader = [&](const std::string& name) -> std::string {
        std::string p1 = asset_root_ + "/../shaders/glsl/" + name;
        std::string s = read_text_file(p1);
        if (!s.empty()) return s;
        return read_text_file("shaders/glsl/" + name);
    };

    quad_prog_ = link_program(find_shader("quad.vert"), find_shader("quad.frag"), "quad");
    blur_prog_ = link_program(find_shader("blur.vert"), find_shader("blur.frag"), "blur");
    if (!quad_prog_ || !blur_prog_) return false;

    // Dynamic quad VAO/VBO
    glGenVertexArrays(1, &quad_vao_);
    glGenBuffers(1, &quad_vbo_);
    glBindVertexArray(quad_vao_);
    glBindBuffer(GL_ARRAY_BUFFER, quad_vbo_);
    glBufferData(GL_ARRAY_BUFFER, sizeof(Vertex) * 6, nullptr, GL_DYNAMIC_DRAW);
    glEnableVertexAttribArray(0);
    glVertexAttribPointer(0, 2, GL_FLOAT, GL_FALSE, sizeof(Vertex), reinterpret_cast<void*>(0));
    glEnableVertexAttribArray(1);
    glVertexAttribPointer(1, 2, GL_FLOAT, GL_FALSE, sizeof(Vertex), reinterpret_cast<void*>(sizeof(float) * 2));
    glEnableVertexAttribArray(2);
    glVertexAttribPointer(2, 4, GL_FLOAT, GL_FALSE, sizeof(Vertex), reinterpret_cast<void*>(sizeof(float) * 4));

    // Fullscreen quad for blur pass
    const float fs_verts[] = {
        -1.0f, -1.0f, 0.0f, 0.0f,
         1.0f, -1.0f, 1.0f, 0.0f,
         1.0f,  1.0f, 1.0f, 1.0f,
        -1.0f, -1.0f, 0.0f, 0.0f,
         1.0f,  1.0f, 1.0f, 1.0f,
        -1.0f,  1.0f, 0.0f, 1.0f,
    };
    glGenVertexArrays(1, &fs_vao_);
    glGenBuffers(1, &fs_vbo_);
    glBindVertexArray(fs_vao_);
    glBindBuffer(GL_ARRAY_BUFFER, fs_vbo_);
    glBufferData(GL_ARRAY_BUFFER, sizeof(fs_verts), fs_verts, GL_STATIC_DRAW);
    glEnableVertexAttribArray(0);
    glVertexAttribPointer(0, 2, GL_FLOAT, GL_FALSE, sizeof(float) * 4, reinterpret_cast<void*>(0));
    glEnableVertexAttribArray(1);
    glVertexAttribPointer(1, 2, GL_FLOAT, GL_FALSE, sizeof(float) * 4, reinterpret_cast<void*>(sizeof(float) * 2));
    glBindVertexArray(0);

    // 1x1 white fallback texture
    const uint8_t white[4] = {255, 255, 255, 255};
    glGenTextures(1, &white_tex_);
    glBindTexture(GL_TEXTURE_2D, white_tex_);
    glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, 1, 1, 0, GL_RGBA, GL_UNSIGNED_BYTE, white);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);

    // Low-resolution 240x136 ping-pong FBOs for cached Kawase blur
    glGenFramebuffers(2, blur_fbo_);
    glGenTextures(2, blur_tex_);
    blur_ready_ = true;
    for (int i = 0; i < 2; ++i) {
        glBindTexture(GL_TEXTURE_2D, blur_tex_[i]);
        glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, config::kBlurWidth, config::kBlurHeight, 0,
                     GL_RGBA, GL_UNSIGNED_BYTE, nullptr);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);

        glBindFramebuffer(GL_FRAMEBUFFER, blur_fbo_[i]);
        glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, blur_tex_[i], 0);
        if (glCheckFramebufferStatus(GL_FRAMEBUFFER) != GL_FRAMEBUFFER_COMPLETE) {
            blur_ready_ = false;
        }
    }
    glBindFramebuffer(GL_FRAMEBUFFER, 0);

    glEnable(GL_BLEND);
    glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);

    fonts_.init(asset_root_ + "/fonts/ui_regular.ttf", asset_root_ + "/fonts/ui_bold.ttf");
    return true;
}

void Gl3Renderer::shutdown() {
    if (!gl_ctx_) return;
    fonts_.shutdown(*this);
    for (auto& [id, tex] : textures_) {
        if (tex.gl_id) glDeleteTextures(1, &tex.gl_id);
    }
    textures_.clear();
    if (blur_fbo_[0]) glDeleteFramebuffers(2, blur_fbo_);
    if (blur_tex_[0]) glDeleteTextures(2, blur_tex_);
    if (white_tex_) glDeleteTextures(1, &white_tex_);
    if (quad_vbo_) glDeleteBuffers(1, &quad_vbo_);
    if (quad_vao_) glDeleteVertexArrays(1, &quad_vao_);
    if (fs_vbo_) glDeleteBuffers(1, &fs_vbo_);
    if (fs_vao_) glDeleteVertexArrays(1, &fs_vao_);
    if (quad_prog_) glDeleteProgram(quad_prog_);
    if (blur_prog_) glDeleteProgram(blur_prog_);
    blur_fbo_[0] = blur_fbo_[1] = blur_tex_[0] = blur_tex_[1] = 0;
    white_tex_ = quad_vbo_ = quad_vao_ = fs_vbo_ = fs_vao_ = quad_prog_ = blur_prog_ = 0;
    SDL_GL_DeleteContext(gl_ctx_);
    gl_ctx_ = nullptr;
}

void Gl3Renderer::begin_frame(Color clear_color) {
    int dw = config::kScreenWidth, dh = config::kScreenHeight;
    SDL_GL_GetDrawableSize(window_, &dw, &dh);
    glBindFramebuffer(GL_FRAMEBUFFER, 0);
    glViewport(0, 0, dw, dh);
    glDisable(GL_SCISSOR_TEST);
    clip_stack_.clear();
    glClearColor(clear_color.r, clear_color.g, clear_color.b, clear_color.a);
    glClear(GL_COLOR_BUFFER_BIT);
}

void Gl3Renderer::end_frame() {
    glDisable(GL_SCISSOR_TEST);
    SDL_GL_SwapWindow(window_);
}

TextureId Gl3Renderer::create_texture_rgba(int width, int height, const uint8_t* rgba_pixels) {
    if (width <= 0 || height <= 0 || !rgba_pixels) return kInvalidTexture;
    GLuint id = 0;
    glGenTextures(1, &id);
    glBindTexture(GL_TEXTURE_2D, id);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
    glPixelStorei(GL_UNPACK_ALIGNMENT, 1);
    glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, width, height, 0, GL_RGBA, GL_UNSIGNED_BYTE, rgba_pixels);

    TextureId tid = next_tex_id_++;
    textures_[tid] = GlTex{id, width, height};
    return tid;
}

TextureId Gl3Renderer::load_texture_png(const std::string& path) {
    ImageRGBA img;
    if (!load_png_rgba(path, img)) return kInvalidTexture;
    return create_texture_rgba(img.width, img.height, img.pixels.data());
}

void Gl3Renderer::destroy_texture(TextureId id) {
    auto it = textures_.find(id);
    if (it == textures_.end()) return;
    if (it->second.gl_id) glDeleteTextures(1, &it->second.gl_id);
    textures_.erase(it);
}

bool Gl3Renderer::begin_blur_capture() {
    if (!blur_ready_) return false;
    in_blur_capture_ = true;
    glBindFramebuffer(GL_FRAMEBUFFER, blur_fbo_[0]);
    glViewport(0, 0, config::kBlurWidth, config::kBlurHeight);
    glDisable(GL_SCISSOR_TEST);
    glClearColor(0.05f, 0.07f, 0.12f, 1.0f);
    glClear(GL_COLOR_BUFFER_BIT);
    return true;
}

void Gl3Renderer::end_blur_capture_and_blur(float radius_scale) {
    if (!in_blur_capture_) return;
    in_blur_capture_ = false;

    glDisable(GL_BLEND);
    glUseProgram(blur_prog_);
    glBindVertexArray(fs_vao_);
    glActiveTexture(GL_TEXTURE0);
    glUniform1i(glGetUniformLocation(blur_prog_, "u_tex"), 0);
    GLint loc_texel = glGetUniformLocation(blur_prog_, "u_texel_size");

    // Pass 1: blur_tex_[0] -> blur_fbo_[1]
    glBindFramebuffer(GL_FRAMEBUFFER, blur_fbo_[1]);
    glViewport(0, 0, config::kBlurWidth, config::kBlurHeight);
    glBindTexture(GL_TEXTURE_2D, blur_tex_[0]);
    glUniform2f(loc_texel,
                (1.0f / config::kBlurWidth) * radius_scale,
                (1.0f / config::kBlurHeight) * radius_scale);
    glDrawArrays(GL_TRIANGLES, 0, 6);

    // Pass 2: blur_tex_[1] -> blur_fbo_[0] (wider Kawase step)
    glBindFramebuffer(GL_FRAMEBUFFER, blur_fbo_[0]);
    glBindTexture(GL_TEXTURE_2D, blur_tex_[1]);
    glUniform2f(loc_texel,
                (2.0f / config::kBlurWidth) * radius_scale,
                (2.0f / config::kBlurHeight) * radius_scale);
    glDrawArrays(GL_TRIANGLES, 0, 6);

    glBindVertexArray(0);
    glEnable(GL_BLEND);
    glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);

    // Restore main framebuffer
    int dw = config::kScreenWidth, dh = config::kScreenHeight;
    SDL_GL_GetDrawableSize(window_, &dw, &dh);
    glBindFramebuffer(GL_FRAMEBUFFER, 0);
    glViewport(0, 0, dw, dh);
    apply_clip_stack();
}

void Gl3Renderer::draw_quad_internal(const Vertex verts[6], uint32_t gl_tex, int mode,
                                     Rect rect, float radius, Color rim_color) {
    glUseProgram(quad_prog_);
    glUniform2f(glGetUniformLocation(quad_prog_, "u_screen_size"),
                static_cast<float>(config::kScreenWidth),
                static_cast<float>(config::kScreenHeight));
    glUniform1i(glGetUniformLocation(quad_prog_, "u_mode"), mode);
    glUniform4f(glGetUniformLocation(quad_prog_, "u_rect"), rect.x, rect.y, rect.w, rect.h);
    glUniform1f(glGetUniformLocation(quad_prog_, "u_radius"), radius);
    glUniform4f(glGetUniformLocation(quad_prog_, "u_rim_color"),
                rim_color.r, rim_color.g, rim_color.b, rim_color.a);

    glActiveTexture(GL_TEXTURE0);
    glBindTexture(GL_TEXTURE_2D, gl_tex ? gl_tex : white_tex_);
    glUniform1i(glGetUniformLocation(quad_prog_, "u_tex"), 0);

    glBindVertexArray(quad_vao_);
    glBindBuffer(GL_ARRAY_BUFFER, quad_vbo_);
    glBufferSubData(GL_ARRAY_BUFFER, 0, sizeof(Vertex) * 6, verts);
    glDrawArrays(GL_TRIANGLES, 0, 6);
    glBindVertexArray(0);
}

void Gl3Renderer::draw_rect(Rect r, Color c, float corner_radius) {
    draw_gradient_rect(r, c, c, corner_radius);
}

void Gl3Renderer::draw_gradient_rect(Rect r, Color t, Color b, float corner_radius) {
    const float x0 = r.x, y0 = r.y, x1 = r.x + r.w, y1 = r.y + r.h;
    Vertex v[6] = {
        {x0, y0, 0, 0, t.r, t.g, t.b, t.a},
        {x1, y0, 1, 0, t.r, t.g, t.b, t.a},
        {x1, y1, 1, 1, b.r, b.g, b.b, b.a},
        {x0, y0, 0, 0, t.r, t.g, t.b, t.a},
        {x1, y1, 1, 1, b.r, b.g, b.b, b.a},
        {x0, y1, 0, 1, b.r, b.g, b.b, b.a},
    };
    draw_quad_internal(v, white_tex_, 0, r, corner_radius, {0, 0, 0, 0});
}

void Gl3Renderer::draw_rect_outline(Rect r, Color c, float thickness, float corner_radius) {
    // Draw outer rounded shell then four crisp edge bands or SDF rim via border rect
    float t = std::max(1.0f, thickness);
    if (corner_radius <= 1.0f) {
        draw_rect({r.x, r.y, r.w, t}, c);
        draw_rect({r.x, r.y + r.h - t, r.w, t}, c);
        draw_rect({r.x, r.y + t, t, std::max(0.0f, r.h - 2 * t)}, c);
        draw_rect({r.x + r.w - t, r.y + t, t, std::max(0.0f, r.h - 2 * t)}, c);
        return;
    }
    // Rounded outline via glass-free 4-edge ring approximation + corner glow using SDF rim trick
    // Draw subtle transparent quad with rim highlight set to outline color
    const float x0 = r.x, y0 = r.y, x1 = r.x + r.w, y1 = r.y + r.h;
    // Use 4 strips slightly inset plus rounded corner highlight
    draw_rect({x0 + corner_radius * 0.4f, y0, std::max(0.0f, r.w - corner_radius * 0.8f), t}, c, t * 0.5f);
    draw_rect({x0 + corner_radius * 0.4f, y1 - t, std::max(0.0f, r.w - corner_radius * 0.8f), t}, c, t * 0.5f);
    draw_rect({x0, y0 + corner_radius * 0.4f, t, std::max(0.0f, r.h - corner_radius * 0.8f)}, c, t * 0.5f);
    draw_rect({x1 - t, y0 + corner_radius * 0.4f, t, std::max(0.0f, r.h - corner_radius * 0.8f)}, c, t * 0.5f);
}

void Gl3Renderer::draw_textured_rect(Rect r, TextureId tex, Color tint, float corner_radius) {
    auto it = textures_.find(tex);
    if (it == textures_.end()) {
        draw_rect(r, tint, corner_radius);
        return;
    }
    const float x0 = r.x, y0 = r.y, x1 = r.x + r.w, y1 = r.y + r.h;
    Vertex v[6] = {
        {x0, y0, 0, 0, tint.r, tint.g, tint.b, tint.a},
        {x1, y0, 1, 0, tint.r, tint.g, tint.b, tint.a},
        {x1, y1, 1, 1, tint.r, tint.g, tint.b, tint.a},
        {x0, y0, 0, 0, tint.r, tint.g, tint.b, tint.a},
        {x1, y1, 1, 1, tint.r, tint.g, tint.b, tint.a},
        {x0, y1, 0, 1, tint.r, tint.g, tint.b, tint.a},
    };
    draw_quad_internal(v, it->second.gl_id, 1, r, corner_radius, {0, 0, 0, 0});
}

void Gl3Renderer::draw_glass_panel(Rect r, Color tint, Color rim_color, float corner_radius,
                                   SurfaceMaterial material) {
    if (material == SurfaceMaterial::Solid || !blur_ready_) {
        Color solid = tint.with_alpha(std::clamp(tint.a + 0.38f, 0.72f, 0.96f));
        draw_rect(r, solid, corner_radius);
        if (rim_color.a > 0.01f) {
            draw_rect_outline(r, rim_color.with_alpha(rim_color.a * 0.7f), 1.5f, corner_radius);
        }
        return;
    }
    const float x0 = r.x, y0 = r.y, x1 = r.x + r.w, y1 = r.y + r.h;
    Vertex v[6] = {
        {x0, y0, 0, 0, tint.r, tint.g, tint.b, tint.a},
        {x1, y0, 1, 0, tint.r, tint.g, tint.b, tint.a},
        {x1, y1, 1, 1, tint.r, tint.g, tint.b, tint.a},
        {x0, y0, 0, 0, tint.r, tint.g, tint.b, tint.a},
        {x1, y1, 1, 1, tint.r, tint.g, tint.b, tint.a},
        {x0, y1, 0, 1, tint.r, tint.g, tint.b, tint.a},
    };
    draw_quad_internal(v, blur_tex_[0], 3, r, corner_radius, rim_color);
}

void Gl3Renderer::draw_quad_perspective(const Vec2 pts[4], TextureId tex, Color tint) {
    auto it = textures_.find(tex);
    uint32_t gl_id = (it != textures_.end()) ? it->second.gl_id : white_tex_;
    int mode = (it != textures_.end()) ? 1 : 0;
    Vertex v[6] = {
        {pts[0].x, pts[0].y, 0, 0, tint.r, tint.g, tint.b, tint.a},
        {pts[1].x, pts[1].y, 1, 0, tint.r, tint.g, tint.b, tint.a},
        {pts[2].x, pts[2].y, 1, 1, tint.r, tint.g, tint.b, tint.a},
        {pts[0].x, pts[0].y, 0, 0, tint.r, tint.g, tint.b, tint.a},
        {pts[2].x, pts[2].y, 1, 1, tint.r, tint.g, tint.b, tint.a},
        {pts[3].x, pts[3].y, 0, 1, tint.r, tint.g, tint.b, tint.a},
    };
    draw_quad_internal(v, gl_id, mode, {0, 0, 0, 0}, 0.0f, {0, 0, 0, 0});
}

float Gl3Renderer::measure_text(std::string_view text, float size_px, bool bold) {
    return fonts_.measure(*this, text, size_px, bold);
}

void Gl3Renderer::draw_text(float x, float y, std::string_view text, float size_px,
                            Color color, TextAlign align, bool bold) {
    const auto* page = fonts_.get_page(*this, static_cast<int>(std::round(size_px)), bold);
    if (!page || page->tex == kInvalidTexture) return;
    auto it = textures_.find(page->tex);
    if (it == textures_.end()) return;

    float scale = size_px / static_cast<float>(page->pixel_size);
    if (align != TextAlign::Left) {
        float w = measure_text(text, size_px, bold);
        if (align == TextAlign::Center) x -= w * 0.5f;
        else if (align == TextAlign::Right) x -= w;
    }

    float baseline = y + page->ascender * scale;
    float pen_x = x;

    for (unsigned char ch : text) {
        if (ch < 32 || ch >= 127) ch = '?';
        const auto& g = page->glyphs[ch];
        if (g.w > 0 && g.h > 0) {
            float x0 = pen_x + g.bearing_x * scale;
            float y0 = baseline - g.bearing_y * scale;
            float x1 = x0 + g.w * scale;
            float y1 = y0 + g.h * scale;
            Vertex v[6] = {
                {x0, y0, g.u0, g.v0, color.r, color.g, color.b, color.a},
                {x1, y0, g.u1, g.v0, color.r, color.g, color.b, color.a},
                {x1, y1, g.u1, g.v1, color.r, color.g, color.b, color.a},
                {x0, y0, g.u0, g.v0, color.r, color.g, color.b, color.a},
                {x1, y1, g.u1, g.v1, color.r, color.g, color.b, color.a},
                {x0, y1, g.u0, g.v1, color.r, color.g, color.b, color.a},
            };
            draw_quad_internal(v, it->second.gl_id, 1, {0, 0, 0, 0}, 0.0f, {0, 0, 0, 0});
        }
        pen_x += g.advance * scale;
    }
}

void Gl3Renderer::apply_clip_stack() {
    if (clip_stack_.empty() || in_blur_capture_) {
        glDisable(GL_SCISSOR_TEST);
        return;
    }
    int dw = config::kScreenWidth, dh = config::kScreenHeight;
    SDL_GL_GetDrawableSize(window_, &dw, &dh);
    float sx = static_cast<float>(dw) / config::kScreenWidth;
    float sy = static_cast<float>(dh) / config::kScreenHeight;
    Rect r = clip_stack_.back();
    int gx = static_cast<int>(std::floor(r.x * sx));
    int gw = static_cast<int>(std::ceil(r.w * sx));
    int gh = static_cast<int>(std::ceil(r.h * sy));
    int gy = dh - static_cast<int>(std::ceil((r.y + r.h) * sy));
    glEnable(GL_SCISSOR_TEST);
    glScissor(std::max(0, gx), std::max(0, gy), std::max(0, gw), std::max(0, gh));
}

void Gl3Renderer::push_clip(Rect r) {
    clip_stack_.push_back(r);
    apply_clip_stack();
}

void Gl3Renderer::pop_clip() {
    if (!clip_stack_.empty()) clip_stack_.pop_back();
    apply_clip_stack();
}

bool Gl3Renderer::capture_screenshot_png(const std::string& out_path) {
    int dw = config::kScreenWidth, dh = config::kScreenHeight;
    SDL_GL_GetDrawableSize(window_, &dw, &dh);
    std::vector<uint8_t> pixels(static_cast<size_t>(dw) * static_cast<size_t>(dh) * 4);
    glFinish();
    glPixelStorei(GL_PACK_ALIGNMENT, 1);
    glReadPixels(0, 0, dw, dh, GL_RGBA, GL_UNSIGNED_BYTE, pixels.data());
    return save_png_rgba(out_path, dw, dh, pixels.data(), /*flip_y=*/true);
}

}  // namespace cocoon
