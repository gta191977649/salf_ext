// SLUS-21590 rigid lighting and MatFX, following SkyGfx-VCS's calibrated vehicle path.
// The SA instance buffer already contains decoded, floating-point normals.
#include "PipelineCommon.hlsli"
float4 ambient : register(c14);
float4 lightDirection[4] : register(c15);
float4 lightColour[4] : register(c19);
float4 right : register(c23);

struct tVertex
{
    float4 position : POSITION;
    float4 colour : COLOR0;
    float3 uv : TEXCOORD0;
    float2 environment : TEXCOORD1;
};

tVertex VehicleVS(float4 position : POSITION, float3 normal : NORMAL, float2 uv : TEXCOORD0)
{
    tVertex v;
    float4 eye = mul(mul(position, world), view);
    v.position = mul(eye, projection);
    float3 n = normalize(mul(normal, (float3x3)world));
    float3 light = min(255.0, floor(1.6 * floor(ambient.xyz)));
    [unroll] for (int i = 0; i < 4; ++i)
        light += max(0, dot(n, -lightDirection[i].xyz)) * lightColour[i].rgb;
    v.colour = float4(min(255.0, floor(light * material.rgb / 510.0)), material.a) / 255.0;
    v.environment = 0.5 - 0.5 * float2(dot(n, right.xyz), n.z);
    v.uv = float3(uv, saturate((eye.z - fogRange.x) * fogRange.y));
    return v;
}

sampler2D reflection : register(s1);

float4 VehiclePS(tVertex v) : COLOR
{
    float4 c = Modulate(v.colour, v.uv.xy);
    if (flags.y > 0)
    {
        // SkyGfx Leeds reflection pass uses DESTBLEND ONE in LCS and INVSRCALPHA in VCS.
        float3 reflected = tex2D(reflection, v.environment).rgb;
        c.rgb = flags.z > 0 ? saturate(c.rgb + reflected * flags.y) : lerp(c.rgb, reflected, flags.y);
    }
    // Keep final glass and cutout alpha intact for the PS2 depth split in PipelineCommon.
    return float4(lerp(c.rgb, fogColour.rgb, v.uv.z), c.a);
}
