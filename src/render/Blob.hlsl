// Blob: a smooth rounded union of up to 120 boxes (jui_painter_blob).
//
// Each box is a rounded rectangle given as a signed distance field; the
// boxes are joined with a polynomial smooth minimum (Inigo Quilez, "smooth
// minimum"), so neighbouring boxes melt into one organic outline with
// rounded concave joins instead of stair steps. The result is one coverage
// value per pixel with an optional inner edge and an outer glow, which makes
// a multi-row text highlight read as one soft shape.
//
// Coordinates are physical target pixels (SV_POSITION). Colors arrive
// premultiplied; output is premultiplied.
#include "jui.h"
#define JUI_SHAPE_FUNCTIONS_ONLY
#include "Shapes.hlsli"

cbuffer Blob : register(b1) {
    float4 fillColor;
    float4 edgeColor;
    float4 glowColor;
    float4 shape;   // x: corner radius, y: blend distance, z: edge width, w: glow radius
    float4 info;    // x: box count
    float4 boxes[120]; // x, y, width, height
};

// Polynomial smooth minimum; k is the blend distance in pixels.
float smoothMin(float a, float b, float k) {
    const float h = max(k - abs(a - b), 0) / k;
    return min(a, b) - h * h * k * 0.25;
}

float4 fragmentMain(JuiRegionFragment f) : SV_Target {
    const float2 p = f.position.xy;
    const uint count = (uint)info.x;
    float d = 1e6;
    [loop] for (uint i = 0; i < count; ++i) {
        const float4 b = boxes[i];
        const float2 half = b.zw * 0.5;
        const float radius = min(shape.x, min(half.x, half.y));
        const float di = roundedBoxDistance(p - (b.xy + half), float3(half, radius));
        d = shape.y > 0 ? smoothMin(d, di, shape.y) : min(d, di);
    }
    // One-pixel antialiasing band centred on the outline.
    const float coverage = saturate(0.5 - d);
    float4 color = fillColor * coverage;
    if (shape.z > 0) {
        // Inner edge: a band of width shape.z just inside the outline.
        const float band = saturate(0.5 - abs(d + shape.z * 0.5) + shape.z * 0.5) * coverage;
        color = edgeColor * band + color * (1 - edgeColor.a * band);
    }
    if (shape.w > 0 && d > -0.5) {
        // Soft outer glow that fades with distance outside the outline.
        const float sigma = shape.w * 0.5;
        const float outside = max(d, 0);
        const float g = exp(-(outside * outside) / (2 * sigma * sigma)) * (1 - coverage);
        color += glowColor * g * (1 - color.a);
    }
    return color;
}
