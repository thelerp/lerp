#version 440

layout(location = 0) in vec2 qt_VertexPosition;
layout(location = 1) in vec2 qt_VertexTexCoord;

layout(location = 0) out vec2 qt_TexCoord0;

layout(std140, binding = 0) uniform buf {
    mat4 qt_Matrix;
    float qt_Opacity;
    float mode;
    float intensity;
    float refractPx;
    vec4 itemAndBevel;    // xy = itemSpan (logical px in backdrop space), z = bevel, w = hasSrc (0/1)
    vec4 srcGeom;         // xy = srcSize (backdrop logical px), zw = srcOffset (item TL in backdrop px)
    vec4 cropUv;          // xy = PreserveAspectCrop UV origin, zw = PreserveAspectCrop UV size
    vec4 tint;            // rgb = tint color (white = none), a = texelsPerLogicalPx
    vec4 lightAndTex;     // xy = lightDir (screen space), zw = hmap gradient step in UV
};

void main() {
    qt_TexCoord0 = qt_VertexTexCoord;
    gl_Position = qt_Matrix * vec4(qt_VertexPosition, 0.0, 1.0);
}
