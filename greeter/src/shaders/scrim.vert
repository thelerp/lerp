#version 440

layout(location = 0) in vec2 qt_VertexPosition;
layout(location = 1) in vec2 qt_VertexTexCoord;

layout(location = 0) out vec2 qt_TexCoord0;

layout(std140, binding = 0) uniform buf {
    mat4 qt_Matrix;
    float qt_Opacity;
    float topAlpha;
    float bottomAlpha;
    float _pad0;
    vec2 pxSize;
    vec2 _pad1;
};

void main() {
    qt_TexCoord0 = qt_VertexTexCoord;
    gl_Position = qt_Matrix * vec4(qt_VertexPosition, 0.0, 1.0);
}
