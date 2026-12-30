// Stage 7 shared post-processing declarations and helpers.
// Each shader declares `cbuffer PostConstants` at its own register before
// including this file:
//   g_InvViewProjection : inverse of the current (jittered) ViewProjection
//   g_PrevViewProjection: previous frame's ViewProjection for TAA reprojection
//   g_ViewProjection    : current (jittered) ViewProjection
//   g_View              : current view matrix
//   g_CameraPosition    : camera world position
//   g_PostParams0 : x=width, y=height, z=1/width, w=1/height
//   g_PostParams1 : x=exposure, y=bloomIntensity, z=bloomThreshold, w=bloomScale
//   g_PostParams2 : x=toneMapMode (0=none,1=Reinhard,2=ACES), y=colorGradeEnabled,
//                   z=contrast, w=saturation
//   g_PostParams3 : x=temperature, y=tint, z=vignette, w=gamma
//   g_PostParams4 : x=taaEnabled, y=jitterX, z=jitterY, w=taaBlend
//   g_PostParams5 : x=ssaoEnabled, y=ssaoRadius, z=ssaoStrength, w=ssaoBias
//   g_PostParams6 : x=frameIndex, y=highlightWarmth, z=shadowCoolness, w=filmicContrast
//   g_PostParams7 : rgb=clearColor
//   g_PostParams8 : x=motionBlurEnabled, y=strength, z=maxVelocity, w=dofStrength
//   g_PostParams9 : x=dofEnabled, y=focusDistance, z=focusRange, w=maxBlurRadius
//   g_PostParams10: x=sunShaftsEnabled, y=strength, z=density, w=decay
//   g_PostParams11: x=sunUV.x, y=sunUV.y, z=sunVisibility, w=unused
//   g_PostParams12: x=bloomFallbackWhiteVeilEnabled, yzw=reserved

struct FullscreenVSOut
{
    float4 Position : SV_POSITION;
    float2 UV       : TEXCOORD;
};

// Reconstructs a world-space position from screen depth using the current
// jittered inverse ViewProjection (row-vector convention: v' = v * M).
float3 ReconstructWorldPosition(float2 ndcXY, float depth)
{
    const float4 H = mul(float4(ndcXY, depth, 1.0f), g_InvViewProjection);
    return H.xyz / max(H.w, 1e-5f);
}

float2 PixelToNdc(float2 pixel, float2 viewport)
{
    const float2 uv = (pixel + 0.5f) / max(viewport, float2(1.0f, 1.0f));
    return float2(uv.x * 2.0f - 1.0f, 1.0f - uv.y * 2.0f);
}

float2 NdcToUV(float2 ndc)
{
    return float2(ndc.x * 0.5f + 0.5f, 0.5f - ndc.y * 0.5f);
}

float Luminance(float3 color)
{
    return dot(color, float3(0.2126f, 0.7152f, 0.0722f));
}

// ACES filmic tone mapping (Narkowicz fit), operating on linear HDR radiance.
float3 ToneMapACES(float3 x)
{
    const float a = 2.51f;
    const float b = 0.03f;
    const float c = 2.43f;
    const float d = 0.59f;
    const float e = 0.14f;
    return saturate((x * (a * x + b)) / (x * (c * x + d) + e));
}

float3 ToneMapReinhard(float3 x)
{
    return saturate(x / (1.0f + x));
}

float3 ApplyColorGrading(float3 color, float contrast, float saturation,
                         float temperature, float tint, float vignette,
                         float gamma, float2 uv,
                         float highlightWarmth = 0.0f,
                         float shadowCoolness = 0.0f,
                         float filmicContrast = 0.0f)
{
    float3 graded = color;
    // White balance in linear space (warm = +R / -B).
    graded *= float3(1.0f + temperature * 0.25f,
                     1.0f + tint * 0.12f,
                     1.0f - temperature * 0.25f);
    graded = max(graded, 0.0f);
    // Stage 11 split toning: golden highlights against cool bluish shadows.
    if (abs(highlightWarmth) + abs(shadowCoolness) > 0.001f)
    {
        const float luma = Luminance(graded);
        const float highlightMask = smoothstep(0.25f, 0.85f, luma);
        const float shadowMask = 1.0f - smoothstep(0.05f, 0.55f, luma);
        graded *= float3(1.0f + highlightWarmth * 0.22f * highlightMask,
                         1.0f + highlightWarmth * 0.03f * highlightMask,
                         1.0f - highlightWarmth * 0.24f * highlightMask);
        graded *= float3(1.0f - shadowCoolness * 0.18f * shadowMask,
                         1.0f + shadowCoolness * 0.02f * shadowMask,
                         1.0f + shadowCoolness * 0.22f * shadowMask);
        graded = max(graded, 0.0f);
    }
    if (filmicContrast > 0.001f)
    {
        graded = lerp(graded, graded * graded * (3.0f - 2.0f * saturate(graded)),
                      saturate(filmicContrast) * 0.6f);
    }
    graded = (graded - 0.5f) * contrast + 0.5f;
    const float luma = Luminance(max(graded, 0.0f));
    graded = lerp(float3(luma, luma, luma), graded, saturation);
    graded = max(graded, 0.0f);
    if (vignette > 0.0f)
    {
        const float2 centered = uv * 2.0f - 1.0f;
        const float r2 = dot(centered, centered);
        graded *= saturate(1.0f - vignette * r2 * 0.5f);
    }
    if (gamma > 0.01f)
    {
        graded = pow(graded, 1.0f / gamma);
    }
    return saturate(graded);
}
