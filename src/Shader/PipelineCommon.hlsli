// Shared by rigid SA meshes. Keep register ranges aligned with CPipelineCommon.
row_major float4x4 world : register(c0);
row_major float4x4 view : register(c4);
row_major float4x4 projection : register(c8);
float4 fogRange : register(c12);
float4 material : register(c13); // RGBA bytes

sampler2D baseTexture : register(s0);
float4 fogColour : register(c0);
float4 flags : register(c1);

float4 ModulateTexel(float4 colour, float4 texel)
{
    float3 vertex = floor(colour.rgb * 255.0 + 0.5);
    colour.rgb = min(255.0, floor(vertex * floor(texel.rgb * 255.0 + 0.5) / 128.0)) / 255.0;
    colour.a *= texel.a;
    return colour;
}

float4 Modulate(float4 colour, float2 uv)
{
    if (flags.x > 0)
        return ModulateTexel(colour, tex2D(baseTexture, uv));
    return colour;
}
