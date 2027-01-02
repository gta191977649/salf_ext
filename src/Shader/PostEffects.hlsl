// PS2 VCS (SLUS-21590), adapted from SkyGfx-VCS's calibrated GS passes.
// Keep byte arithmetic and signed rounding until the final UNORM write.
sampler2D scene : register(s0);
sampler2D snapshot : register(s1);
sampler2D history : register(s2);
float4 parameters : register(c0);
float4 offsets : register(c1);
float fullResolution : register(c2);

float3 Bytes(sampler2D source, float2 uv)
{
    return floor(tex2D(source, uv).rgb * 255.0 + 0.5);
}

float4 Threshold(float2 uv : TEXCOORD0) : COLOR
{
    return float4(max(Bytes(scene, uv) - parameters.x, 0) / 255.0, 1);
}

float3 Tap(float2 uv, float2 delta)
{
    return floor(Bytes(scene, uv + delta / 256.0) * (19.0 / 128.0));
}

// Four offset quads form one strip. Its three connecting spans also draw.
float3 Span(float2 uv, float2 right, float2 left)
{
    float column = floor(uv.x * 256.0);
    return Tap(uv, floor(0.5 + lerp(left, right, column / 256.0)));
}

float4 FilterLight(float2 uv : TEXCOORD0) : COLOR
{
    float2 a = parameters.xy, b = parameters.zw, c = offsets.xy, d = offsets.zw;
    float3 sum = Tap(uv, a) + Tap(uv, b) + Tap(uv, c) + Tap(uv, d);
    sum += Span(uv, a, b) + Span(uv, b, c) + Span(uv, c, d);
    return float4(sum / 255.0, 1);
}

float4 AddLight(float2 uv : TEXCOORD0) : COLOR
{
    return float4(floor(Bytes(scene, uv) * parameters.x) / 255.0, 1);
}

float3 WhiteSprite(float3 source)
{
    return floor(source * (127.0 / 128.0));
}

float4 CopyColour(float2 uv : TEXCOORD0) : COLOR
{
    // Average the source footprint before the GS byte conversion. A 1x1 grid
    // retains the original centre sample for VCS and native-resolution LCS.
    float2 start = uv - 0.5 * (parameters.xy - 1) * parameters.zw;
    float3 sum = 0;
    for (int y = 0; y < parameters.y; ++y)
        for (int x = 0; x < parameters.x; ++x)
            sum += tex2Dlod(scene, float4(start + float2(x, y) * parameters.zw, 0, 0)).rgb;
    float3 bytes = floor(sum * (255.0 / (parameters.x * parameters.y)) + 0.5);
    return float4(WhiteSprite(bytes) / 255.0, 1);
}

float3 BlendSprite(float3 dst, float3 src, float weight)
{
    return dst + floor((WhiteSprite(src) - dst) * (weight / 128.0));
}

float3 Smear(float3 dst, float2 uv)
{
    // Reproduce the copy's white modulation without downsampling the HD scene.
    float3 source = fullResolution > 0 ? WhiteSprite(Bytes(scene, uv)) : Bytes(snapshot, uv);
    float3 mixed = BlendSprite(dst, source, parameters.w);
    return all(uv >= 0) ? mixed : dst;
}

float4 ApplyColour(float2 uv : TEXCOORD0) : COLOR
{
    float3 original = Bytes(scene, uv);
    float3 dst = original;
    if (parameters.w > 0)
    {
        float2 p = uv - offsets.xy;
        dst = Smear(dst, float2(p.x, uv.y));
        dst = Smear(dst, p);
        dst = Smear(dst, float2(uv.x, p.y));
    }
    // Leeds PS2 adds a modulated copy. PSP uses a per-channel gain. SA-PC is already filtered by the host.
    if (offsets.w == 1.0)
    {
        // Tint the original pixel, before displacement. Preserve the GS copy's byte rounding.
        float3 colour = fullResolution > 0 ? WhiteSprite(original) : Bytes(snapshot, uv);
        dst = min(255.0, dst + floor(colour * (parameters.xyz / 128.0)));
    }
    else if (offsets.w > 1.0)
        dst = min(255.0, floor(dst * parameters.xyz + 0.5));
    dst = BlendSprite(dst, Bytes(history, uv), offsets.z);
    return float4(dst / 255.0, 1);
}

float4 Copy(float2 uv : TEXCOORD0) : COLOR
{
    return tex2D(scene, uv);
}

float4 GradeDisplay(float2 uv : TEXCOORD0) : COLOR
{
    // aap SkyGfx AVColourCorrection uses signed chroma and limits only the luma range.
    float4 pixel = tex2D(scene, uv);
    float y = dot(pixel.rgb, float3(.299, .587, .114));
    float cb = dot(pixel.rgb, float3(-.168736, -.331264, .5));
    float cr = dot(pixel.rgb, float3(.5, -.418688, -.081312));
    y = y * (219.0 / 255.0) + 16.0 / 255.0;
    cb *= 1.23;
    cr *= 1.23;
    float3 residual = float3(1.402 * cr, -.344136 * cb - .714136 * cr, 1.772 * cb);
    return float4(saturate(y + residual), pixel.a);
}
