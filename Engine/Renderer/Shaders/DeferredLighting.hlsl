// Stage 7 deferred lighting pass. Includes PBR.hlsl so the exact same BRDF,
// IBL, CSM / point light shadow and contact shadow math is shared between the
// forward and deferred paths.
#define AETHER_DEFERRED_LIGHTING_PS
#include "PBR.hlsl"

// Must match PostConstants in ModernPipeline.h (464 bytes) exactly:
// four row-major matrices, camera position, then twelve parameter vectors.
cbuffer PostConstants : register(b3)
{
    row_major float4x4 g_InvViewProjection;
    row_major float4x4 g_PrevViewProjection;
    row_major float4x4 g_PostViewProjection; // slot filler (PBR.hlsl owns g_ViewProjection)
    row_major float4x4 g_PostView;           // slot filler
    float4 g_PostCameraPosition;             // slot filler (PBR.hlsl owns g_CameraPosition)
    float4 g_PostParams0; // x=width, y=height, z=1/width, w=1/height
    float4 g_PostParams1; // x=exposure, y=bloomIntensity, z=bloomThreshold, w=bloomScale
    float4 g_PostParams2; // x=toneMapMode, y=colorGradeEnabled, z=contrast, w=saturation
    float4 g_PostParams3; // x=temperature, y=tint, z=vignette, w=gamma
    float4 g_PostParams4; // x=taaEnabled, y=jitterX, z=jitterY, w=taaBlend
    float4 g_PostParams5; // x=ssaoEnabled, y=ssaoRadius, z=ssaoStrength, w=ssaoBias
    float4 g_PostParams6; // x=frameIndex, y=highlightWarmth, z=shadowCoolness, w=filmicContrast
    float4 g_PostParams7; // rgb = clear color
    float4 g_PostParams8;
    float4 g_PostParams9;
    float4 g_PostParams10;
    float4 g_PostParams11; // w = ambient fill strength
};

#include "PostCommon.hlsl"

Texture2D g_GBufferAlbedoMetallic : register(t8);
Texture2D g_GBufferNormalRoughness : register(t9);
Texture2D g_GBufferEmissiveAO : register(t10);
Texture2D g_Depth : register(t11);
Texture2D g_SSAO : register(t12);

float4 DeferredLightingPS(FullscreenVSOut input) : SV_TARGET0
{
    const float2 viewport = max(g_PostParams0.xy, float2(1.0f, 1.0f));
    const int2 pixel = int2(input.Position.xy);
    const float2 ndc = PixelToNdc(input.Position.xy, viewport);
    const float depth = g_Depth.Load(int3(pixel, 0)).r;

    // Background pixels show the skybox (when IBL is active) or the clear color.
    if (depth >= 0.999999f)
    {
        if (g_IBLParams.x > 0.001f)
        {
            const float3 farWorld = ReconstructWorldPosition(ndc, 0.999f);
            const float3 dir = normalize(farWorld - g_CameraPosition.xyz);
            return float4(g_PrefilteredMap.SampleLevel(g_CubeSampler, dir, 0.0f).rgb *
                          g_IBLParams.x, 1.0f);
        }
        return float4(g_PostParams7.rgb, 1.0f);
    }

    const float3 worldPos = ReconstructWorldPosition(ndc, depth);
    const float4 albedoMetallic = g_GBufferAlbedoMetallic.Load(int3(pixel, 0));
    const float4 normalRoughness = g_GBufferNormalRoughness.Load(int3(pixel, 0));
    const float4 emissiveAO = g_GBufferEmissiveAO.Load(int3(pixel, 0));

    const float3 N = normalize(normalRoughness.xyz);
    const float3 V = normalize(g_CameraPosition.xyz - worldPos);
    const float3 albedo = albedoMetallic.rgb;
    const float metallic = saturate(albedoMetallic.a);
    const float roughness = clamp(normalRoughness.a, 0.045f, 1.0f);
    const float ao = saturate(emissiveAO.a);
    const float3 F0 = lerp(float3(0.04f, 0.04f, 0.04f), albedo, metallic);

    const float3 dirL = normalize(-g_LightDirection.xyz);
    const float viewDepth = dot(
        worldPos - g_CameraPosition.xyz, normalize(g_CameraForward.xyz));

    // Reconstruct a geometric normal from neighbouring depth samples so the
    // shadow normal offset follows the flat wall/column geometry rather than
    // the normal-mapped brick and stone relief.
    const int2 maxPixel = int2(viewport) - int2(1, 1);
    const int2 rightPixel = min(pixel + int2(1, 0), maxPixel);
    const int2 upPixel = min(pixel + int2(0, 1), maxPixel);
    const float depthRight = g_Depth.Load(int3(rightPixel, 0)).r;
    const float depthUp = g_Depth.Load(int3(upPixel, 0)).r;
    float3 geomN = N;
    if (depthRight < 0.999999f && depthUp < 0.999999f)
    {
        const float3 worldRight = ReconstructWorldPosition(
            PixelToNdc(rightPixel, viewport), depthRight);
        const float3 worldUp = ReconstructWorldPosition(
            PixelToNdc(upPixel, viewport), depthUp);
        const float3 faceN = cross(worldRight - worldPos, worldUp - worldPos);
        const float faceLen = length(faceN);
        if (faceLen > 1e-6f)
        {
            geomN = faceN / faceLen;
            if (dot(geomN, N) < 0.0f)
            {
                geomN = -geomN;
            }
        }
    }

    const float directionalShadow =
        ComputeDirectionalShadow(worldPos, geomN, dirL, viewDepth);
    const float contactShadow =
        ComputeContactShadow(input.Position.xy, N, dirL);
    float3 direct = EvaluateLight(
        N, V, dirL, g_LightColor.rgb, albedo, metallic, roughness, F0)
        * directionalShadow * contactShadow;

    const uint localCount = min((uint)max(g_LightCounts.x, 0.0f), MAX_LIGHTS);
    for (uint i = 0; i < localCount; ++i)
    {
        const LightData light = g_Lights[i];
        const uint type = (uint)(light.PositionAndType.w + 0.5f);
        float3 L = float3(0.0f, 0.0f, 1.0f);
        float attenuation = 1.0f;

        if (type == 1u || type == 2u)
        {
            const float3 toLight = light.PositionAndType.xyz - worldPos;
            const float dist = length(toLight);
            if (light.Params.x > 0.0f && dist >= light.Params.x)
            {
                continue;
            }
            L = toLight / max(dist, 1e-4f);
            attenuation = DistanceAttenuation(dist, light.Params.x);
            if (type == 2u)
            {
                const float spotFactor = smoothstep(
                    light.Params.z, light.Params.y,
                    dot(-L, normalize(light.Direction.xyz)));
                if (spotFactor <= 0.0f)
                {
                    continue;
                }
                attenuation *= spotFactor;
            }
        }
        else
        {
            L = normalize(-light.Direction.xyz);
        }

        float pointShadow = 1.0f;
        if (type == 1u && g_PointShadowParams.w > 0.0f)
        {
            const uint shadowSlot = FindPointShadowSlot(i);
            if (shadowSlot < (uint)max(g_PointShadowParams.x, 0.0f))
            {
                pointShadow = ComputePointShadow(
                    shadowSlot, worldPos, N, light.PositionAndType.xyz);
            }
        }

        const float3 radiance = light.ColorAndIntensity.rgb *
                                light.ColorAndIntensity.w * attenuation;
        direct += EvaluateLight(
            N, V, L, radiance, albedo, metallic, roughness, F0) * pointShadow;
    }

    const float ssao = g_PostParams5.x > 0.5f
        ? g_SSAO.Load(int3(pixel, 0)).r : 1.0f;
    const float ambientOcclusion = ao * ssao;

    const float iblIntensity = g_IBLParams.x;
    float3 ambient;
    if (iblIntensity > 0.001f)
    {
        const float NdotV = max(dot(N, V), 0.0f);
        const float3 irradiance =
            g_IrradianceMap.SampleLevel(g_CubeSampler, N, 0.0f).rgb;
        const float3 R = reflect(-V, N);
        const float lod = g_IBLParams.y * roughness;
        const float3 prefiltered =
            g_PrefilteredMap.SampleLevel(g_CubeSampler, R, lod).rgb;
        const float3 diffuseIBL = irradiance * albedo * (1.0f - metallic);
        const float3 specularIBL =
            prefiltered * EnvBRDF(F0, roughness, NdotV, g_IBLParams.z);
        ambient = (diffuseIBL + specularIBL) * ambientOcclusion * iblIntensity;
        // Opt-in uniform bounce fill for shaded vertical surfaces that face
        // away from the sky hemisphere; gated by 0 by default.
        ambient += g_AmbientLight.rgb * albedo * ambientOcclusion *
                   (1.0f - metallic) * max(g_PostParams11.w, 0.0f);
    }
    else
    {
        ambient = g_AmbientLight.rgb * albedo * ambientOcclusion * (1.0f - metallic);
    }

    return float4(direct + ambient + emissiveAO.rgb, 1.0f);
}
