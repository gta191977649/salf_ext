#include "PipelineCommon.hlsli"

float4 primary : register(c14);
float4 additive : register(c15);

struct tBuildingVertex
{
    float4 position : POSITION;
    float4 colour : COLOR0;
    float4 uv : TEXCOORD0;
};

tBuildingVertex BuildingVS(float4 position : POSITION, float4 prelit : COLOR0, float2 uv : TEXCOORD0)
{
    tBuildingVertex v;
    float4 eye = mul(mul(position, world), view);
    v.position = mul(eye, projection);
    v.uv = float4(uv, saturate((eye.z - fogRange.x) * fogRange.y), eye.z);

    // SLUS_215.90 sector VIF V4-5 expands each channel to n * 8.
    // Only reverse the converter's floor(n * 255 / 31) for exact triples.
    float3 packed = floor(prelit.rgb * 31.0 + 0.5);
    float3 bytes = floor(prelit.rgb * 255.0 + 0.5);
    float3 lit = bytes * material.rgb / 255.0;
    if (primary.w > 0)
        lit = min(255.0, bytes * primary.rgb + additive.rgb);
    else if (all(floor(packed * (255.0 / 31.0)) == bytes) && all(material.rgb == 255.0))
    {
        float shadow = saturate(1.0 - max(bytes.r, max(bytes.g, bytes.b)) / 128.0);
        float fill = prelit.a > 0.0 ? additive.w * shadow : 0.0;
        lit = floor(min(255.0, packed * 8.0 * primary.rgb + additive.rgb + fill));
    }
    v.colour = float4(lit, prelit.a * material.a) / 255.0;
    return v;
}

float4 BuildingPS(tBuildingVertex v) : COLOR
{
    float4 c;
    if (flags.y > 0)
    {
        // GS TEX1, LCM=0 and L=0. Q is reciprocal camera depth.
        float mip = clamp(log2(max(v.uv.w, 1e-6)) + flags.z, 0.0, flags.w);
        c = ModulateTexel(v.colour, tex2Dlod(baseTexture, float4(v.uv.xy, 0, mip)));
    }
    else
        c = Modulate(v.colour, v.uv.xy);
    return float4(lerp(c.rgb, fogColour.rgb, v.uv.z), c.a);
}
