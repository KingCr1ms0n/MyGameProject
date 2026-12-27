// Stage 7 bloom: bright-pass extraction + separable Gaussian blur.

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

Texture2D g_Input : register(t0);
SamplerState g_LinearClamp : register(s0);

float4 BloomBrightPS(FullscreenVSOut input) : SV_TARGET0
{
    const float3 hdr = g_Input.SampleLevel(g_LinearClamp, input.UV, 0.0f).rgb;
    const float luma = Luminance(hdr);
    const float threshold = max(g_PostParams1.z, 0.0f);
    const float soft = max(luma - threshold, 0.0f);
    const float weight = soft / max(luma, 1e-4f);
    return float4(hdr * weight, 1.0f);
}

static const float kGaussianWeights[5] = {
    0.227027f, 0.1945946f, 0.1216216f, 0.054054f, 0.016216f
};

float4 BloomBlurHPS(FullscreenVSOut input) : SV_TARGET0
{
    const float texel = g_PostParams0.z / max(g_PostParams1.w, 0.25f);
    float3 color = g_Input.SampleLevel(g_LinearClamp, input.UV, 0.0f).rgb * kGaussianWeights[0];
    [unroll]
    for (int i = 1; i < 5; ++i)
    {
        const float offset = texel * (float)i;
        color += g_Input.SampleLevel(g_LinearClamp, input.UV + float2(offset, 0.0f), 0.0f).rgb * kGaussianWeights[i];
        color += g_Input.SampleLevel(g_LinearClamp, input.UV - float2(offset, 0.0f), 0.0f).rgb * kGaussianWeights[i];
    }
    return float4(color, 1.0f);
}

float4 BloomBlurVPS(FullscreenVSOut input) : SV_TARGET0
{
    const float texel = g_PostParams0.w / max(g_PostParams1.w, 0.25f);
    float3 color = g_Input.SampleLevel(g_LinearClamp, input.UV, 0.0f).rgb * kGaussianWeights[0];
    [unroll]
    for (int i = 1; i < 5; ++i)
    {
        const float offset = texel * (float)i;
        color += g_Input.SampleLevel(g_LinearClamp, input.UV + float2(0.0f, offset), 0.0f).rgb * kGaussianWeights[i];
        color += g_Input.SampleLevel(g_LinearClamp, input.UV - float2(0.0f, offset), 0.0f).rgb * kGaussianWeights[i];
    }
    return float4(color, 1.0f);
}
