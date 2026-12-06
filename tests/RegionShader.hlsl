// Test shader for jui_painter_region: per-region color at b1, size check.
#include "../include/jui_region.hlsli"
cbuffer Region : register(b1) {
    float4 color;    // Premultiplied fill.
    float4 expected; // xy: region size in physical pixels.
};
float4 fragmentMain(JuiRegionFragment f) : SV_Target {
    // Turn the region blue if JUI passed the wrong size; uv must stay 0..1.
    const bool sized = all(abs(juiRegionSize(f) - expected.xy) < .5);
    const bool inside = all(f.uv >= 0) && all(f.uv <= 1);
    return sized && inside ? color : float4(0, 0, 1, 1);
}
