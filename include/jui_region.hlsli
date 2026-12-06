// Input contract for JUI shader regions (jui_painter_region, jui::drawing::Shader).
//
// A region's pixel shader runs after JUI's painter vertex stage, so its input
// must be exactly this structure (same order and semantics). Example:
//
//   #include "jui_region.hlsli"
//   cbuffer Region : register(b1) { float4 color; };   // per-region data
//   float4 fragmentMain(JuiRegionFragment f) : SV_Target {
//       return float4(color.rgb * f.uv.x, 1);          // premultiplied output
//   }
//
// b0 carries JUI's pass data and must not be redeclared with other meaning.
#ifndef JUI_REGION_HLSLI
#define JUI_REGION_HLSLI

struct JuiRegionFragment {
    float4 position : SV_POSITION; // Physical pixel center in the target.
    float2 uv : TEXCOORD0;         // 0..1 across the region.
    float2 local : TEXCOORD1;      // 0..1 across the region (same as uv).
    float4 top : COLOR0;           // Unused by regions.
    float4 bottom : COLOR1;        // Unused by regions.
    float4 shape : TEXCOORD2;      // xy: half the region size in physical pixels.
    float kind : TEXCOORD3;        // Unused by regions.
};

// Region size in physical pixels.
float2 juiRegionSize(JuiRegionFragment f) { return f.shape.xy * 2; }

#endif
