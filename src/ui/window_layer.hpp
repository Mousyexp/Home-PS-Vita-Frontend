#pragma once

#include <algorithm>
#include <cmath>
#include "render/renderer.hpp"

namespace cocoon {

// Exact solution of x'' + damping*x' + stiffness*(x-target) = 0 for a constant
// target. A slow frame and two shorter frames cover the same distance.
struct Spring1D {
    float value = 0, vel = 0;
    void reset(float v) { value = v; vel = 0; }
    void kick(float dv) { vel += dv; }
    void step(float target, float stiffness, float damping, float dt) {
        const float x = value - target;
        if (std::abs(x) < .0001f && std::abs(vel) < .001f) { reset(target); return; }
        const float decay = damping * .5f;
        const float w2 = stiffness - decay * decay;
        const float w = std::sqrt(std::abs(w2));
        float c = 1, s = dt;
        if (w2 > .0001f) {
            c = std::cos(w * dt);
            s = std::sin(w * dt) / w;
        } else if (w2 < -.0001f) {
            c = std::cosh(w * dt);
            s = std::sinh(w * dt) / w;
        }
        const float envelope = std::exp(-decay * dt);
        value = target + envelope * (x * c + (vel + decay * x) * s);
        vel = envelope * (vel * c - (stiffness * x + decay * vel) * s);
    }
};

// Zero velocity at each end, with most travel in the first half.
inline float window_ease(float t) {
    t = std::clamp(t, 0.f, 1.f);
    float u = 1.f - t;
    return 1.f - u*u*u*u*(1.f + 4.f*t + 2.f*t*t);
}

// Modulate only the window being drawn. No framebuffer copy or extra GXM
// render target is needed, and both the desktop and Vita paths use the same timing.
class WindowLayer {
    IRenderer& out_;
    float opacity_ = 1;
    Color fade(Color color) const { color.a *= opacity_; return color; }
public:
    IRenderer& output() { return out_; }
    explicit WindowLayer(IRenderer& out) : out_(out) {}
    void opacity(float value) { opacity_ = std::clamp(value, 0.f, 1.f); }
    void begin_frame(Color c) { out_.begin_frame(c); }
    void end_frame() { out_.end_frame(); }
    TextureId create_texture_rgba(int w, int h, const uint8_t* data) { return out_.create_texture_rgba(w,h,data); }
    TextureId load_texture_png(const std::string& path) { return out_.load_texture_png(path); }
    float aspect(TextureId id) const { return out_.aspect(id); }
    void destroy_texture(TextureId id) { out_.destroy_texture(id); }
    bool supports_gpu_blur() const { return out_.supports_gpu_blur(); }
    bool begin_blur_capture() { return out_.begin_blur_capture(); }
    void end_blur_capture_and_blur(float radius) { out_.end_blur_capture_and_blur(radius); }
    void draw_rect(Rect r, Color color, float rad=0) { out_.draw_rect(r,fade(color),rad); }
    void draw_gradient_rect(Rect r, Color top, Color bottom, float rad=0) {
        out_.draw_gradient_rect(r,fade(top),fade(bottom),rad);
    }
    void draw_rect_outline(Rect r, Color color, float thickness, float rad=0) {
        out_.draw_rect_outline(r,fade(color),thickness,rad);
    }
    void draw_crop(Rect box,TextureId tex,float radius,Rect uv) {
        if (tex) out_.draw_crop(box,tex,fade({1,1,1,1}),radius,uv);
    }
    void draw_textured_rect(Rect r, TextureId id, Color tint={1,1,1,1}, float rad=0) {
        if (id) out_.draw_textured_rect(r,id,fade(tint),rad);
    }
    void draw_glass_panel(Rect r, Color color, Color rim, float rad, SurfaceMaterial mode) {
        if (opacity_ >= .999f) out_.draw_glass_panel(r,color,rim,rad,mode);
        else {
            // The hardware glass fallback forces a minimum opacity.
            draw_rect(r,color,rad);
            draw_rect_outline(r,rim,1.5f,rad);
        }
    }
    void draw_quad_perspective(const Vec2 pts[4], TextureId id, Color tint) {
        if (id) out_.draw_quad_perspective(pts,id,fade(tint));
    }
    float measure_text(std::string_view text, float size, bool bold=false) { return out_.measure_text(text,size,bold); }
    void draw_text(float x, float y, std::string_view text, float size, Color color,
                   TextAlign align=TextAlign::Left, bool bold=false) {
        out_.draw_text(x,y,text,size,fade(color),align,bold);
    }
    void push_clip(Rect r) { out_.push_clip(r); }
    void pop_clip() { out_.pop_clip(); }
    bool capture_screenshot_png(const std::string& path) { return out_.capture_screenshot_png(path); }
    const char* backend_name() const { return out_.backend_name(); }
};
}  // namespace cocoon
