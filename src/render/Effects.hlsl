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

// Liquid glass and frosted panels, clipped to a rounded shape. color is the
// tint (alpha = strength; 0 for clear glass), border the light colour (alpha = light strength), extra.x the glass thickness in logical units (0 = plain
// frost) and extra.y the bevel width. The source is a sharp copy of the
// backdrop for clear glass, or the blur pyramid for frosted glass.
//
// A physically based thin lens, after the published reverse engineering of
// Apple's Liquid Glass (kube.io, RefractGL, liquid-glass-fx) and standard
// real-time optics (Snell, Schlick Fresnel, GGX):
//  - Shape: a slab whose top is flat in the middle and rolls down to the rim
//    along a convex squircle, h(t) = (1 - (1 - t)^4)^(1/4). The height
//    field's gradient gives the surface normal.
//  - Refraction: the view ray enters the curved top (n = 1.5) and travels to
//    the content plane one thickness below; where it lands is what shows.
//    The middle is undistorted, the rim compresses and magnifies content.
//  - Dispersion: six wavelengths (Cauchy-like index spread) recombined with
//    spectral weights, so the rim splits light smoothly instead of in three
//    hard RGB copies.
//  - Reflection: Schlick Fresnel mixes in what the rim mirrors: the content
//    just outside the glass plus a soft studio environment (bright above).
//  - Light: GGX highlights from a key light (upper left) and a rim light
//    (lower right), and the caustic glow that light focused through the
//    slab leaves on the far inner rim.
// Each step is linear in premultiplied colour, so translucent backdrops
// (Mica) keep their alpha.

static const float glassIndex = 1.5;

// Squircle roll-off: height and slope over t = 0 at the rim to 1 on top.
float rimHeight(float t) { const float u = 1 - saturate(t); return pow(max(1 - u * u * u * u, 0), .25); }
float rimSlope(float t) {
    const float u = 1 - saturate(t);
    return u * u * u * pow(max(1 - u * u * u * u, 1e-3), -.75);
}

// Where the ray through a surface with this normal meets the content plane,
// as an offset in logical units, for one refractive index.
float2 landing(float3 normal, float index, float depth, float reach) {
    const float3 ray = refract(float3(0, 0, -1), normal, 1 / index);
    const float2 offset = ray.xy / max(-ray.z, .2) * depth;
    const float length2 = dot(offset, offset);
    return length2 > reach * reach ? offset * (reach * rsqrt(length2)) : offset;
}

// GGX normal distribution (Trowbridge-Reitz) for a highlight.
float ggx(float3 normal, float3 light, float roughness) {
    const float3 half = normalize(light + float3(0, 0, 1));
    const float a2 = roughness * roughness * roughness * roughness;
    const float nh = saturate(dot(normal, half));
    const float d = nh * nh * (a2 - 1) + 1;
    return a2 / (3.14159265 * d * d);
}

float4 backdropAt(float2 pixel) { return source.Sample(linearSampler, pixel / frame.xy); }

// Which part of a glass item this draw renders (bound at b1 per draw):
// 0 the whole lens from one source; 1 a frosted slab's body from the blurred
// backdrop; 2 that slab's clear rim from the sharp backdrop, faded out toward
// the middle so it lies over the body. Dialog text has to read over any
// workspace, so the middle is frosted while the rim stays clear and bends.
cbuffer GlassPass : register(b1) { float4 glassPass; };

float4 glassMain(Pixel pixel) : SV_Target {
    const float3 box = pixel.box.xyz;
    const float2 footprint = max(float2(abs(ddx(pixel.local.x)), abs(ddy(pixel.local.y))), .0001);
    const float distance = roundedBoxDistance(pixel.local, box);
    const float coverage = saturate(.5 - distance / footprint.x);
    if (coverage <= 0) return float4(0, 0, 0, 0);

    const float thickness = pixel.extra.x, bevel = max(pixel.extra.y, 1);
    const float2 at = pixel.position.xy;
    if (thickness <= 0) {
        // Frosted panel: the blurred backdrop under a tint.
        float4 color = backdropAt(at);
        const float luma = dot(color.rgb, float3(.2126, .7152, .0722));
        color.rgb = max(lerp(luma.xxx, color.rgb, 1.25), 0);
        return saturate(lerp(color, float4(pixel.color.rgb, 1), pixel.color.a)) * coverage;
    }

    // Normals from the shape rounded by at least the bevel, so they turn
    // smoothly around corners instead of creasing along the diagonal.
    const float3 smooth = float3(box.xy, max(box.z, min(bevel, min(box.x, box.y))));
    const float2 outward = roundedBoxNormal(pixel.local, smooth);
    const float t = saturate(-distance / bevel);
    const float slope = rimSlope(t) * thickness / bevel;
    const float3 normal = normalize(float3(outward * slope, 1));
    const float2 toPixels = 1 / footprint;

    // Refraction with spectral dispersion. On the flat top every wavelength
    // lands in the same place, so one sample does.
    float4 color;
    if (slope < 1e-3) {
        color = backdropAt(at);
    } else {
        const float reach = bevel * 1.6;
        static const float3 weights[6] = {
            float3(.45, 0, 0), float3(.35, .1, 0), float3(.2, .4, 0),
            float3(0, .4, .2), float3(0, .1, .35), float3(0, 0, .45)};
        color = 0;
        [unroll] for (int k = 0; k < 6; ++k) {
            const float index = glassIndex + (k / 5.0 - .5) * .045;
            const float4 sample = backdropAt(at + landing(normal, index, thickness, reach) * toPixels);
            color.rgb += sample.rgb * weights[k];
            color.a += sample.a / 6;
        }
    }
    color = lerp(color, float4(pixel.color.rgb, 1), pixel.color.a);
    if (glassPass.x == 1) return saturate(color) * coverage;          // the body: no light

    // Fresnel reflection: the rim mirrors the content beside the glass and a
    // studio environment that is bright above and dim below.
    const float3 reflected = reflect(float3(0, 0, -1), normal);
    const float fresnel = .04 + .96 * pow(1 - saturate(normal.z), 5);
    const float4 mirrored = backdropAt(at + reflected.xy * thickness * 1.2 * toPixels);
    const float sky = saturate(.5 - reflected.y * .5);              // screen y points down
    const float3 studio = pixel.border.rgb * lerp(.08, .9, sky * sky);
    const float4 reflection = float4(lerp(mirrored.rgb, studio, .55), 1);

    // Highlights and the caustic on the far inner rim.
    const float3 key = normalize(float3(-.42, -.72, .55)), back = normalize(float3(.5, .65, .58));
    const float highlight = ggx(normal, key, .16) * .055 + ggx(normal, back, .22) * .02;
    const float band = pow(1 - t, 2.5);
    const float caustic = band * pow(saturate(dot(outward, -normalize(key.xy))), 2) * .22;
    // A hairline where the glass meets the air, crisp at any scale.
    const float hairline = saturate(1 - abs(distance + footprint.x * .75) / (footprint.x * 1.2)) * .3;

    const float strength = pixel.border.a;
    color = lerp(color, reflection, saturate(fresnel * strength));
    color.rgb += pixel.border.rgb * saturate(highlight + caustic + hairline) * strength * color.a;
    // The rim pass fades into the frosted body over the inner part of the bevel.
    const float rim = glassPass.x == 2 ? 1 - smoothstep(.35, 1, t) : 1;
    return saturate(color) * coverage * rim;
}
