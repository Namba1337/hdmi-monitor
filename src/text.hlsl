#define TEXT_SHADER 1
#include "video.hlsl"

#ifdef SHARP
float lumaAt(float2 coord) {
    return plane0.SampleLevel(linearClamp, clamp(coord, firstCenter, lastCenter), 0).r;
}
#endif

float4 psText(Vertex v) : SV_Target {
    float2 uv = clamp(v.uv, firstCenter, lastCenter);
#ifdef SHARP
    // Controlled luma boost. Limit halo amplitude and keep sampling within the crop.
    float y = plane0.SampleLevel(linearClamp, uv, 0).r;
    float neighbors = lumaAt(uv + float2(stepUV.x, 0)) + lumaAt(uv - float2(stepUV.x, 0))
                    + lumaAt(uv + float2(0, stepUV.y)) + lumaAt(uv - float2(0, stepUV.y));
    float light = (y - black) * gain;
    float correction = clamp(.72 * (y - neighbors * .25) * gain, -.065, .065);
    light += correction * saturate(10 * min(light, 1 - light));
#else
    // Keep a smooth transition about the half-texel boundary, reducing
    // interpolation between glyph stems and background. No extra reads.
    float2 phase = frac(uv * dimensions - .5);
    float2 remap = saturate((phase - .5) * 1.62 + .5);
    float2 at = clamp(uv + (remap - phase) * stepUV, firstCenter, lastCenter);
    float y = plane0.SampleLevel(linearClamp, at, 0).r;
    float light = (y - black) * gain;
#endif
    // Chroma keeps its original coordinates and linear reconstruction in both modes.
    float2 chroma = plane1.SampleLevel(linearClamp, uv, 0).rg - 128.0 / 255.0;
    return float4(light + float3(coeff.x * chroma.y,
        dot(coeff.yz, chroma), coeff.w * chroma.x), 1);
}
