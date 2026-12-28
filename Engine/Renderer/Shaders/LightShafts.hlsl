// Stage 11 screen-space crepuscular light shafts (god rays): marches from each
// pixel toward the projected solar disc, sampling sky radiance through the
// depth-buffer occlusion mask. Gaps between shadow casters (trees, buildings)
// produce warm volumetric beams aligned with the atmospheric sun direction.

cbuffer PostConstants : register(b0)
{
    row_major float4x4 g_InvViewProjection;
    row_major float4x4 g_PrevViewProjection;
    row_major float4x4 g_ViewProjection;
    row_major float4x4 g_View;
    float4 g_CameraPosition;
    float4 g_PostParams0;
    float4 g_PostParams1;
    float4 g_PostParams2;
    float4 g_PostParams3;
    float4 g_PostParams4;
    float4 g_PostParams5;
    float4 g_PostParams6;
    float4 g_PostParams7;
    float4 g_PostParams8;
    float4 g_PostParams9;
    float4 g_PostParams10; // x=enabled, y=strength, z=density, w=decay
    float4 g_PostParams11; // x=sunUV.x, y=sunUV.y, z=sunVisibility, w=unused
};

cbuffer AtmosphereConstants : register(b1)
{
    float4 g_FogParams0;
    float4 g_FogParams1;
    float4 g_FogParams2;
    float4 g_SunColorIntensity;
    float4 g_SunDirection;
};

#include "PostCommon.hlsl"

Texture2D g_Input : register(t0);
Texture2D g_Depth : register(t1);
SamplerState g_LinearClamp : register(s0);

static const int kShaftSamples = 24;

float4 LightShaftsPS(FullscreenVSOut input) : SV_TARGET0
{
    const float3 base = g_Input.SampleLevel(g_LinearClamp, input.UV, 0.0f).rgb;
    if (g_PostParams10.x < 0.5f || g_PostParams10.y <= 0.001f ||
        g_PostParams11.z <= 0.001f)
    {
        return float4(base, 1.0f);
    }

    const float2 sunUV = g_PostParams11.xy;
    const float2 delta = (sunUV - input.UV) *
                         (max(g_PostParams10.z, 0.05f) / (float)kShaftSamples);
    const float decay = clamp(g_PostParams10.w, 0.5f, 0.999f);

    float2 uv = input.UV;
    float illumination = 1.0f;
    float3 accum = float3(0.0f, 0.0f, 0.0f);

    [loop]
    for (int i = 0; i < kShaftSamples; ++i)
    {
        uv += delta;
        if (uv.x < 0.0f || uv.x > 1.0f || uv.y < 0.0f || uv.y > 1.0f)
        {
            break;
        }
        const float depth = g_Depth.SampleLevel(g_LinearClamp, uv, 0.0f).r;
        const float skyMask = smoothstep(0.9990f, 0.99995f, depth);
        const float3 sampleColor =
            g_Input.SampleLevel(g_LinearClamp, uv, 0.0f).rgb;
        const float brightness = saturate(Luminance(sampleColor) * 0.4f);
        accum += sampleColor * skyMask * illumination * (0.35f + brightness);
        illumination *= decay;
    }

    const float sunMax = max(g_SunColorIntensity.r,
        max(g_SunColorIntensity.g, max(g_SunColorIntensity.b, 1e-4f)));
    const float3 sunTint = g_SunColorIntensity.rgb / sunMax;
    const float scale =
        g_PostParams10.y * g_PostParams11.z / (float)kShaftSamples;
    return float4(max(base + accum * scale * sunTint, 0.0f), 1.0f);
}
