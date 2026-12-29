// Stage 7 SSAO / GTAO-style screen-space ambient occlusion.
// Pass 1 (SSAORawPS): hemisphere sampling from GBuffer depth + world normal.
// Pass 2 (SSAOBlurPS): depth-aware 3x3 bilateral smoothing.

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
    float4 g_PostParams6; // x=frameIndex, y=highlightWarmth, z=shadowCoolness, w=filmicContrast
    float4 g_PostParams7; // rgb = clear color
};

#include "PostCommon.hlsl"

Texture2D g_NormalRoughness : register(t0);
Texture2D g_Depth : register(t1);
Texture2D g_SSAOInput : register(t2);
SamplerState g_LinearClamp : register(s0);

float Hash12(float2 p)
{
    float3 p3 = frac(float3(p.xyx) * 0.1031f);
    p3 += dot(p3, p3.yzx + 33.33f);
    return frac((p3.x + p3.y) * p3.z);
}

float ViewDepth(float3 worldPos)
{
    return mul(float4(worldPos, 1.0f), g_View).z;
}

float4 SSAORawPS(FullscreenVSOut input) : SV_TARGET0
{
    const float2 viewport = max(g_PostParams0.xy, float2(1.0f, 1.0f));
    const int2 pixel = int2(input.Position.xy);
    const float depth = g_Depth.Load(int3(pixel, 0)).r;
    if (depth >= 0.999999f)
    {
        return float4(1.0f, 1.0f, 1.0f, 1.0f);
    }

    const float2 ndc = PixelToNdc(input.Position.xy, viewport);
    const float3 worldPos = ReconstructWorldPosition(ndc, depth);
    const float3 N = normalize(g_NormalRoughness.Load(int3(pixel, 0)).xyz);
    const float radius = max(g_PostParams5.y, 0.01f);
    const float strength = saturate(g_PostParams5.z);
    const float bias = max(g_PostParams5.w, 0.001f);
    // Spatial-only rotation: a frame-index-dependent seed makes SSAO output
    // nondeterministic between otherwise identical renders and flickers when
    // TAA is disabled. The bilateral blur smooths the fixed dither pattern.
    const float noise = Hash12(float2(pixel));

    // Orthonormal tangent basis around the surface normal.
    const float3 helper = abs(N.y) < 0.95f ? float3(0.0f, 1.0f, 0.0f)
                                           : float3(1.0f, 0.0f, 0.0f);
    const float3 T = normalize(cross(helper, N));
    const float3 B = normalize(cross(N, T));

    float occlusion = 0.0f;
    const uint directions = 8u;
    const uint steps = 4u;
    [unroll]
    for (uint d = 0u; d < directions; ++d)
    {
        const float angle = (d + noise) * (6.2831853f / directions);
        const float2 dir = float2(cos(angle), sin(angle));
        [unroll]
        for (uint s = 1u; s <= steps; ++s)
        {
            const float t = (float)s / (float)steps;
            const float cosTheta = sqrt(max(1.0f - t * t, 0.0f));
            const float3 sampleDir = normalize(
                T * (dir.x * t) + B * (dir.y * t) + N * cosTheta);
            const float3 samplePos = worldPos + sampleDir * radius;
            const float4 clip = mul(float4(samplePos, 1.0f), g_ViewProjection);
            if (clip.w <= 1e-5f)
            {
                continue;
            }
            const float2 sampleUV = NdcToUV(clip.xy / clip.w);
            if (sampleUV.x <= 0.0f || sampleUV.x >= 1.0f ||
                sampleUV.y <= 0.0f || sampleUV.y >= 1.0f)
            {
                continue;
            }
            const int2 samplePixel = clamp(
                int2(sampleUV * viewport), int2(0, 0), int2(viewport) - int2(1, 1));
            const float sceneDepth = g_Depth.Load(int3(samplePixel, 0)).r;
            if (sceneDepth >= 0.999999f)
            {
                continue;
            }
            const float2 sampleNdc = PixelToNdc(samplePixel, viewport);
            const float3 scenePos = ReconstructWorldPosition(sampleNdc, sceneDepth);
            const float delta = ViewDepth(samplePos) - ViewDepth(scenePos);
            const float rangeFalloff = 1.0f - smoothstep(0.0f, radius * 2.0f,
                length(scenePos - worldPos));
            occlusion += smoothstep(bias, bias + radius * 0.25f, delta) * rangeFalloff;
        }
    }

    const float ao = saturate(1.0f - (occlusion / (float)(directions * steps)) * strength);
    return float4(ao, ao, ao, 1.0f);
}

float4 SSAOBlurPS(FullscreenVSOut input) : SV_TARGET0
{
    const float2 viewport = max(g_PostParams0.xy, float2(1.0f, 1.0f));
    const int2 pixel = int2(input.Position.xy);
    const float centerDepth = g_Depth.Load(int3(pixel, 0)).r;
    float sum = 0.0f;
    float weightSum = 0.0f;
    [unroll]
    for (int y = -1; y <= 1; ++y)
    {
        [unroll]
        for (int x = -1; x <= 1; ++x)
        {
            const int2 p = clamp(
                pixel + int2(x, y), int2(0, 0), int2(viewport) - int2(1, 1));
            const float d = g_Depth.Load(int3(p, 0)).r;
            const float w = exp(-abs(d - centerDepth) * 200.0f) *
                            ((x == 0 && y == 0) ? 2.0f : 1.0f);
            sum += g_SSAOInput.Load(int3(p, 0)).r * w;
            weightSum += w;
        }
    }
    const float ao = sum / max(weightSum, 1e-5f);
    return float4(ao, ao, ao, 1.0f);
}
