// Stage 7 final post-processing: bloom composite, exposure, tone mapping
// (Reinhard / ACES) and color grading (white balance, contrast, saturation,
// vignette, gamma). Output is display-ready [0, 1] for the UNORM back buffer.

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
    float4 g_PostParams8;  // x=motionBlurEnabled, y=strength, z=maxVelocity, w=dofStrength
    float4 g_PostParams9;  // x=dofEnabled, y=focusDistance, z=focusRange, w=maxBlurRadius
    float4 g_PostParams10; // x=sunShaftsEnabled, y=strength, z=density, w=decay
    float4 g_PostParams11; // x=sunUV.x, y=sunUV.y, z=sunVisibility, w=ambientFillStrength
    float4 g_PostParams12; // x=bloomFallbackWhiteVeilEnabled (M6-02)
};

#include "PostCommon.hlsl"

Texture2D g_Input : register(t0);
Texture2D g_Bloom : register(t1);
SamplerState g_LinearClamp : register(s0);

float4 PostFinalPS(FullscreenVSOut input) : SV_TARGET0
{
    // M6-02: TAAResolve already composites bloom when TAA is active; PostFinal
    // binds a white fallback for g_Bloom in that path. Multiplying it by
    // BloomIntensity added a uniform white veil (hidden grey haze) on top of
    // the graded image.
    const float bloomWeight =
        (g_PostParams4.x > 0.5f && g_PostParams12.x < 0.5f)
        ? 0.0f : max(g_PostParams1.y, 0.0f);
    float3 hdr = g_Input.SampleLevel(g_LinearClamp, input.UV, 0.0f).rgb;
    hdr += g_Bloom.SampleLevel(g_LinearClamp, input.UV, 0.0f).rgb * bloomWeight;
    hdr *= max(g_PostParams1.x, 0.0f);

    // g_PostParams2.x: 0 = passthrough, 1 = Reinhard, 2 = ACES
    float3 color = hdr;
    if (g_PostParams2.x > 1.5f)
    {
        color = ToneMapACES(hdr);
    }
    else if (g_PostParams2.x > 0.5f)
    {
        color = ToneMapReinhard(hdr);
    }

    if (g_PostParams2.y > 0.5f)
    {
        color = ApplyColorGrading(
            color, g_PostParams2.z, g_PostParams2.w,
            g_PostParams3.x, g_PostParams3.y, g_PostParams3.z,
            g_PostParams3.w, input.UV,
            g_PostParams6.y, g_PostParams6.z, g_PostParams6.w);
    }
    return float4(saturate(color), 1.0f);
}
