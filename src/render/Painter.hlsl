// Shared primitive program: local geometry stays independent of target transforms.
Texture2D asset : register(t0);
SamplerState sampling : register(s0);
#include "TextCoverage.hlsli"
#define JUI_SHAPE_FUNCTIONS_ONLY
#include "Shapes.hlsli"

cbuffer TextPolicy : register(b0) {
    float4 gammaRatios;
    float4 textParameters;
};

struct Vertex {
    float2 position : ATTR0;
    float2 uv : ATTR1;
    float2 local : ATTR2;
    float4 top : ATTR3;
    float4 bottom : ATTR4;
    float4 shape : ATTR5; // half width, half height, radius, inside stroke
    float2 style : ATTR6;
};
struct Fragment {
    float4 position : SV_POSITION;
    float2 uv : TEXCOORD0;
    float2 local : TEXCOORD1;
    float4 top : COLOR0;
    float4 bottom : COLOR1;
    float4 shape : TEXCOORD2;
    float kind : TEXCOORD3;
};
Fragment vertexMain(Vertex v) {
    Fragment f;
    f.position = float4(v.position, 0, 1);
    f.uv = v.uv; f.local = v.local;
    f.top = v.top; f.bottom = v.bottom;
    f.shape = v.shape; f.kind = v.style.x;
    return f;
}
float cycle(float x, float length) { return x - length * floor(x / length); }

float pattern(Fragment f) {
    const float2 at = f.local * (2 * f.shape.xy);
    const float stroke = max(.5, f.shape.w);
    if (f.kind > 5.5)
        return 1 - smoothstep(-.5, .5, cycle(at.x, 7 * stroke) - 4 * stroke);
    float distance;
    if (f.kind > 4.5) {
        const float x = cycle(at.x, 2 * stroke) - .5 * stroke;
        distance = length(float2(x, at.y - .5 * stroke)) - .5 * stroke;
    } else {
        const float frequency = 6.28318530718 / (6 * stroke);
        const float amplitude = .75 * stroke;
        const float center = 1.5 * stroke + sin(at.x * frequency) * amplitude;
        const float slope = amplitude * frequency * cos(at.x * frequency);
        distance = abs(at.y - center) * rsqrt(1 + slope * slope) - .5 * stroke;
    }
    const float aa = max(.35, fwidth(distance) * .5);
    return 1 - smoothstep(-aa, aa, distance);
}
float4 fragmentMain(Fragment f) : SV_TARGET {
    if (f.kind > 9.5) {
        // The quad extends beyond the caster. Local coordinates still use
        // the caster's box, so the same shadow function serves both renderers.
        const float2 local = (f.local * 2 - 1) * f.shape.xy;
        const float footprint = max(abs(ddx(local.x)) + abs(ddy(local.x)), .0001);
        return f.top * outerRoundedBoxShadow(local - f.uv, f.shape.xyz, f.shape.w, f.uv, 0, footprint);
    }
    if (f.kind > 8.5) {
        // JUI_PAINT_TRIANGLE: inside u >= 0, v >= 0 and u + v <= 1, each edge
        // ramped over one target pixel.
        const float2 uv = f.local;
        const float sum = uv.x + uv.y - 1;
        const float edge = max(max(-uv.x / max(fwidth(uv.x), 0.00001), -uv.y / max(fwidth(uv.y), 0.00001)),
                               sum / max(fwidth(sum), 0.00001));
        return f.top * saturate(0.5 - edge);
    }
    if (f.kind > 2.5 && f.kind < 3.5) {
        const float alpha = asset.Load(int3(int2(f.uv), 0)).r;
        const float3 foreground = f.top.a > 0 ? f.top.rgb / f.top.a : float3(0, 0, 0);
        const float intensity = dot(foreground, float3(.25, .5, .25));
        const float contrast = textParameters.x * saturate(3 - 4 * dot(foreground, float3(.30, .59, .11)));
        return f.top * correctedAlpha(alpha, intensity, contrast, gammaRatios);
    }
    float2 p = (f.local * 2 - 1) * f.shape.xy;
    float distance = roundedBoxDistance(p, f.shape.xyz);
    // Derivatives express the coverage ramp in target pixels even when scaled.
    float ramp = max(fwidth(distance), 0.00001);
    float coverage = saturate(0.5 - distance / ramp);
    if (f.kind < 3.5 && f.shape.w > 0) {
        float2 inner = max(f.shape.xy - f.shape.w, 0);
        if (min(inner.x, inner.y) > 0) {
            float d = roundedBoxDistance(p, float3(inner, max(f.shape.z - f.shape.w, 0)));
            coverage *= saturate(0.5 + d / max(fwidth(d), 0.00001));
        }
    }
    float4 color = lerp(f.top, f.bottom, saturate(f.local.y));
    if (f.kind > 6.5) {
        const bool checker = f.kind > 7.5;
        const float cell = checker ? max(1, f.shape.w) : 1;
        const float2 index = floor(f.local * (2 * f.shape.xy) / cell);
        color = ((cycle(index.x + index.y, 2) >= 1) != checker) ? f.top : f.bottom;
    } else if (f.kind > 3.5)
        color = f.top * pattern(f);
    else if (f.kind > 1.5)
        color *= asset.Sample(sampling, f.uv).r;
    else if (f.kind > 0.5)
        color *= asset.Sample(sampling, f.uv);
    return color * coverage;
}

struct LcdFragment {
    float4 color : SV_Target0;
    float4 coverage : SV_Target1;
};
LcdFragment lcdMain(Fragment f) {
    float3 coverage = asset.Load(int3(int2(f.uv), 0)).rgb;
    if (textParameters.w > .5) coverage = coverage.bgr;
    const float gray = dot(coverage, float3(1, 1, 1) / 3);
    coverage = lerp(float3(gray, gray, gray), coverage, textParameters.z);
    const float3 foreground = f.top.rgb;
    const float contrast = textParameters.y * saturate(3 - 4 * dot(foreground, float3(.30, .59, .11)));
    coverage = float3(correctedAlpha(coverage.r, foreground.r, contrast, gammaRatios),
                      correctedAlpha(coverage.g, foreground.g, contrast, gammaRatios),
                      correctedAlpha(coverage.b, foreground.b, contrast, gammaRatios));
    LcdFragment result;
    result.color = float4(foreground * coverage, 0);
    result.coverage = float4(coverage, 0);
    return result;
}
