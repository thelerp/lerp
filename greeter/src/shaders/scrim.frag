#version 440
// Pure GPU smoothstep readability scrim with 1-LSB triangular IGN dithering.
// Avoids both CPU full-screen rasterization and 8-bit dark-gradient banding.

layout(location = 0) in vec2 qt_TexCoord0;
layout(location = 0) out vec4 fragColor;

layout(std140, binding = 0) uniform buf {
    mat4 qt_Matrix;
    float qt_Opacity;
    float topAlpha;
    float bottomAlpha;
    float _pad0;
    vec2 pxSize;
    vec2 _pad1;
};

float ign(vec2 p) {
    return fract(52.9829189 * fract(dot(p, vec2(0.06711056, 0.00583715))));
}

void main() {
    float y = clamp(qt_TexCoord0.y, 0.0, 1.0);

    // Smooth C1 cubic ramps so there is never a sharp horizontal seam.
    float topMask = 1.0 - smoothstep(0.0, 0.30, y);
    float botMask = smoothstep(0.56, 1.0, y);
    // Ease slightly deeper toward the bottom edge where the auth pill sits.
    botMask = botMask * botMask * (1.4 - 0.4 * botMask);

    float a = clamp(topAlpha * topMask + bottomAlpha * botMask, 0.0, 0.85) * qt_Opacity;
    if (a <= 0.0005) {
        fragColor = vec4(0.0);
        return;
    }

    // Subtle 1-LSB triangular dither on alpha to eliminate 8-bit gradient steps.
    vec2 px = qt_TexCoord0 * max(pxSize, vec2(1.0));
    float dither = (ign(px) + ign(px + vec2(17.0, 31.0)) - 1.0) / 255.0;
    float outA = clamp(a + dither, 0.0, 1.0);

    // Premultiplied black scrim (RGB = 0, A = outA).
    fragColor = vec4(0.0, 0.0, 0.0, outA);
}
