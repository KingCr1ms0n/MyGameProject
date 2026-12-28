// Stage 11 camera motion blur: reconstructs per-pixel world position from depth
// and reprojects it with the previous frame's ViewProjection to obtain a screen
// velocity, then accumulates a triangular weighted shutter along that vector.
// Per-object velocity is not tracked; camera motion (translation + rotation)
// is blurred, including the sky via far-plane reconstruction.

cbuffer PostConstants : register(b0)
{
    row_major float4x4 g_InvViewProjection;
    row_major float4x4 g_PrevViewProjection;
    row_major float4x4 g_ViewProjection;
    row_major float4x4 g_View;
    float4 g_CameraPosition;
    float4 g_PostParams0; // x=width, y=height, z=1/width, w=1/height
    float4 g_PostParams1;
    float4 g_PostParams2;
    float4 g_PostParams3;
    float4 g_PostParams4;
    float4 g_PostParams5;
    float4 g_PostParams6;
    float4 g_PostParams7;
    float4 g_PostParams8; // x=motionBlurEnabled, y=strength, z=maxVelocity, w=dofStrength
    float4 g_PostParams9; // x=dofEnabled, y=focusDistance, z=focusRange, w=maxBlurRadius
};

#include "PostCommon.hlsl"

Texture2D g_Input : register(t0);
Texture2D g_Depth : register(t1);
SamplerState g_LinearClamp : register(s0);

float4 MotionBlurPS(FullscreenVSOut input) : SV_TARGET0
{
    const float3 center = g_Input.SampleLevel(g_LinearClamp, input.UV, 0.0f).rgb;
    if (g_PostParams8.x < 0.5f || g_PostParams8.y <= 0.001f)
    {
        return float4(center, 1.0f);
    }

    const float2 viewport = max(g_PostParams0.xy, float2(1.0f, 1.0f));
    const float2 ndc = PixelToNdc(input.Position.xy, viewport);
    const float depth = g_Depth.Load(int3(int2(input.Position.xy), 0)).r;
    // Clamp sky depth to the far plane so distant rays still produce rotation
    // velocity instead of exploding to infinity.
    const float3 worldPos = ReconstructWorldPosition(ndc, min(depth, 0.99999f));
    const float4 prevClip = mul(float4(worldPos, 1.0f), g_PrevViewProjection);
    if (prevClip.w <= 1e-5f)
    {
        return float4(center, 1.0f);
    }

    const float2 prevUV = NdcToUV(prevClip.xy / prevClip.w);
    float2 velocity = (input.UV - prevUV) * saturate(g_PostParams8.y);
    const float maxVelocity = max(g_PostParams8.z, 0.0f);
    const float velocityLength = length(velocity);
    if (velocityLength > maxVelocity && velocityLength > 1e-6f)
    {
        velocity *= maxVelocity / velocityLength;
    }
    if (length(velocity * viewport) < 0.35f)
    {
        return float4(center, 1.0f);
    }

    float3 accum = float3(0.0f, 0.0f, 0.0f);
    float weightSum = 0.0f;
    [unroll]
    for (int i = 0; i < 9; ++i)
    {
        const float t = (float)i / 8.0f - 0.5f;
        const float weight = 1.0f - abs(t) * 1.2f;
        const float2 uv = saturate(input.UV + velocity * t);
        accum += g_Input.SampleLevel(g_LinearClamp, uv, 0.0f).rgb * weight;
        weightSum += weight;
    }
    return float4(accum / max(weightSum, 1e-4f), 1.0f);
}
