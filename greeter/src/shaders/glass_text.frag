#version 440
// Lock-screen clock material: mode 0 = solid vibrancy, mode 1 = refracted Liquid Glass.
// `src` is the mipmapped wallpaper texture; `mask` is crisp HiDPI glyph coverage;
// `hmap` is a Gaussian-blurred alpha height field used to derive 3D glass bevel normals.

layout(location = 0) in vec2 qt_TexCoord0;
layout(location = 0) out vec4 fragColor;

layout(std140, binding = 0) uniform buf {
    mat4 qt_Matrix;
    float qt_Opacity;
    float mode;           // 0 solid … 1 glass
    float intensity;      // solid: tint mix (0.55..0.95); glass: frost amount (0 clear … 1 milky)
    float refractPx;      // glass: strongest backdrop shift on steepest bevel (logical px)
    vec4 itemAndBevel;    // xy = itemSpan (logical px in backdrop space), z = bevel, w = hasSrc (0/1)
    vec4 srcGeom;         // xy = srcSize (backdrop logical px), zw = srcOffset (item TL in backdrop px)
    vec4 cropUv;          // xy = PreserveAspectCrop UV origin, zw = PreserveAspectCrop UV size
    vec4 tint;            // rgb = tint colour (white = none), a = texelsPerLogicalPx
    vec4 lightAndTex;     // xy = direction light comes FROM (screen space), zw = hmap grad step (UV)
};

layout(binding = 1) uniform sampler2D src;
layout(binding = 2) uniform sampler2D mask;
layout(binding = 3) uniform sampler2D hmap;

float H(vec2 uv) { return texture(hmap, uv).a; }

vec2 backdropUv(vec2 p) {
    vec2 f = clamp(p / max(srcGeom.xy, vec2(1.0)), vec2(0.001), vec2(0.999));
    return clamp(cropUv.xy + f * cropUv.zw, vec2(0.001), vec2(0.999));
}

// Resolution-independent silky frosted sampling using hardware mipmaps + 5-tap rotated diamond.
vec3 bgAtSoft(vec2 p, float blurPx) {
    vec2 uv = backdropUv(p);
    float texPerPx = max(tint.a, 0.25);
    float lod = blurPx <= 0.5 ? 0.0 : clamp(log2(max(blurPx * texPerPx * 0.45, 1.0)), 0.0, 5.0);
    if (blurPx <= 0.75) {
        return textureLod(src, uv, lod).rgb;
    }
    vec2 pxToUv = cropUv.zw / max(srcGeom.xy, vec2(1.0));
    vec2 r = pxToUv * (blurPx * 0.52);
    vec2 d0 = vec2( 0.92388 * r.x,  0.38268 * r.y);
    vec2 d1 = vec2(-0.38268 * r.x,  0.92388 * r.y);
    vec2 uvMin = cropUv.xy + vec2(0.001);
    vec2 uvMax = cropUv.xy + cropUv.zw - vec2(0.001);

    vec3 acc = textureLod(src, uv, lod).rgb * 0.28;
    acc += textureLod(src, clamp(uv + d0, uvMin, uvMax), lod).rgb * 0.18;
    acc += textureLod(src, clamp(uv - d0, uvMin, uvMax), lod).rgb * 0.18;
    acc += textureLod(src, clamp(uv + d1, uvMin, uvMax), lod).rgb * 0.18;
    acc += textureLod(src, clamp(uv - d1, uvMin, uvMax), lod).rgb * 0.18;
    return acc;
}

void main() {
    vec2 uv = qt_TexCoord0;
    float a = texture(mask, uv).a;
    if (a <= 0.002) {
        fragColor = vec4(0.0);
        return;
    }

    vec3 tintC = tint.rgb;
    if (itemAndBevel.w < 0.5) {
        fragColor = vec4(tintC * a, a) * qt_Opacity;
        return;
    }

    vec2 safeItem = max(itemAndBevel.xy, vec2(1.0));
    vec2 p = uv * safeItem + srcGeom.zw;

    // Solid vibrancy mode (high-contrast or material == "solid")
    vec3 bgS = bgAtSoft(p, 5.5);
    float ls = dot(bgS, vec3(0.299, 0.587, 0.114));
    bgS = mix(vec3(ls), bgS, 1.35);
    vec3 solid = mix(bgS, tintC, clamp(intensity, 0.0, 1.0)) + 0.04;

    // Glass refraction through the glyph height field
    vec2 d = lightAndTex.zw;
    vec2 g = vec2(H(uv + vec2(d.x, 0.0)) - H(uv - vec2(d.x, 0.0)),
                  H(uv + vec2(0.0, d.y)) - H(uv - vec2(0.0, d.y))) * 0.5;
    float gLen = length(g);
    float slope = gLen * itemAndBevel.z;
    float s = clamp(slope, 0.0, 1.0);
    // Projected outward surface normal (points out of the glyph)
    vec2 n2 = gLen > 1e-6 ? -g / gLen : vec2(0.0);

    // Snell-style bend: displace along the slope with smooth Hermite S-curve
    float bend = s * s * (3.0 - 2.0 * s);
    vec2 shift = n2 * refractPx * (0.35 * s + 0.65 * bend);

    // Frost blur scales smoothly with intensity; bevel edges stay slightly crisper like curved glass
    float bodyBlur = mix(1.4, 7.5, clamp(intensity, 0.0, 1.0)) * mix(1.0, 0.55, bend);
    vec3 bg;
    bg.r = bgAtSoft(p - shift * 1.10, bodyBlur).r; // dispersion: red bends least, blue most
    bg.g = bgAtSoft(p - shift,        bodyBlur).g;
    bg.b = bgAtSoft(p - shift * 0.90, bodyBlur).b;

    // Vibrant glass saturation + clean luminous lift
    float lg = dot(bg, vec3(0.299, 0.587, 0.114));
    bg = mix(vec3(lg), bg, 1.30);
    vec3 glass = bg * 1.12 + 0.065;

    // Milky frost & optional tint (~36% frost at default intensity=0.46 -> wallpaper shines through clearly)
    float frost = 0.14 + 0.48 * clamp(intensity, 0.0, 1.0);
    glass = mix(glass, mix(vec3(1.0), tintC, 0.85), frost);
    glass = mix(glass, glass * tintC, 0.35 * (1.0 - tintC.r * tintC.g * tintC.b));

    // Directional bevel shading: crisp lit flank, graceful shadowed flank, clean flat face in the middle
    vec2 lDir = normalize(lightAndTex.xy);
    float facing = dot(n2, lDir);
    float shade = facing * smoothstep(0.18, 0.78, s);
    glass *= 1.0 + (shade >= 0.0 ? 0.16 * shade : 0.08 * shade);
    glass += 0.10 * max(shade, 0.0) * (1.0 - 0.40 * intensity);

    // Delicate crystalline specular rim hugging the outer bevel edge
    float rimEdge = smoothstep(0.62, 0.98, s);
    float keyRim = pow(max(facing, 0.0), 1.30) * rimEdge;
    float oppRim = pow(max(-facing, 0.0), 1.80) * rimEdge * 0.46;
    float fresnelRim = rimEdge * 0.14;
    glass += (keyRim * 0.32 + oppRim * 0.16 + fresnelRim) * (1.0 - 0.30 * clamp(intensity, 0.0, 1.0));

    vec3 col = mix(solid, glass, clamp(mode, 0.0, 1.0));
    fragColor = vec4(clamp(col, 0.0, 1.0) * a, a) * qt_Opacity;
}
