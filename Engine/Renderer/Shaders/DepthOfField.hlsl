// Stage 11 circle-of-confusion depth of field: computes a per-pixel blur radius
// from reconstructed view distance versus a focus plane, then performs a
// golden-angle spiral gather with depth-aware weights so out-of-focus foreground
// silhouettes can bleed over sharp backgrounds without smearing sharp geometry.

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

static const float kGoldenAngle = 2.39996323f;
static const uint kTapCount = 16u;

float MaxBlurPixels()
{
    // Configured at 1080p height and scaled to the current render resolution.
    return max(g_PostParams9.w, 0.0f) * saturate(g_PostParams8.w) *
           max(g_PostParams0.y / 1080.0f, 0.25f);
}

float CircleOfConfusion(float distance, float maxRadius)
{
    const float focus = max(g_PostParams9.y, 0.05f);
    const float range = max(g_PostParams9.z, 0.05f);
    const float defocus = saturate((abs(distance - focus) - range) / range);
    return defocus * maxRadius;
}

float4 DepthOfFieldPS(FullscreenVSOut input) : SV_TARGET0
{
    const float2 viewport = max(g_PostParams0.xy, float2(1.0f, 1.0f));
    const int2 pixel = int2(input.Position.xy);
    const float3 center = g_Input.Load(int3(pixel, 0)).rgb;
    const float maxRadius = MaxBlurPixels();
    if (g_PostParams9.x < 0.5f || maxRadius < 0.25f)
    {
        return float4(center, 1.0f);
    }

    const float2 ndc = PixelToNdc(input.Position.xy, viewport);
    const float depth = g_Depth.Load(int3(pixel, 0)).r;
    const float isSky = depth >= 0.9999f ? 1.0f : 0.0f;
    const float3 worldPos = ReconstructWorldPosition(ndc, min(depth, 0.99999f));
    const float centerDist = isSky > 0.5f
        ? 1000.0f : length(worldPos - g_CameraPosition.xyz);
    const float centerCoC = CircleOfConfusion(centerDist, maxRadius);

    float3 accum = center;
    float weightSum = 1.0f;
    float maxSeenCoC = centerCoC;

    for (uint i = 0u; i < kTapCount; ++i)
    {
        const float t = sqrt(((float)i + 0.5f) / (float)kTapCount);
        const float tapRadius = t * centerCoC;
        if (tapRadius < 0.3f)
        {
            continue;
        }
        const float angle = (float)i * kGoldenAngle;
        const float2 offset = float2(cos(angle), sin(angle)) * tapRadius / viewport;
        const float2 sampleUV = saturate(input.UV + offset);
        const int2 samplePixel = clamp(int2(sampleUV * viewport),
                                       int2(0, 0), int2(viewport) - int2(1, 1));
        const float3 sampleColor = g_Input.Load(int3(samplePixel, 0)).rgb;
        const float sampleDepth = g_Depth.Load(int3(samplePixel, 0)).r;
        const float sampleIsSky = sampleDepth >= 0.9999f ? 1.0f : 0.0f;
        const float2 sampleNdc = PixelToNdc(sampleUV * viewport, viewport);
        const float3 sampleWorld = ReconstructWorldPosition(
            sampleNdc, min(sampleDepth, 0.99999f));
        const float sampleDist = sampleIsSky > 0.5f
            ? 1000.0f : length(sampleWorld - g_CameraPosition.xyz);
        const float sampleCoC = CircleOfConfusion(sampleDist, maxRadius);
        maxSeenCoC = max(maxSeenCoC, sampleCoC);

        // Scatter-as-gather: a tap contributes strongly when its own CoC covers
        // the distance to this pixel, or when this pixel is itself defocused.
        const float accept = (sampleCoC >= tapRadius * 0.8f ||
                              centerCoC >= tapRadius) ? 1.0f : 0.2f;
        // Suppress sharp foreground leaking into a distant blurry background.
        const float depthWeight = sampleDist >= centerDist * 0.85f ? 1.0f : 0.35f;
        const float cocWeight = saturate(
            sampleCoC / max(tapRadius, 0.5f) + 0.25f);
        const float weight = accept * depthWeight * cocWeight;
        accum += sampleColor * weight;
        weightSum += weight;
    }

    const float blend = saturate(maxSeenCoC / max(maxRadius, 0.5f));
    return float4(lerp(center, accum / max(weightSum, 1e-4f), blend), 1.0f);
}
