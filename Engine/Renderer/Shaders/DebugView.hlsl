// M6-01: render debug views. Reuses the Stage 7 GBuffer, HDR targets, SSAO
// and Stage 11 atmosphere/CSM resources without modifying the normal path.
//   mode 0 = normal (PostFinal equivalent)
//   mode 1 = albedo
//   mode 2 = world normal
//   mode 3 = roughness
//   mode 4 = metallic
//   mode 5 = ambient occlusion (GBuffer AO * SSAO)
//   mode 6 = shadow (CSM sun visibility)
//   mode 7 = depth (linearised, near white / far black)
//   mode 8 = HDR scene colour (pre-fog, pre-exposure, Reinhard preview)
//   mode 9 = tone mapping before / after split comparison
//   mode 10 = fog contribution only (post-fog minus pre-fog)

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
    float4 g_PostParams8;  // x=motionBlurEnabled, y=strength, z=maxVelocity, w=dofStrength
    float4 g_PostParams9;  // x=dofEnabled, y=focusDistance, z=focusRange, w=maxBlurRadius
    float4 g_PostParams10; // x=sunShaftsEnabled, y=strength, z=density, w=decay
    float4 g_PostParams11; // x=sunUV.x, y=sunUV.y, z=sunVisibility, w=ambientFillStrength
    float4 g_PostParams12; // x=bloomFallbackWhiteVeilEnabled (M6-02)
};

cbuffer DebugViewConstants : register(b1)
{
    float4 g_DebugParams0; // x=mode, y=nearZ, z=farZ, w=unused
    float4 g_DebugParams1; // x=atmosphereActive, y=ssaoActive, z=shadowActive, w=unused
};

cbuffer AtmosphereConstants : register(b2)
{
    float4 g_FogParams0;
    float4 g_FogParams1;
    float4 g_FogParams2;
    float4 g_SunColorIntensity;
    float4 g_SunDirection;
    row_major float4x4 g_CascadeViewProjections[4];
    float4 g_CascadeSplits;
    float4 g_CascadeTexelInfo[4];
    float4 g_ShaftParams;
    float4 g_FogParams3;
    float4 g_FogColor;
};

#include "PostCommon.hlsl"

Texture2D g_Input : register(t0);          // final HDR before PostFinal
Texture2D g_HDR : register(t1);            // DeferredLighting output (pre-fog)
Texture2D g_Atmosphere : register(t2);     // AtmosphereFog output (post-fog)
Texture2D g_GBuffer0 : register(t3);       // albedo.rgb, metallic
Texture2D g_GBuffer1 : register(t4);       // world normal.xyz, roughness
Texture2D g_GBuffer2 : register(t5);       // emissive.rgb, ao
Texture2D g_Depth : register(t6);
Texture2D g_SSAO : register(t7);
Texture2DArray g_CascadeShadowMaps : register(t8);
Texture2D g_Bloom : register(t9);
SamplerState g_LinearClamp : register(s0);
SamplerComparisonState g_ShadowComparisonSampler : register(s1);

float3 EncodeDisplay(float3 linearColor)
{
    const float gamma = max(g_PostParams3.w, 0.01f);
    return pow(saturate(linearColor), 1.0f / gamma);
}

// Matches AtmosphereFog.hlsl::SampleCSMSunVisibility for consistent shadow views.
float SampleCSMSunVisibility(float3 worldPos, float viewDepth, float3 sunDir)
{
    const uint cascadeCount = (uint)max(g_ShaftParams.w, 0.0f);
    if (cascadeCount == 0u || viewDepth > g_CascadeSplits[cascadeCount - 1u])
    {
        return 1.0f;
    }
    uint cascade = cascadeCount - 1u;
    [unroll]
    for (uint c = 0; c < 4u; ++c)
    {
        if (c < cascadeCount && viewDepth <= g_CascadeSplits[c])
        {
            cascade = c;
            break;
        }
    }
    const float4 info = g_CascadeTexelInfo[cascade];
    const float viewPerTexel = max(info.x, 1e-5f);
    const float3 biased = worldPos + sunDir * viewPerTexel * 1.5f;
    const float4 clip = mul(float4(biased, 1.0f), g_CascadeViewProjections[cascade]);
    const float3 ndc = clip.xyz / max(clip.w, 1e-5f);
    const float2 uv = float2(ndc.x * 0.5f + 0.5f, 0.5f - ndc.y * 0.5f);
    if (uv.x < 0.0f || uv.x > 1.0f || uv.y < 0.0f || uv.y > 1.0f ||
        ndc.z < 0.0f || ndc.z > 1.0f)
    {
        return 1.0f;
    }
    const float compareDepth = saturate(ndc.z - 0.0015f);
    const float texel = max(info.z, 0.0f);
    float visibility = g_CascadeShadowMaps.SampleCmpLevelZero(
        g_ShadowComparisonSampler, float3(uv, (float)cascade), compareDepth);
    visibility += g_CascadeShadowMaps.SampleCmpLevelZero(
        g_ShadowComparisonSampler, float3(uv + float2(texel, texel), (float)cascade), compareDepth);
    visibility += g_CascadeShadowMaps.SampleCmpLevelZero(
        g_ShadowComparisonSampler, float3(uv + float2(-texel, texel), (float)cascade), compareDepth);
    visibility += g_CascadeShadowMaps.SampleCmpLevelZero(
        g_ShadowComparisonSampler, float3(uv + float2(texel, -texel), (float)cascade), compareDepth);
    visibility += g_CascadeShadowMaps.SampleCmpLevelZero(
        g_ShadowComparisonSampler, float3(uv + float2(-texel, -texel), (float)cascade), compareDepth);
    return visibility * 0.2f;
}

// Exact PostFinalPS colour path, shared by mode 0 and the right half of mode 9.
float3 ApplyNormalPost(float3 hdr, float2 uv)
{
    const float bloomWeight =
        (g_PostParams4.x > 0.5f && g_PostParams12.x < 0.5f)
        ? 0.0f : max(g_PostParams1.y, 0.0f);
    float3 color = hdr + g_Bloom.SampleLevel(g_LinearClamp, uv, 0.0f).rgb *
                   bloomWeight;
    color *= max(g_PostParams1.x, 0.0f);
    if (g_PostParams2.x > 1.5f)
    {
        color = ToneMapACES(color);
    }
    else if (g_PostParams2.x > 0.5f)
    {
        color = ToneMapReinhard(color);
    }
    if (g_PostParams2.y > 0.5f)
    {
        color = ApplyColorGrading(
            color, g_PostParams2.z, g_PostParams2.w,
            g_PostParams3.x, g_PostParams3.y, g_PostParams3.z,
            g_PostParams3.w, uv,
            g_PostParams6.y, g_PostParams6.z, g_PostParams6.w);
    }
    return color;
}

float4 DebugViewPS(FullscreenVSOut input) : SV_TARGET0
{
    const uint mode = (uint)max(g_DebugParams0.x, 0.0f);
    const float2 uv = input.UV;
    const float4 g0 = g_GBuffer0.SampleLevel(g_LinearClamp, uv, 0.0f);
    const float4 g1 = g_GBuffer1.SampleLevel(g_LinearClamp, uv, 0.0f);
    const float4 g2 = g_GBuffer2.SampleLevel(g_LinearClamp, uv, 0.0f);
    const float depth = g_Depth.SampleLevel(g_LinearClamp, uv, 0.0f).r;
    const float3 hdr = g_Input.SampleLevel(g_LinearClamp, uv, 0.0f).rgb;
    const float3 preFog = g_HDR.SampleLevel(g_LinearClamp, uv, 0.0f).rgb;

    float3 display = 0.0f;
    if (mode == 0u) // Normal rendering
    {
        display = ApplyNormalPost(hdr, uv);
    }
    else if (mode == 1u) // Albedo
    {
        display = EncodeDisplay(g0.rgb);
    }
    else if (mode == 2u) // World Normal
    {
        display = depth >= 0.9999f ? float3(0.08f, 0.10f, 0.14f)
                                   : saturate(normalize(g1.xyz) * 0.5f + 0.5f);
    }
    else if (mode == 3u) // Roughness
    {
        const float v = depth >= 0.9999f ? 0.0f : saturate(g1.w);
        display = float3(v, v, v);
    }
    else if (mode == 4u) // Metallic
    {
        const float v = depth >= 0.9999f ? 0.0f : saturate(g0.w);
        display = float3(v, v, v);
    }
    else if (mode == 5u) // Ambient Occlusion (material AO * SSAO)
    {
        const float ao = depth >= 0.9999f ? 1.0f
            : saturate(g2.w) * (g_DebugParams1.y > 0.5f
                ? saturate(g_SSAO.SampleLevel(g_LinearClamp, uv, 0.0f).r)
                : 1.0f);
        display = float3(ao, ao, ao);
    }
    else if (mode == 6u) // Shadow (CSM sun visibility)
    {
        float shadow = 1.0f;
        if (g_DebugParams1.z > 0.5f && depth < 0.9999f)
        {
            const float2 ndc = PixelToNdc(uv * g_PostParams0.xy, g_PostParams0.xy);
            const float3 worldPos = ReconstructWorldPosition(ndc, depth);
            const float3 cameraForward = normalize(
                float3(g_View[0][2], g_View[1][2], g_View[2][2]));
            const float viewDepth = dot(worldPos - g_CameraPosition.xyz, cameraForward);
            shadow = SampleCSMSunVisibility(
                worldPos, viewDepth, normalize(g_SunDirection.xyz));
        }
        display = float3(shadow, shadow, shadow);
    }
    else if (mode == 7u) // Depth (linearised, near white / far black)
    {
        const float farZ = max(g_DebugParams0.z, 1.0f);
        const float nearZ = max(g_DebugParams0.y, 0.001f);
        float linearDepth = 0.0f;
        if (depth < 0.9999f)
        {
            const float2 ndc = PixelToNdc(uv * g_PostParams0.xy, g_PostParams0.xy);
            const float3 worldPos = ReconstructWorldPosition(ndc, depth);
            const float3 cameraForward = normalize(
                float3(g_View[0][2], g_View[1][2], g_View[2][2]));
            const float viewDepth = dot(worldPos - g_CameraPosition.xyz, cameraForward);
            linearDepth = saturate((viewDepth - nearZ) / max(farZ - nearZ, 1.0f));
        }
        const float v = 1.0f - linearDepth;
        display = float3(v, v, v);
    }
    else if (mode == 8u) // HDR Scene Colour (pre-exposure, Reinhard preview)
    {
        display = EncodeDisplay(ToneMapReinhard(max(preFog, 0.0f)));
    }
    else if (mode == 9u) // Tone Mapping before (left) / after (right)
    {
        const float exposure = max(g_PostParams1.x, 0.0f);
        if (uv.x < 0.5f)
        {
            display = EncodeDisplay(saturate(hdr * exposure));
        }
        else
        {
            display = ApplyNormalPost(hdr, uv);
        }
        if (abs(uv.x - 0.5f) * g_PostParams0.x < 1.5f)
        {
            display = float3(1.0f, 0.85f, 0.15f);
        }
    }
    else if (mode == 10u) // Fog coverage (distance vs fogStart/density)
    {
        const float farZ = max(g_DebugParams0.z, 1.0f);
        const float nearZ = max(g_DebugParams0.y, 0.001f);
        float viewDepth = farZ;
        if (depth < 0.9999f)
        {
            const float2 ndc = PixelToNdc(uv * g_PostParams0.xy, g_PostParams0.xy);
            const float3 worldPos = ReconstructWorldPosition(ndc, depth);
            const float3 cameraForward = normalize(
                float3(g_View[0][2], g_View[1][2], g_View[2][2]));
            viewDepth = dot(worldPos - g_CameraPosition.xyz, cameraForward);
        }
        const float fogStart = g_FogParams3.x;
        const float density = max(g_FogParams0.x, 0.0f);
        const float maxDistance = max(g_FogParams1.z, 1.0f);
        const float effective = min(viewDepth, maxDistance);
        const float optical = density * max(0.0f, effective - fogStart) * 6.0f;
        const float coverage = g_DebugParams1.x > 0.5f
            ? saturate(1.0f - exp(-optical)) : 0.0f;
        display = float3(coverage, coverage * 0.82f, coverage * 0.58f);
    }

    return float4(saturate(display), 1.0f);
}
