// Stage 7 temporal anti-aliasing: reprojects the previous frame's history using
// reconstructed world positions and clamps it to the current 3x3 neighborhood
// to suppress ghosting. Also composites bloom before resolving.

cbuffer PostConstants : register(b0)
{
    row_major float4x4 g_InvViewProjection;
    row_major float4x4 g_PrevViewProjection;
    row_major float4x4 g_ViewProjection;
    row_major float4x4 g_View;
    float4 g_CameraPosition;
    float4 g_PostParams0; // x=width, y=height, z=1/width, w=1/height
    float4 g_PostParams1; // x=exposure, y=bloomIntensity, z=bloomThreshold, w=bloomScale
    float4 g_PostParams2; // x=toneMapMode, y=colorGradeEnabled, z=contrast, w=saturation
    float4 g_PostParams3; // x=temperature, y=tint, z=vignette, w=gamma
    float4 g_PostParams4; // x=taaEnabled, y=jitterX, z=jitterY, w=taaBlend
    float4 g_PostParams5; // x=ssaoEnabled, y=ssaoRadius, z=ssaoStrength, w=ssaoBias
    float4 g_PostParams6; // x=frameIndex, y=nearZ, z=farZ, w=unused
    float4 g_PostParams7; // rgb = clear color
};

#include "PostCommon.hlsl"

Texture2D g_SceneHDR : register(t0);
Texture2D g_Bloom : register(t1);
Texture2D g_History : register(t2);
Texture2D g_Depth : register(t3);
SamplerState g_LinearClamp : register(s0);

float4 TAAResolvePS(FullscreenVSOut input) : SV_TARGET0
{
    const float2 viewport = max(g_PostParams0.xy, float2(1.0f, 1.0f));
    const int2 pixel = int2(input.Position.xy);
    const float3 current = g_SceneHDR.Load(int3(pixel, 0)).rgb +
        g_Bloom.SampleLevel(g_LinearClamp, input.UV, 0.0f).rgb *
        max(g_PostParams1.y, 0.0f);

    const float depth = g_Depth.Load(int3(pixel, 0)).r;
    if (depth >= 0.999999f || g_PostParams4.x <= 0.5f || g_PostParams6.x < 1.0f)
    {
        return float4(current, 1.0f);
    }

    const float2 ndc = PixelToNdc(input.Position.xy, viewport);
    const float3 worldPos = ReconstructWorldPosition(ndc, depth);
    const float4 prevClip = mul(float4(worldPos, 1.0f), g_PrevViewProjection);
    if (prevClip.w <= 1e-5f)
    {
        return float4(current, 1.0f);
    }
    const float2 prevUV = NdcToUV(prevClip.xy / prevClip.w);
    if (prevUV.x <= 0.0f || prevUV.x >= 1.0f ||
        prevUV.y <= 0.0f || prevUV.y >= 1.0f)
    {
        return float4(current, 1.0f);
    }

    // Neighborhood clamping (3x3 AABB) prevents stale history from smearing
    // across disocclusions and moving edges.
    float3 boxMin = current;
    float3 boxMax = current;
    [unroll]
    for (int y = -1; y <= 1; ++y)
    {
        [unroll]
        for (int x = -1; x <= 1; ++x)
        {
            const int2 p = clamp(
                pixel + int2(x, y), int2(0, 0), int2(viewport) - int2(1, 1));
            const float3 c = g_SceneHDR.Load(int3(p, 0)).rgb;
            boxMin = min(boxMin, c);
            boxMax = max(boxMax, c);
        }
    }
    const float3 history = clamp(
        g_History.SampleLevel(g_LinearClamp, prevUV, 0.0f).rgb, boxMin, boxMax);
    const float blend = saturate(g_PostParams4.w);
    return float4(lerp(current, history, blend), 1.0f);
}
