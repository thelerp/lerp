#version 300 es
precision mediump float;

in vec2 v_texcoord;
uniform sampler2D tex;
out vec4 fragColor;

// Smart invert screen shader for Hyprland (decoration:screen_shader):
// inverts perceptual lightness while keeping hue intact.
void main() {
    vec4 c = texture(tex, v_texcoord);
    float mn = min(min(c.r, c.g), c.b);
    float mx = max(max(c.r, c.g), c.b);
    vec3 smart = c.rgb + vec3(1.0 - mx - mn);
    fragColor = vec4(clamp(smart, 0.0, 1.0), c.a);
}
