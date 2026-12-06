Texture2D<float> coverageAtlas : register(t0);
#include "Shapes.hlsli"
#include "TextCoverage.hlsli"

// One vertex format serves text, shapes, shadows and glass. mask.y selects
// the kind: > 0 text (atlas offset and row width), 0 shape, -1 check mark,
// -2 shadow, -3 glass (drawn by Effects.hlsl's glassMain).
struct Vertex {
    float2 position : ATTR0;
    float2 local : ATTR1;
    float4 color : ATTR2;
    float4 border : ATTR3;
    float2 mask : ATTR4;
    float4 box : ATTR5;     // half width, half height, radius, border width
    float4 color2 : ATTR6;  // second gradient stop
    float2 extra : ATTR7;   // gradient vector; shadow sigma; glass refraction
};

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

Pixel vertexMain(Vertex vertex) {
    Pixel pixel;
    pixel.position = float4(vertex.position, 0, 1);
    pixel.local = vertex.local;
    pixel.color = vertex.color;
    pixel.border = vertex.border;
    pixel.mask = vertex.mask;
    pixel.box = vertex.box;
    pixel.color2 = vertex.color2;
    pixel.extra = vertex.extra;
    return pixel;
}

float4 premultiply(float4 color) {
    return float4(color.rgb * color.a, color.a);
}

float segmentDistance(float2 p, float2 a, float2 b) {
    float2 direction = b - a;
    return length(p - a - direction * saturate(dot(p - a, direction) / dot(direction, direction)));
}

float4 shapeColor(Pixel pixel) {
    const float2 footprint = max(float2(abs(ddx(pixel.local.x)), abs(ddy(pixel.local.y))), .0001);
    if (pixel.mask.y == -1) {
        const float2 p = pixel.local / pixel.box.xy;
        const float2 bend = float2(.43, .68);
        const float distance = min(segmentDistance(p, float2(.23, .51), bend),
                                   segmentDistance(p, bend, float2(.77, .32)));
        return premultiply(pixel.color) * saturate(.5 + (.065 - distance) * pixel.box.x / footprint.x);
    }
    if (pixel.mask.y == -2) {
        // An outer shadow, as CSS draws it: never under the item itself, so
        // translucent items and glass do not darken their own backdrop.
        // mask.x/extra.y: item offset from the shadow; box.w: spread.
        return premultiply(pixel.color) * outerRoundedBoxShadow(pixel.local, pixel.box.xyz, pixel.extra.x,
            float2(pixel.mask.x, pixel.extra.y), pixel.box.w, footprint.x);
    }
    if (pixel.mask.y == 0) {
        // Fill (flat or two-stop linear gradient) under a border of any
        // logical width; the border composites over the fill in its ring.
        const float distance = roundedBoxDistance(pixel.local, pixel.box.xyz);
        const float outer = saturate(.5 - distance / footprint.x);
        const float inner = saturate(.5 - (distance + pixel.box.w) / footprint.x);
        // A zero gradient vector means a flat fill; color2 is then unused.
        const float t = any(pixel.extra != 0) ? saturate(.5 + dot(pixel.local, pixel.extra)) : 0;
        const float4 fill = premultiply(lerp(pixel.color, pixel.color2, t));
        const float4 border = premultiply(pixel.border);
        return fill * inner + (border + fill * (1 - border.a)) * (outer - inner);
    }
    return float4(0, 0, 0, 0);
}

float coverageAt(uint address) {
    return coverageAtlas.Load(int3(address & 1023, address >> 10, 0));
}

// Grayscale: one coverage byte per device pixel, packed with no per-run
// padding. Load only this pixel, never sampling into an adjacent mask.
float4 fragmentMain(Pixel pixel) : SV_Target {
    if (pixel.mask.y <= 0) return shapeColor(pixel);
    const uint address = (uint)pixel.mask.x + (uint)pixel.local.y * (uint)pixel.mask.y + (uint)pixel.local.x;
    const float coverage = coverageAt(address);
    // Blend in the same gamma-corrected, contrast-enhanced space DirectWrite
    // uses for grayscale text, with Microsoft Terminal's light-on-dark rule:
    // dark text gets the monitor's enhanced contrast, light text less of it.
    const float3 foreground = pixel.color.rgb;
    const float intensity = dot(foreground, float3(.25, .5, .25));
    const float contrast = textParameters.x * saturate(3 - 4 * dot(foreground, float3(.30, .59, .11)));
    return premultiply(pixel.color) * correctedAlpha(coverage, intensity, contrast, gammaRatios);
}

// Subpixel: three coverage bytes (R, G, B) per device pixel. Shapes write
// their alpha as coverage so the dual-source blend equals premultiplied
// blending for them.
struct LcdPixel {
    float4 color : SV_Target0;
    float4 coverage : SV_Target1;
};
LcdPixel lcdMain(Pixel pixel) {
    LcdPixel result;
    if (pixel.mask.y <= 0) {
        result.color = shapeColor(pixel);
        result.coverage = result.color.aaaa;
        return result;
    }
    const uint address = (uint)pixel.mask.x + ((uint)pixel.local.y * (uint)pixel.mask.y + (uint)pixel.local.x) * 3;
    float3 coverage = float3(coverageAt(address), coverageAt(address + 1), coverageAt(address + 2));
    if (textParameters.w > .5) coverage = coverage.bgr;
    const float gray = dot(coverage, float3(1, 1, 1) / 3);
    coverage = lerp(float3(gray, gray, gray), coverage, textParameters.z);
    const float3 foreground = pixel.color.rgb;
    const float contrast = textParameters.y * saturate(3 - 4 * dot(foreground, float3(.30, .59, .11)));
    coverage = float3(correctedAlpha(coverage.r, foreground.r, contrast, gammaRatios),
                      correctedAlpha(coverage.g, foreground.g, contrast, gammaRatios),
                      correctedAlpha(coverage.b, foreground.b, contrast, gammaRatios)) * pixel.color.a;
    result.color = float4(foreground * coverage, 0);
    result.coverage = float4(coverage, 0);
    return result;
}
