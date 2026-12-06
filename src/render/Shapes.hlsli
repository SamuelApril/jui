// Shared shape math for JUI's scene and effect shaders. Local coordinates are
// logical units relative to the shape's center; box = (half width, half
// height, corner radius).

// Constants bound at b0 for every scene and effect pass: text policy (see
// TextCoverage.hlsli) and the frame: target size in pixels, then the source
// texel size for blur passes (zero elsewhere).
#ifndef JUI_SHAPE_FUNCTIONS_ONLY
cbuffer ScenePass : register(b0) {
    float4 gammaRatios;
    float4 textParameters;
    float4 frame;
};
#endif

// Signed distance to a rounded rectangle (negative inside), as in Inigo
// Quilez's formulation.
float roundedBoxDistance(float2 p, float3 box) {
    const float2 corner = abs(p) - box.xy + box.z;
    return length(max(corner, 0)) + min(max(corner.x, corner.y), 0) - box.z;
}

// Outward unit normal of the rounded rectangle at p, for refraction and rims.
float2 roundedBoxNormal(float2 p, float3 box) {
    const float2 corner = abs(p) - box.xy + box.z;
    float2 n = corner.x > 0 && corner.y > 0 ? normalize(corner)
             : (corner.x > corner.y ? float2(1, 0) : float2(0, 1));
    return n * sign(p + 1e-5);
}

// Gaussian-blurred rounded-rectangle coverage: closed form along x, four
// samples along y. Evan Wallace, "Fast Rounded Rectangle Shadows" (CC0).
float gaussian(float x, float sigma) {
    return exp(-(x * x) / (2 * sigma * sigma)) / (2.50662827 * sigma);
}
float2 erf2(float2 x) {
    const float2 s = sign(x), a = abs(x);
    x = 1 + (0.278393 + (0.230389 + 0.000972 * a + 0.078108 * a * a) * a) * a;
    x *= x;
    return s - s / (x * x);
}
float shadowX(float x, float y, float sigma, float corner, float2 halfSize) {
    const float delta = min(halfSize.y - corner - abs(y), 0);
    const float curved = halfSize.x - corner + sqrt(max(0, corner * corner - delta * delta));
    const float2 integral = 0.5 + 0.5 * erf2((x + float2(-curved, curved)) * (0.70710678 / sigma));
    return integral.y - integral.x;
}
float roundedBoxShadow(float2 p, float3 box, float sigma) {
    const float low = p.y - box.y, high = p.y + box.y;
    const float first = clamp(-3 * sigma, low, high), last = clamp(3 * sigma, low, high);
    const float step = (last - first) / 4;
    float y = first + step * 0.5, value = 0;
    [unroll] for (int i = 0; i < 4; ++i) {
        value += shadowX(p.x, p.y - y, sigma, box.z, box.xy) * gaussian(y, sigma) * step;
        y += step;
    }
    return value;
}

// Exclude the caster so a translucent item never darkens its own backdrop.
float outerRoundedBoxShadow(float2 p, float3 castBox, float sigma, float2 offset, float spread, float footprint) {
    const float shade = saturate(roundedBoxShadow(p, castBox, sigma));
    const float3 item = float3(max(castBox.xy - spread, 0), max(castBox.z - spread, 0));
    const float inside = saturate(.5 - roundedBoxDistance(p + offset, item) / footprint);
    return shade * (1 - inside);
}
