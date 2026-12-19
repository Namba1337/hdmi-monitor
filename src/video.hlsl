cbuffer Parameters : register(b0) {
    float width;
    uint format;
    float black;
    float gain;
    float4 coeff;
    float2 scale;
    float2 firstCenter;
    float2 lastCenter;
    float shiftX;
    uint rotation;
#ifdef TEXT_SHADER
    float2 stepUV;
    float2 dimensions;
#endif
};

struct Vertex {
    float4 position : SV_Position;
    float2 uv : TEXCOORD;
};

Vertex vs(uint id : SV_VertexID) {
    Vertex v;
    v.uv = float2((id << 1) & 2, id & 2);
    v.position = float4(v.uv * float2(2, -2) + float2(-1, 1), 0, 1);
    if (rotation == 1) v.uv = float2(v.uv.y, 1 - v.uv.x);
    if (rotation == 2) v.uv = float2(1 - v.uv.y, v.uv.x);
    v.uv = (v.uv - .5) * scale + .5;
    v.uv.x += shiftX;
    return v;
}

Texture2D plane0 : register(t0);
Texture2D plane1 : register(t1);
Texture2D plane2 : register(t2);
SamplerState linearClamp : register(s0);

float4 ps(Vertex v) : SV_Target {
    // Keep bilinear luma filtering inside the selected desktop at its outer pixels.
    float2 uv = clamp(v.uv, firstCenter, lastCenter);
    float4 p = plane0.SampleLevel(linearClamp, uv, 0);
    if (format == 4) return float4(p.bgr, 1);
    float y;
    float2 chroma;
    if (format <= 2) {
        // Each texel contains a pair. Interpolate luma at full horizontal resolution.
        float x = clamp(uv.x * width - .5, 0, width - 1);
        float start = floor(x);
        float pair = floor(start * .5);
        float2 at = float2((pair * 2 + 1) / width, uv.y);
        float4 a = plane0.SampleLevel(linearClamp, at, 0);
        float4 b = plane0.SampleLevel(linearClamp, at + float2(2 / width, 0), 0);
        if (format == 2) {
            a = a.grab; b = b.grab; p = p.grab;
        }
        float2 luma = (start - pair * 2 > .5) ? float2(a.b, b.r) : a.rb;
        y = lerp(luma.x, luma.y, frac(x));
        chroma = p.ga;
    } else {
        y = p.r;
        chroma = plane1.SampleLevel(linearClamp, uv, 0).rg;
        if (format >= 5) chroma.y = plane2.SampleLevel(linearClamp, uv, 0).r;
        if (format == 6) chroma = chroma.yx;
    }
    chroma -= 128.0 / 255.0;
    float3 rgb = (y - black) * gain + float3(coeff.x * chroma.y,
        dot(coeff.yz, chroma), coeff.w * chroma.x);
    return float4(rgb, 1);
}
