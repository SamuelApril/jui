// A tiny test renderer. The red channel carries coverage for an R8 texture.
Texture2D coverage : register(t0);
SamplerState sampling : register(s0);

struct Vertex {
    float2 position : ATTR0;
    float2 uv : ATTR1;
    float4 color : ATTR2;
};

struct Fragment {
    float4 position : SV_POSITION;
    float2 uv : TEXCOORD0;
    float4 color : COLOR0;
};

Fragment vertexMain(Vertex v) {
    Fragment result;
    result.position = float4(v.position, 0, 1);
    result.uv = v.uv;
    result.color = v.color;
    return result;
}

float4 fragmentMain(Fragment f) : SV_TARGET {
    return f.color * coverage.Sample(sampling, f.uv).r;
}
