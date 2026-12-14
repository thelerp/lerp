#version 300 es
precision mediump float;

in vec2 v_texcoord;
uniform sampler2D tex;
out vec4 fragColor;

// Classic invert colours screen shader for Hyprland (decoration:screen_shader).
void main() {
    vec4 pixColor = texture(tex, v_texcoord);
    fragColor = vec4(1.0 - pixColor.rgb, pixColor.a);
}
