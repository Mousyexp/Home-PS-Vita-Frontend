#version 330 core
// Proof-of-concept low-res cached Kawase blur shader (matched 1:1 with shaders/cg/blur_f.cg)
in vec2 v_uv;

uniform sampler2D u_tex;
uniform vec2 u_texel_size; // (1.0 / width, 1.0 / height) * offset_scale

out vec4 frag_color;

void main() {
    vec2 h = u_texel_size;
    vec4 sum = texture(u_tex, v_uv) * 4.0;
    sum += texture(u_tex, v_uv + vec2(-h.x, -h.y));
    sum += texture(u_tex, v_uv + vec2( h.x, -h.y));
    sum += texture(u_tex, v_uv + vec2(-h.x,  h.y));
    sum += texture(u_tex, v_uv + vec2( h.x,  h.y));
    sum += texture(u_tex, v_uv + vec2(-h.x * 2.0, 0.0)) * 0.5;
    sum += texture(u_tex, v_uv + vec2( h.x * 2.0, 0.0)) * 0.5;
    sum += texture(u_tex, v_uv + vec2(0.0, -h.y * 2.0)) * 0.5;
    sum += texture(u_tex, v_uv + vec2(0.0,  h.y * 2.0)) * 0.5;
    frag_color = sum * (1.0 / 10.0);
}
