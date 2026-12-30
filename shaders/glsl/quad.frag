#version 330 core
in vec2 v_uv;
in vec4 v_color;
in vec2 v_pixel_pos;

uniform sampler2D u_tex;
uniform int u_mode;         // 0=solid, 1=textured, 2=text_alpha, 3=glass_composite
uniform vec4 u_rect;        // x, y, w, h in pixels
uniform float u_radius;     // corner radius in pixels
uniform vec4 u_rim_color;   // glass rim highlight color
uniform vec2 u_screen_size;

out vec4 frag_color;

float rounded_box_sdf(vec2 p, vec2 b, float r) {
    vec2 q = abs(p) - b + vec2(r);
    return length(max(q, 0.0)) + min(max(q.x, q.y), 0.0) - r;
}

void main() {
    vec2 center = u_rect.xy + u_rect.zw * 0.5;
    vec2 half_size = u_rect.zw * 0.5;
    float r = min(u_radius, min(half_size.x, half_size.y));

    float edge_alpha = 1.0;
    float dist = -10.0;
    if ((r > 0.5 || u_mode == 4) && u_rect.z > 0.0 && u_rect.w > 0.0) {
        dist = rounded_box_sdf(v_pixel_pos - center, half_size, r);
        edge_alpha = 1.0 - smoothstep(-0.75, 0.75, dist);
        if (u_mode == 4) {
            float thickness = max(1.0, u_rim_color.x);
            float inner_alpha = smoothstep(-thickness - 0.75, -thickness + 0.75, dist);
            edge_alpha *= inner_alpha;
        }
        if (edge_alpha <= 0.001) discard;
    }

    vec4 col = v_color;
    if (u_mode == 1) {
        col = texture(u_tex, v_uv) * v_color;
    } else if (u_mode == 2) {
        float a = texture(u_tex, v_uv).r;
        col = vec4(v_color.rgb, v_color.a * a);
    } else if (u_mode == 3) {
        // Glass composite: sample cached low-res blurred backdrop with subtle edge refraction + rim highlight
        vec2 screen_uv = v_pixel_pos / u_screen_size;
        screen_uv.y = 1.0 - screen_uv.y; // OpenGL FBO origin is bottom-left
        vec2 rel = (v_pixel_pos - center) / max(half_size, vec2(1.0));
        vec2 refract_uv = clamp(screen_uv + rel * 0.006, vec2(0.002), vec2(0.998));
        vec3 bg = texture(u_tex, refract_uv).rgb;
        vec3 tinted = mix(bg, v_color.rgb, v_color.a);
        // Bright rim near rounded border
        float rim = smoothstep(-2.2, -0.2, dist) * u_rim_color.a;
        vec3 final_rgb = mix(tinted, u_rim_color.rgb, rim);
        col = vec4(final_rgb, 1.0);
    }

    frag_color = vec4(col.rgb, col.a * edge_alpha);
}
