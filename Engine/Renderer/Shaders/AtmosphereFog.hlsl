// Stage 11 cinematic atmosphere: physically inspired single-scattering sky
// (Rayleigh + Mie optical depth with Chapman air-mass approximation), aerial
// perspective and exponential height-based volumetric fog with Henyey-Greenstein
// forward scattering. Operates on linear HDR radiance and scene depth.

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
};

cbuffer AtmosphereConstants : register(b1)
{
    // x = height fog density (1/m), y = height falloff (1/m),
    // z = fog base height (m), w = Mie anisotropy g
    float4 g_FogParams0;
    // x = Rayleigh scale, y = Mie scale, z = fog max distance (m),
    // w = atmosphere enabled (0/1)
    float4 g_FogParams1;
    // x = volumetric fog enabled (0/1), y = raymarch step count,
    // z = aerial perspective strength, w = sky intensity scale
    float4 g_FogParams2;
    // rgb = sun color (linear), w = sun radiance intensity
    float4 g_SunColorIntensity;
    // xyz = normalized direction from surface toward the sun
    float4 g_SunDirection;
    // Cascade shadow maps for volumetric light-shaft occlusion.
    row_major float4x4 g_CascadeViewProjections[4];
    float4 g_CascadeSplits; // view-space split distances per cascade
    float4 g_CascadeTexelInfo[4]; // x = worldPerTexel, y = depthRange, z = 1/resolution
    float4 g_ShaftParams; // x = enabled, y = shadowStrength, z = boost, w = cascadeCount
    float4 g_FogParams3; // x = fogStart, y = inScatterScale, zw = reserved
    float4 g_FogColor;   // rgb = linear in-scatter tint
};

#include "PostCommon.hlsl"

Texture2D g_Input : register(t0);
Texture2D g_Depth : register(t1);
Texture2DArray g_CascadeShadowMaps : register(t2);
SamplerState g_LinearClamp : register(s0);
SamplerComparisonState g_ShadowComparisonSampler : register(s1);

static const float PI = 3.14159265359f;
static const float RAYLEIGH_H = 8.0f;   // km
static const float MIE_H = 1.2f;        // km
// Rayleigh coefficients follow the visible-spectrum 1/lambda^4 ratios while
// keeping blue as the reference channel so daytime sky stays natural blue
// rather than a desaturated slate grey.
static const float3 BETA_R = float3(0.0058f, 0.0120f, 0.0331f); // 1/km
static const float BETA_M = 0.021f;     // 1/km

// Chapman-style air mass for a viewing/elevation sine mu in [0, 1].
// The horizon term is bounded so low-elevation rays do not diverge to a
// washed-out white band at midday.
float AirMass(float mu)
{
    const float m = saturate(mu);
    return 1.0f / (m + 0.35f * exp(-11.0f * m) + 0.002f);
}

float HenyeyGreenstein(float cosTheta, float g)
{
    const float g2 = g * g;
    const float denom = max(1.0f + g2 - 2.0f * g * cosTheta, 1e-3f);
    return (1.0f - g2) / (4.0f * PI * denom * sqrt(denom));
}

// Single-scattering sky radiance along dir, with sunDir pointing toward the sun.
float3 ComputeSkyRadiance(float3 dir, float3 sunDir, float3 extinctionR,
                          float extinctionM, float sunIntensity, float3 sunColor,
                          float anisotropy, float skyScale)
{
    const float cosTheta = dot(dir, sunDir);
    const float muView = saturate(dir.y);
    const float muSun = saturate(sunDir.y);

    const float airMassView = AirMass(muView);
    const float airMassSun = min(AirMass(muSun), 38.0f);

    const float3 tauView = (extinctionR + extinctionM * 1.1f) * airMassView;
    const float3 tauSun = (extinctionR + extinctionM * 1.1f) * airMassSun;
    const float3 transSun = exp(-tauSun);
    const float3 scatterWeight = 1.0f - exp(-tauView);

    const float phaseR = 3.0f / (16.0f * PI) * (1.0f + cosTheta * cosTheta);
    const float phaseM = HenyeyGreenstein(cosTheta, anisotropy);
    const float3 scatterColor =
        (extinctionR * phaseR + extinctionM * phaseM) /
        max(extinctionR.b + extinctionM, 1e-4f);

    float3 sky = sunColor * sunIntensity * scatterColor * transSun *
                 scatterWeight * 3.0f * PI * skyScale;
    // Warm, broad Mie horizon glow on the sun-facing side plus a deeper zenith.
    const float horizon = pow(1.0f - muView, 4.0f);
    const float sunSide = pow(saturate(cosTheta * 0.5f + 0.5f), 2.0f);
    sky += sunColor * transSun * horizon * sunSide *
           sunIntensity * 0.075f * skyScale;
    sky *= lerp(1.05f, 0.68f, muView);

    // Ground-facing rays pick up a subtle warm horizon glow instead of going black.
    const float belowHorizon = saturate(-dir.y * 4.0f);
    sky = lerp(sky, sky * 0.35f + sunColor * transSun * 0.02f * sunIntensity,
               belowHorizon);

    // Solar disc (HDR so bloom picks up a soft halo).
    const float sunDisc = smoothstep(0.99935f, 0.99978f, cosTheta);
    sky += sunColor * transSun * sunDisc * sunIntensity * 5.0f * skyScale;
    return max(sky, 0.0f);
}

// Sun visibility at a world-space fog sample, queried from the Cascade Shadow
// Map array. Unlike screen-space god rays, this modulates in-scattering along
// the view ray so architecture and trees carve real 3D volumetric light shafts.
float SampleCSMSunVisibility(float3 worldPos, float viewDepth, float3 sunDir)
{
    if (g_ShaftParams.x < 0.5f || g_ShaftParams.y <= 0.0f)
    {
        return 1.0f;
    }
    const uint cascadeCount = (uint)clamp(g_ShaftParams.w, 0.0f, 4.0f);
    if (cascadeCount == 0u || viewDepth > g_CascadeSplits[cascadeCount - 1u])
    {
        return 1.0f;
    }

    uint cascade = 0u;
    [unroll]
    for (uint c = 0u; c < 4u; ++c)
    {
        if (c < cascadeCount && viewDepth <= g_CascadeSplits[c])
        {
            cascade = c;
        }
    }
    const float4 info = g_CascadeTexelInfo[cascade];
    const float worldPerTexel = max(info.x, 1e-4f);
    const float depthRange = max(info.y, 1e-3f);
    const float3 biased = worldPos + sunDir * (worldPerTexel * 2.0f);
    const float4 clip = mul(float4(biased, 1.0f), g_CascadeViewProjections[cascade]);
    const float3 ndc = clip.xyz / max(clip.w, 1e-5f);
    const float2 uv = float2(ndc.x * 0.5f + 0.5f, 0.5f - ndc.y * 0.5f);
    if (uv.x <= 0.0f || uv.x >= 1.0f || uv.y <= 0.0f || uv.y >= 1.0f ||
        ndc.z <= 0.0f || ndc.z >= 1.0f)
    {
        return 1.0f;
    }

    const float bias = max(worldPerTexel * 2.0f / depthRange, 0.0004f);
    const float compareDepth = ndc.z - bias;
    const float d = info.z * 1.25f;
    float visibility = 0.0f;
    visibility += g_CascadeShadowMaps.SampleCmpLevelZero(
        g_ShadowComparisonSampler, float3(uv, (float)cascade), compareDepth);
    visibility += g_CascadeShadowMaps.SampleCmpLevelZero(
        g_ShadowComparisonSampler, float3(uv + float2(d, d), (float)cascade), compareDepth);
    visibility += g_CascadeShadowMaps.SampleCmpLevelZero(
        g_ShadowComparisonSampler, float3(uv + float2(-d, d), (float)cascade), compareDepth);
    visibility += g_CascadeShadowMaps.SampleCmpLevelZero(
        g_ShadowComparisonSampler, float3(uv + float2(d, -d), (float)cascade), compareDepth);
    visibility += g_CascadeShadowMaps.SampleCmpLevelZero(
        g_ShadowComparisonSampler, float3(uv + float2(-d, -d), (float)cascade), compareDepth);
    return lerp(1.0f, visibility * 0.2f, clamp(g_ShaftParams.y, 0.0f, 1.0f));
}

float4 AtmosphereFogPS(FullscreenVSOut input) : SV_TARGET0
{
    const float3 hdr = g_Input.SampleLevel(g_LinearClamp, input.UV, 0.0f).rgb;
    const float depth = g_Depth.SampleLevel(g_LinearClamp, input.UV, 0.0f).r;
    const float2 ndc = PixelToNdc(input.UV * g_PostParams0.xy, g_PostParams0.xy);

    const float3 cameraPos = g_CameraPosition.xyz;
    float3 rayDir = normalize(
        ReconstructWorldPosition(ndc, 1.0f) - cameraPos);
    // Row-major LookAtLH view matrix: the world-space forward vector is its
    // third column (m02, m12, m22).
    const float3 cameraForward = normalize(
        float3(g_View[0][2], g_View[1][2], g_View[2][2]));
    const float shaftBoost =
        g_ShaftParams.x > 0.5f ? max(g_ShaftParams.z, 0.0f) : 1.0f;

    const float atmosphereEnabled = g_FogParams1.w;
    const float volumetricEnabled = g_FogParams2.x;
    const float3 sunDir = normalize(g_SunDirection.xyz);
    const float sunIntensity = g_SunColorIntensity.w;
    const float3 sunColor = g_SunColorIntensity.rgb;
    const float anisotropy = clamp(g_FogParams0.w, 0.0f, 0.95f);
    const float3 extinctionR = BETA_R * RAYLEIGH_H * max(g_FogParams1.x, 0.0f);
    const float extinctionM = BETA_M * MIE_H * max(g_FogParams1.y, 0.0f);
    const float skyScale = g_FogParams2.w;

    const float3 skyRadiance = ComputeSkyRadiance(
        rayDir, sunDir, extinctionR, extinctionM, sunIntensity, sunColor,
        anisotropy, skyScale);

    // Sky pixels (no geometry) are replaced by the physical atmosphere.
    if (depth >= 0.9999f)
    {
        return float4(atmosphereEnabled > 0.5f ? skyRadiance : hdr, 1.0f);
    }

    if (atmosphereEnabled < 0.5f && volumetricEnabled < 0.5f)
    {
        return float4(hdr, 1.0f);
    }

    const float3 worldPos = ReconstructWorldPosition(ndc, depth);
    const float sceneDist = length(worldPos - cameraPos);
    const float fogDensity = max(g_FogParams0.x, 0.0f);
    const float fogStart = max(g_FogParams3.x, 0.0f);
    const float inScatterScale = max(g_FogParams3.y, 0.0f);
    const float3 fogTint = max(g_FogColor.rgb, float3(0.0f, 0.0f, 0.0f));
    const float heightFalloff = max(g_FogParams0.y, 0.0f);
    const float fogBase = g_FogParams0.z;
    const float maxDist = max(g_FogParams1.z, 1.0f);
    const float sceneT = min(sceneDist, maxDist);
    const float fogSegmentStart = min(fogStart, sceneT);
    const float fogSegmentLen = max(sceneT - fogSegmentStart, 0.0f);
    const float cosTheta = dot(rayDir, sunDir);
    const float phaseM = HenyeyGreenstein(cosTheta, anisotropy);
    const float phaseR = 3.0f / (16.0f * PI) * (1.0f + cosTheta * cosTheta);
    const float3 sunTrans = exp(-(extinctionR + extinctionM * 1.1f) *
                                min(AirMass(saturate(sunDir.y)), 38.0f));
    const float3 sunScatter = sunColor * sunIntensity * sunTrans *
                              (phaseR * 0.65f + phaseM * 4.0f * PI * 0.10f);

    float3 transmittance = float3(1.0f, 1.0f, 1.0f);
    float3 inScatter = float3(0.0f, 0.0f, 0.0f);

    if (volumetricEnabled > 0.5f && fogDensity > 0.0f && fogSegmentLen > 0.01f)
    {
        const uint steps = clamp((uint)g_FogParams2.y, 4u, 48u);
        const float stepLen = fogSegmentLen / (float)steps;
        // Per-pixel dither breaks up banding; TAA resolves it temporally.
        const float dither = frac(sin(dot(input.Position.xy,
            float2(12.9898f, 78.233f)) + g_PostParams6.x * 0.618f) * 43758.5453f);

        for (uint i = 0u; i < steps; ++i)
        {
            const float t = fogSegmentStart + ((float)i + dither) * stepLen;
            const float3 samplePos = cameraPos + rayDir * t;
            const float h = max(samplePos.y - fogBase, 0.0f);
            const float density = fogDensity * exp(-h * heightFalloff);
            const float stepOpticalDepth = density * stepLen;
            const float stepTrans = exp(-stepOpticalDepth);

            // Height-dependent solar extinction tints low fog golden at dusk.
            const float heightSunFactor = exp(-h * 0.0005f);
            float sunVisibility = 1.0f;
            if (g_ShaftParams.x > 0.5f)
            {
                const float viewDepthSample = t * dot(rayDir, cameraForward);
                sunVisibility = SampleCSMSunVisibility(
                    samplePos, viewDepthSample, sunDir);
            }
            const float3 localSun = sunScatter * exp(
                -(extinctionR + extinctionM) * (1.0f - heightSunFactor) * 2.5f) *
                lerp(0.12f, 1.0f, sunVisibility) * shaftBoost;
            const float3 ambientScatter =
                skyRadiance * (0.035f + 0.025f * saturate(samplePos.y * 0.005f));

            // Energy-conserving integration: T * L * (1 - exp(-sigma_t * ds)).
            inScatter += transmittance *
                         (localSun + ambientScatter) * fogTint * inScatterScale *
                         (1.0f - stepTrans);
            transmittance *= stepTrans;
        }
    }
    else if (fogDensity > 0.0f && fogSegmentLen > 0.01f)
    {
        // Cheap analytic height fog fallback.
        const float heightTerm = exp(-max(cameraPos.y - fogBase, 0.0f) *
                                     heightFalloff * 0.5f);
        const float opticalDepth = fogDensity * heightTerm * fogSegmentLen;
        transmittance = float3(exp(-opticalDepth), exp(-opticalDepth), exp(-opticalDepth));
        inScatter = (sunScatter * 0.12f + skyRadiance * 0.04f) *
                    fogTint * inScatterScale * (1.0f - transmittance);
    }

    // Aerial perspective blends distant geometry toward the sky color.
    if (atmosphereEnabled > 0.5f)
    {
        const float aerial = saturate(1.0f - exp(-max(sceneDist - fogStart, 0.0f) * 0.0018f)) *
                             max(g_FogParams2.z, 0.0f);
        inScatter += skyRadiance * aerial * 0.12f * fogTint * inScatterScale;
        transmittance *= (1.0f - aerial * 0.14f);
    }

    return float4(max(hdr * transmittance + inScatter, 0.0f), 1.0f);
}
