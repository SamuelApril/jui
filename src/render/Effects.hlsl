// Backdrop effects for JUI scenes: a dual-filter (Kawase) blur pyramid,
// frosted and liquid glass, and the final copy to the window. Scene.hlsl's
// vertexMain feeds every entry point; Shapes.hlsli binds the pass constants.
Texture2D<float4> source : register(t0);
SamplerState linearSampler : register(s0);
#include "Shapes.hlsli"

struct Pixel {
    float4 position : SV_Position;
    float2 local : TEXCOORD0;
    nointerpolation float4 color : COLOR0;
    nointerpolation float4 border : COLOR1;
    nointerpolation float2 mask : TEXCOORD1;
    nointerpolation float4 box : TEXCOORD2;
    nointerpolation float4 color2 : COLOR2;
    nointerpolation float2 extra : TEXCOORD3;
};

float2 targetUv(Pixel pixel) { return pixel.position.xy / frame.xy; }

// Exact copy of the composed scene to the window (nearest, same size).
float4 copyMain(Pixel pixel) : SV_Target {
    return source.Load(int3(pixel.position.xy, 0));
}

// Dual filter, after Marius Bjorge (SIGGRAPH 2015): five taps going down,
// eight going up, half-texel offsets; most work happens at low resolution.
float4 downMain(Pixel pixel) : SV_Target {
    const float2 uv = targetUv(pixel), h = frame.zw * 0.5;
    float4 sum = source.Sample(linearSampler, uv) * 4;
    sum += source.Sample(linearSampler, uv - h);
    sum += source.Sample(linearSampler, uv + h);
    sum += source.Sample(linearSampler, uv + float2(h.x, -h.y));
    sum += source.Sample(linearSampler, uv - float2(h.x, -h.y));
    return sum / 8;
}
float4 upMain(Pixel pixel) : SV_Target {
    const float2 uv = targetUv(pixel), h = frame.zw * 0.5;
    float4 sum = source.Sample(linearSampler, uv + float2(-h.x * 2, 0));
    sum += source.Sample(linearSampler, uv + float2(-h.x, h.y)) * 2;
    sum += source.Sample(linearSampler, uv + float2(0, h.y * 2));
    sum += source.Sample(linearSampler, uv + float2(h.x, h.y)) * 2;
    sum += source.Sample(linearSampler, uv + float2(h.x * 2, 0));
    sum += source.Sample(linearSampler, uv + float2(h.x, -h.y)) * 2;
    sum += source.Sample(linearSampler, uv + float2(0, -h.y * 2));
    sum += source.Sample(linearSampler, uv + float2(-h.x, -h.y)) * 2;
    return sum / 12;
}

// A blurred backdrop clipped to a rounded shape. color is the tint (its alpha
// is the tint strength), border the rim light, extra.x the refraction depth in
// logical units (0 for plain blur) and extra.y the bevel width.
float4 glassMain(Pixel pixel) : SV_Target {
    const float3 box = pixel.box.xyz;
    const float2 footprint = max(float2(abs(ddx(pixel.local.x)), abs(ddy(pixel.local.y))), .0001);
    const float distance = roundedBoxDistance(pixel.local, box);
    const float coverage = saturate(.5 - distance / footprint.x);
    if (coverage <= 0) return float4(0, 0, 0, 0);

    // Liquid glass bends light near the rim like a convex lens edge: the
    // closer to the edge, the further the sample moves inward.
    const float bevel = max(pixel.extra.y, 1);
    const float edge = saturate(1 + distance / bevel);          // 0 inside, 1 at the rim
    const float2 normal = roundedBoxNormal(pixel.local, box);
    const float bend = pixel.extra.x * edge * edge;
    const float2 offset = -normal * bend / footprint;             // logical -> pixels
    float2 uv = (pixel.position.xy + offset) / frame.xy;
    float3 color = source.Sample(linearSampler, uv).rgb;
    if (pixel.extra.x > 0) {
        // A slight dispersion at the rim, as light splits in real glass.
        const float2 spread = normal * edge * 1.5 / frame.xy;
        color.r = source.Sample(linearSampler, uv - spread).r;
        color.b = source.Sample(linearSampler, uv + spread).b;
    }
    // Vibrancy: keep backdrop color alive under the frost.
    const float luma = dot(color, float3(.2126, .7152, .0722));
    color = lerp(luma.xxx, color, 1.35);
    color = lerp(color, pixel.color.rgb, pixel.color.a);
    // Specular rim: brightest where the edge faces the light (upper left).
    const float light = saturate(dot(normal, normalize(float2(-.6, -.8))));
    const float rim = pow(edge, 3) * (.35 + .65 * light) * pixel.border.a;
    color = lerp(color, pixel.border.rgb, saturate(rim));
    return float4(saturate(color) * coverage, coverage);
}
