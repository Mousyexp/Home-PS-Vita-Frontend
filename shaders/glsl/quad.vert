#version 330 core
layout(location = 0) in vec2 a_pos;
layout(location = 1) in vec2 a_uv;
layout(location = 2) in vec4 a_color;

uniform vec2 u_screen_size;

out vec2 v_uv;
out vec4 v_color;
out vec2 v_pixel_pos;

void main() {
    v_uv = a_uv;
    v_color = a_color;
    v_pixel_pos = a_pos;
    vec2 ndc = (a_pos / u_screen_size) * 2.0 - 1.0;
    gl_Position = vec4(ndc.x, -ndc.y, 0.0, 1.0);
}
