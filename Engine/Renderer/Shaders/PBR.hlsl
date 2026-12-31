// Stage 5 PBR material: Cook-Torrance GGX metallic-roughness workflow with
// directional / point / spot lights, tangent-space normal mapping, split-sum
// IBL (diffuse irradiance + GGX prefiltered specular + precomputed BRDF LUT),
// directional light shadow mapping, Cascade Shadow Maps, omnidirectional
// point light cube shadow maps with hardware PCF, and screen-space contact
// shadows from a depth-only prepass.
// Uses row-major matrices and row vectors to match Aether::Math::Matrix4x4.

static const float PI = 3.14159265359f;
static const uint MAX_LIGHTS = 8;
static const uint MAX_CASCADES = 4;
static const uint MAX_POINT_SHADOW_LIGHTS = 2;
static const uint CUBE_FACE_COUNT = 6;

struct LightData
{
    float4 PositionAndType;   // xyz = world position, w = LightType (0=dir, 1=point, 2=spot)
    float4 Direction;         // xyz = normalized travel direction (dir / spot)
    float4 ColorAndIntensity; // rgb = linear color, w = intensity
    float4 Params;            // x = range, y = cos(inner), z = cos(outer), w = unused
};

cbuffer FrameConstants : register(b0)
{
    row_major float4x4 g_ViewProjection;
    float4 g_LightDirection; // directional light travel direction (toward the scene)
    float4 g_CameraPosition;
    float4 g_LightColor;     // rgb radiance * intensity
    float4 g_AmbientLight;   // rgb diffuse ambient irradiance
    float4 g_LightCounts;    // x = local light count in g_Lights
    LightData g_Lights[MAX_LIGHTS];
    float4 g_IBLParams;      // x = IBL intensity (0 = legacy ambient), y = prefilter max mip,
                             // z = use BRDF LUT (1) vs analytic EnvBRDFApprox (0)
    row_major float4x4 g_ShadowViewProjection;
    float4 g_ShadowParams;   // x = normalized depth bias, y = world normal bias,
                             // z = shadow texel size (1 / resolution), w = PCF radius in texels
                             // (w <= 0 disables shadow lookup)
    row_major float4x4 g_CascadeViewProjections[MAX_CASCADES];
    float4 g_CascadeSplits;  // linear view-space split distances per cascade
    float4 g_CascadeParams;  // x = cascade count (0 = single shadow path),
                             // y = normalized depth bias, z = world normal bias,
                             // w = PCF radius in texels (w <= 0 disables CSM)
    float4 g_CameraForward;  // xyz = normalized camera forward
    float4 g_CascadeBlend;   // x = blend fraction (0 = hard switch),
                             // y/z/w = blend zone half-widths for splits 0/1/2
    float4 g_CascadeTexelInfo[MAX_CASCADES]; // x = world units per shadow texel,
                                             // y = orthographic depth range
    float4 g_CascadeBiasParams; // x = normal offset in texels,
                                // y = depth bias in texels,
                                // z = directional shadow strength,
                                // w = PCSS max penumbra radius in texels (0 = fixed 3x3 PCF)
    float4 g_PointShadowParams; // x = active shadow light count (0 = disabled),
                                // y = normalized depth bias, z = world normal bias,
                                // w = PCF step in UV space (PCFRadius / face resolution)
    float4 g_PointShadowLightIndices[MAX_POINT_SHADOW_LIGHTS]; // x = index into g_Lights
    float4 g_PointShadowFarPlanes[MAX_POINT_SHADOW_LIGHTS];    // x = perspective far plane
    row_major float4x4 g_PointShadowViewProjections[MAX_POINT_SHADOW_LIGHTS * CUBE_FACE_COUNT];
    row_major float4x4 g_ContactInvProjection;
    row_major float4x4 g_ContactProjection;
    row_major float4x4 g_ContactView;
    float4 g_ContactShadowParams;   // x = enabled (0/1), y = max ray distance,
                                    // z = depth bias, w = strength
    float4 g_ContactShadowViewport; // x = width, y = height, z = ray step count
};

cbuffer ObjectConstants : register(b1)
{
    row_major float4x4 g_Model;
    row_major float4x4 g_NormalMatrix;
    float4 g_BaseColor;      // per-object tint
};

cbuffer PBRMaterialConstants : register(b2)
{
    float4 g_BaseColorFactor; // linear albedo / metallic F0 tint
    float4 g_PBRParams;       // x=Metallic, y=Roughness, z=AO, w=EmissiveIntensity
    float4 g_EmissiveColor;   // linear emissive rgb
    float4 g_NormalParams;    // x=NormalStrength, y=HasNormalMap, z=unused, w=HasBaseColorMap
    float4 g_TextureFlags;    // x=HasMetallicRoughness, y=HasOcclusion, z=HasEmissive, w=CombinedORM
    float4 g_UVTransform;     // xy=translation, zw=scaling (Assimp aiUVTransform)
    float4 g_AlphaParams;     // x=AlphaCutoff, y=AlphaMode(0/1/2), z=UVRotation, w=OcclusionStrength
};

Texture2D g_NormalMap : register(t0);
TextureCube g_IrradianceMap : register(t1);
TextureCube g_PrefilteredMap : register(t2);
Texture2D g_BRDFLUT : register(t3);
Texture2D g_ShadowMap : register(t4);
Texture2DArray g_CascadeShadowMaps : register(t5);
TextureCubeArray g_PointShadowMaps : register(t6);
Texture2D g_ContactShadowDepth : register(t7);
SamplerState g_NormalSampler : register(s0); // linear clamp
SamplerState g_CubeSampler : register(s1);   // linear wrap
SamplerState g_BRDFLUTSampler : register(s2); // linear clamp
SamplerComparisonState g_ShadowSampler : register(s3); // LESS_EQUAL comparison PCF
SamplerState g_ShadowDepthSampler : register(s5);      // point clamp for PCSS blocker search

// GBuffer / deferred lighting uses t8..t12 for its own textures, so the
// geometry-side PBR maps are excluded from that shader permutation.
#ifndef AETHER_DEFERRED_LIGHTING_PS
Texture2D g_BaseColorMap : register(t8);          // sRGB -> linear
Texture2D g_MetallicRoughnessMap : register(t9);  // linear: G=Roughness, B=Metallic, R=AO(ORM)
Texture2D g_OcclusionMap : register(t10);         // linear: R=AO
Texture2D g_EmissiveMap : register(t11);          // sRGB -> linear
SamplerState g_MaterialSampler : register(s6);    // anisotropic linear wrap

float2 ApplyUVTransform(float2 uv)
{
    const float c = cos(g_AlphaParams.z);
    const float s = sin(g_AlphaParams.z);
    const float2 centered = uv - float2(0.5f, 0.5f);
    const float2 rotated = float2(
        centered.x * c - centered.y * s,
        centered.x * s + centered.y * c) + float2(0.5f, 0.5f);
    return rotated * g_UVTransform.zw + g_UVTransform.xy;
}

// g_NormalParams.w selects whether the baseColor map is sampled.
float3 SampleBaseColorMap(float2 uv, float3 factor)
{
    return (g_NormalParams.w > 0.5f)
        ? factor * g_BaseColorMap.Sample(g_MaterialSampler, uv).rgb
        : factor;
}

float4 SampleBaseColorMapWithAlpha(float2 uv, float4 factor)
{
    return (g_NormalParams.w > 0.5f)
        ? factor * g_BaseColorMap.Sample(g_MaterialSampler, uv)
        : factor;
}

// Evaluates all glTF PBR maps into linear shading terms. Keeps the Forward
// PSMain and the GBuffer passes bit-for-bit consistent on material inputs.
void EvaluatePBRMaps(
    float2 rawUV, float4 vertexColor,
    out float3 albedo, out float metallic, out float roughness,
    out float ao, out float3 emissive, out float alpha)
{
    const float2 uv = ApplyUVTransform(rawUV);
    const float4 base = SampleBaseColorMapWithAlpha(
        uv, g_BaseColorFactor * g_BaseColor * vertexColor);
    albedo = base.rgb;
    alpha = base.a;

    // glTF metallicRoughnessTexture: G = Roughness, B = Metallic.
    metallic = g_PBRParams.x;
    roughness = g_PBRParams.y;
    if (g_TextureFlags.x > 0.5f)
    {
        const float2 mr = g_MetallicRoughnessMap.Sample(g_MaterialSampler, uv).gb;
        roughness *= mr.x;
        metallic *= mr.y;
    }
    roughness = clamp(roughness, 0.045f, 1.0f);
    metallic = saturate(metallic);

    // AO: material constant * map (R channel). SSAO is applied later by the
    // deferred lighting pass as ao * ssao, so it is never double-counted here.
    ao = saturate(g_PBRParams.z);
    if (g_TextureFlags.w > 0.5f && g_TextureFlags.x > 0.5f)
    {
        ao *= lerp(1.0f,
            g_MetallicRoughnessMap.Sample(g_MaterialSampler, uv).r,
            g_AlphaParams.w);
    }
    else if (g_TextureFlags.y > 0.5f)
    {
        ao *= lerp(1.0f,
            g_OcclusionMap.Sample(g_MaterialSampler, uv).r,
            g_AlphaParams.w);
    }

    // Emissive texture participates directly in HDR radiance before tone mapping.
    emissive = g_EmissiveColor.rgb * g_PBRParams.w;
    if (g_TextureFlags.z > 0.5f)
    {
        emissive *= g_EmissiveMap.Sample(g_MaterialSampler, uv).rgb;
    }

    // glTF alphaMode: 0=Opaque, 1=Mask, 2=Blend.
    if (g_AlphaParams.y > 0.5f && g_AlphaParams.y < 1.5f)
    {
        clip(alpha - g_AlphaParams.x);
    }
}

float3 ApplyTangentSpaceNormal(
    float3 geometricNormal, float3 tangent, float3 bitangent, float2 uv)
{
    float3 N = normalize(geometricNormal);
    if (g_NormalParams.y <= 0.5f)
    {
        return N;
    }
    const float3 encoded = g_NormalMap.Sample(g_NormalSampler, ApplyUVTransform(uv)).rgb;
    float3 tangentNormal = encoded * 2.0f - 1.0f;
    tangentNormal.xy *= g_NormalParams.x;
    tangentNormal = normalize(tangentNormal);

    float3 T = tangent - N * dot(N, tangent);
    const float tLen = length(T);
    T = tLen > 1e-5f ? T / tLen : normalize(cross(N, abs(N.y) < 0.99f ? float3(0, 1, 0) : float3(1, 0, 0)));
    const float3 crossNT = cross(N, T);
    const float3 B = normalize(crossNT) * (dot(bitangent, crossNT) >= 0.0f ? 1.0f : -1.0f);
    return normalize(T * tangentNormal.x + B * tangentNormal.y + N * tangentNormal.z);
}
#else
float3 SampleBaseColorMap(float2 uv, float3 factor)
{
    return factor;
}
#endif

struct VSInput
{
    float3 Position : POSITION;
    float3 Normal   : NORMAL;
    float2 UV       : TEXCOORD;
    float4 Tangent  : TANGENT; // xyz=tangent, w=bitangent sign
    float4 Color    : COLOR;
};

struct PSInput
{
    float4 Position  : SV_POSITION;
    float3 Normal    : NORMAL;
    float3 Tangent   : TANGENT;
    float3 Bitangent : BITANGENT;
    float2 UV        : TEXCOORD;
    float4 Color     : COLOR;
    float3 WorldPos  : WORLDPOS;
};

PSInput VSMain(VSInput input)
{
    PSInput output;
    const float4 worldPos = mul(float4(input.Position, 1.0f), g_Model);
    output.Position = mul(worldPos, g_ViewProjection);
    output.WorldPos = worldPos.xyz;
    output.Normal = normalize(mul(float4(input.Normal, 0.0f), g_NormalMatrix).xyz);
    output.Tangent = normalize(mul(float4(input.Tangent.xyz, 0.0f), g_NormalMatrix).xyz);
    output.Bitangent = cross(output.Normal, output.Tangent) * input.Tangent.w;
    output.UV = input.UV;
    output.Color = input.Color;
    return output;
}

// Trowbridge-Reitz GGX normal distribution function.
float DistributionGGX(float NdotH, float roughness)
{
    const float a = roughness * roughness;
    const float a2 = a * a;
    const float denom = NdotH * NdotH * (a2 - 1.0f) + 1.0f;
    return a2 / max(PI * denom * denom, 1e-5f);
}

// Schlick-GGX geometry term for a single direction.
float GeometrySchlickGGX(float NdotX, float roughness)
{
    const float r = roughness + 1.0f;
    const float k = (r * r) / 8.0f;
    return NdotX / max(NdotX * (1.0f - k) + k, 1e-5f);
}

// Smith geometry occlusion combining view and light directions.
float GeometrySmith(float NdotV, float NdotL, float roughness)
{
    return GeometrySchlickGGX(NdotV, roughness) *
           GeometrySchlickGGX(NdotL, roughness);
}

// Schlick Fresnel approximation.
float3 FresnelSchlick(float cosTheta, float3 F0)
{
    return F0 + (1.0f - F0) * pow(saturate(1.0f - cosTheta), 5.0f);
}

// Karis analytic environment BRDF (split-sum scale/bias approximation).
// Kept as a fallback for comparison when the BRDF LUT is disabled.
float3 EnvBRDFApprox(float3 specularColor, float roughness, float NoV)
{
    const float4 c0 = float4(-1.0f, -0.0275f, -0.572f, 0.022f);
    const float4 c1 = float4( 1.0f,  0.0425f,  1.040f, -0.04f);
    const float4 r = roughness * c0 + c1;
    const float a004 = min(r.x * r.x, exp2(-9.28f * NoV)) * r.x + r.y;
    const float2 AB = float2(-1.04f, 1.04f) * a004 + r.zw;
    return specularColor * AB.x + AB.y;
}

// Exact split-sum environment BRDF using the GPU-precomputed 2D LUT.
float3 EnvBRDF(float3 F0, float roughness, float NoV, float useLUT)
{
    if (useLUT > 0.5f)
    {
        const float2 AB = g_BRDFLUT
            .SampleLevel(g_BRDFLUTSampler, float2(NoV, roughness), 0.0f).rg;
        return F0 * AB.x + AB.y;
    }
    return EnvBRDFApprox(F0, roughness, NoV);
}

// Windowed inverse-square falloff, clamped to zero at the light's range.
float DistanceAttenuation(float distance, float range)
{
    const float d2 = max(distance * distance, 0.01f);
    if (range <= 0.0f)
    {
        return 1.0f / d2;
    }
    const float dOverR = saturate(distance / range);
    const float window = 1.0f - dOverR * dOverR;
    return (window * window) / d2;
}

float3 EvaluateLight(
    float3 N, float3 V, float3 L, float3 radiance,
    float3 albedo, float metallic, float roughness, float3 F0)
{
    const float NdotV = max(dot(N, V), 0.0f);
    const float NdotL = max(dot(N, L), 0.0f);
    if (NdotL <= 0.0f)
    {
        return float3(0.0f, 0.0f, 0.0f);
    }
    const float3 H = normalize(V + L);
    const float NdotH = max(dot(N, H), 0.0f);
    const float HdotV = max(dot(H, V), 0.0f);

    const float D = DistributionGGX(NdotH, roughness);
    const float G = GeometrySmith(NdotV, NdotL, roughness);
    const float3 F = FresnelSchlick(HdotV, F0);

    const float3 numerator = D * G * F;
    const float denominator = max(4.0f * NdotV * NdotL, 1e-4f);
    const float3 specular = numerator / denominator;

    const float3 kD = (1.0f - F) * (1.0f - metallic);
    const float3 diffuse = kD * albedo / PI;
    return (diffuse + specular) * radiance * NdotL;
}

float GetCascadeSplit(uint index)
{
    return index == 0u ? g_CascadeSplits.x :
           index == 1u ? g_CascadeSplits.y :
           index == 2u ? g_CascadeSplits.z : g_CascadeSplits.w;
}

float GetCascadeBlendWidth(uint index)
{
    return index == 0u ? g_CascadeBlend.y :
           index == 1u ? g_CascadeBlend.z : g_CascadeBlend.w;
}

row_major float4x4 GetCascadeViewProjection(uint index)
{
    row_major float4x4 vp = g_CascadeViewProjections[0];
    [unroll]
    for (uint c = 1; c < MAX_CASCADES; ++c)
    {
        if (c == index)
        {
            vp = g_CascadeViewProjections[c];
        }
    }
    return vp;
}

float4 GetCascadeTexelInfo(uint index)
{
    float4 info = float4(0.001f, 1.0f, 0.0f, 0.0f);
    [unroll]
    for (uint c = 0; c < MAX_CASCADES; ++c)
    {
        if (c == index)
        {
            info = g_CascadeTexelInfo[c];
        }
    }
    return info;
}

// Poisson disks for Percentage-Closer Soft Shadows (PCSS): blockers are
// located first, then the penumbra radius scales with the receiver-to-blocker
// distance so nearby contacts stay crisp while far shadows soften naturally.
static const float2 kPCSSBlockerDisk[8] = {
    float2(-0.7071f,  0.0000f), float2( 0.7071f,  0.0000f),
    float2( 0.0000f, -0.7071f), float2( 0.0000f,  0.7071f),
    float2(-0.5000f, -0.5000f), float2( 0.5000f, -0.5000f),
    float2(-0.5000f,  0.5000f), float2( 0.5000f,  0.5000f)
};
static const float2 kPCSSPcfDisk[12] = {
    float2( 0.0000f,  0.0000f),
    float2(-0.5000f, -0.2887f), float2( 0.5000f, -0.2887f),
    float2( 0.0000f,  0.5774f),
    float2(-0.8660f,  0.5000f), float2( 0.8660f,  0.5000f),
    float2(-0.8660f, -0.5000f), float2( 0.8660f, -0.5000f),
    float2( 0.0000f, -1.0000f), float2( 0.0000f,  1.0000f),
    float2(-0.5000f,  0.8660f), float2( 0.5000f,  0.8660f)
};

// Cascaded shadow lookup with optional PCSS variable penumbra.
// Both the normal offset and the depth bias scale with this cascade's world
// texel footprint: large architectural facades need a larger offset in the
// far cascades, while near cascades keep tight contact shadows. The offset
// uses the geometric normal (not the normal-mapped shading normal) so relief
// detail never pulls the lookup point back into the wall it is shading.
// g_CascadeBiasParams.w <= 0 selects the fixed 3x3 hardware-PCF path (16
// depth comparisons); > 0 enables blocker search + 12-tap variable penumbra.
float SampleCascadeShadow(
    uint cascade, float3 worldPos, float3 geomN, float3 dirL)
{
    const row_major float4x4 cascadeVP = GetCascadeViewProjection(cascade);
    const float4 info = GetCascadeTexelInfo(cascade);
    const float worldPerTexel = max(info.x, 1e-4f);
    const float depthRange = max(info.y, 1e-3f);

    const float ndl = clamp(dot(geomN, dirL), 0.35f, 1.0f);
    const float normalOffset = min(
        max(g_CascadeParams.z, worldPerTexel * g_CascadeBiasParams.x) / ndl,
        worldPerTexel * 8.0f);
    const float3 biasedWorldPos = worldPos + geomN * normalOffset;

    const float4 shadowClip = mul(float4(biasedWorldPos, 1.0f), cascadeVP);
    const float3 ndc = shadowClip.xyz / max(shadowClip.w, 1e-5f);
    const float2 uv = float2(ndc.x * 0.5f + 0.5f, 0.5f - ndc.y * 0.5f);
    if (uv.x <= 0.0f || uv.x >= 1.0f || uv.y <= 0.0f || uv.y >= 1.0f ||
        ndc.z <= 0.0f || ndc.z >= 1.0f)
    {
        return 1.0f;
    }

    const float depthBias = max(
        g_CascadeParams.y,
        g_CascadeBiasParams.y * worldPerTexel / depthRange);
    const float compareDepth = ndc.z - depthBias;
    const float step = g_ShadowParams.z * g_CascadeParams.w;

    const float maxPenumbra = g_CascadeBiasParams.w;
    if (maxPenumbra > 0.01f)
    {
        const float searchRadius = step * max(2.0f, maxPenumbra * 1.25f);
        float blockerSum = 0.0f;
        uint blockerCount = 0u;
        [unroll]
        for (uint b = 0u; b < 8u; ++b)
        {
            const float blockerDepth = g_CascadeShadowMaps.SampleLevel(
                g_ShadowDepthSampler,
                float3(uv + kPCSSBlockerDisk[b] * searchRadius, (float)cascade),
                0.0f).r;
            if (blockerDepth < compareDepth)
            {
                blockerSum += blockerDepth;
                ++blockerCount;
            }
        }
        if (blockerCount == 0u)
        {
            return 1.0f;
        }
        const float avgBlocker = blockerSum / (float)blockerCount;
        const float blockerDistance = max(compareDepth - avgBlocker, 0.0f) * depthRange;
        const float penumbraTexels = clamp(
            blockerDistance / worldPerTexel * 2.5f, 0.8f, maxPenumbra);
        const float pcfRadius = penumbraTexels * step;
        float visibility = 0.0f;
        [unroll]
        for (uint t = 0u; t < 12u; ++t)
        {
            visibility += g_CascadeShadowMaps.SampleCmpLevelZero(
                g_ShadowSampler,
                float3(uv + kPCSSPcfDisk[t] * pcfRadius, (float)cascade),
                compareDepth);
        }
        return visibility / 12.0f;
    }

    float visibility = 0.0f;
    [unroll]
    for (int y = -1; y <= 1; ++y)
    {
        [unroll]
        for (int x = -1; x <= 1; ++x)
        {
            visibility += g_CascadeShadowMaps.SampleCmpLevelZero(
                g_ShadowSampler,
                float3(uv + float2(x, y) * step, (float)cascade),
                compareDepth);
        }
    }
    return visibility / 9.0f;
}

// 3x3 tap hardware-PCF shadow lookup for the directional light. Each tap uses
// a LESS_EQUAL comparison sampler (2x2 bilinear PCF), giving 16 depth tests.
// When g_CascadeParams.x > 0 the Cascade Shadow Map array is sampled: near
// each internal split the two neighbouring cascades are both sampled and
// cross-faded with a smoothstep weight over [split - width, split + width],
// removing the visibility pop otherwise visible at cascade boundaries. Pixels
// beyond the last split are unshadowed. Otherwise the single directional
// shadow map (g_ShadowMap) is used for backward compatibility.
float ApplyShadowStrength(float visibility)
{
    return lerp(1.0f, visibility, clamp(g_CascadeBiasParams.z, 0.0f, 1.0f));
}

float ComputeDirectionalShadow(float3 worldPos, float3 geomN, float3 dirL, float viewDepth)
{
    const uint cascadeCount = (uint)max(g_CascadeParams.x, 0.0f);
    if (cascadeCount > 0u)
    {
        if (g_CascadeParams.w <= 0.0f)
        {
            return 1.0f;
        }

        // Blend zones are non-overlapping (half-width <= 25% of cascade span),
        // so at most one internal boundary matches viewDepth.
        uint blendBoundary = cascadeCount;
        [unroll]
        for (uint b = 0; b < MAX_CASCADES - 1u; ++b)
        {
            if (b + 1u < cascadeCount)
            {
                const float split = GetCascadeSplit(b);
                const float width = GetCascadeBlendWidth(b);
                if (width > 0.0f &&
                    viewDepth >= split - width && viewDepth <= split + width)
                {
                    blendBoundary = b;
                }
            }
        }
        if (blendBoundary < cascadeCount - 1u)
        {
            const float split = GetCascadeSplit(blendBoundary);
            const float width = GetCascadeBlendWidth(blendBoundary);
            const float t = smoothstep(split - width, split + width, viewDepth);
            return ApplyShadowStrength(lerp(
                SampleCascadeShadow(blendBoundary, worldPos, geomN, dirL),
                SampleCascadeShadow(blendBoundary + 1u, worldPos, geomN, dirL),
                t));
        }

        uint cascade = cascadeCount;
        [unroll]
        for (uint c = 0; c < MAX_CASCADES; ++c)
        {
            if (c < cascadeCount && cascade == cascadeCount &&
                viewDepth <= GetCascadeSplit(c))
            {
                cascade = c;
            }
        }
        if (cascade >= cascadeCount)
        {
            return 1.0f;
        }
        return ApplyShadowStrength(
            SampleCascadeShadow(cascade, worldPos, geomN, dirL));
    }

    if (g_ShadowParams.w <= 0.0f)
    {
        return 1.0f;
    }

    const float3 biasedWorldPos = worldPos + geomN * g_ShadowParams.y;
    const float4 shadowClip = mul(float4(biasedWorldPos, 1.0f), g_ShadowViewProjection);
    const float3 ndc = shadowClip.xyz / max(shadowClip.w, 1e-5f);
    const float2 uv = float2(ndc.x * 0.5f + 0.5f, 0.5f - ndc.y * 0.5f);
    if (uv.x <= 0.0f || uv.x >= 1.0f || uv.y <= 0.0f || uv.y >= 1.0f ||
        ndc.z <= 0.0f || ndc.z >= 1.0f)
    {
        return 1.0f;
    }

    const float compareDepth = ndc.z - g_ShadowParams.x;
    const float step = g_ShadowParams.z * g_ShadowParams.w;
    float visibility = 0.0f;
    [unroll]
    for (int y = -1; y <= 1; ++y)
    {
        [unroll]
        for (int x = -1; x <= 1; ++x)
        {
            visibility += g_ShadowMap.SampleCmpLevelZero(
                g_ShadowSampler, uv + float2(x, y) * step, compareDepth);
        }
    }
    return ApplyShadowStrength(visibility / 9.0f);
}

// DirectX cubemap face index for a direction vector (tie-break X, Y, Z).
uint ComputeCubeFace(float3 direction)
{
    const float3 a = abs(direction);
    if (a.x >= a.y && a.x >= a.z)
    {
        return direction.x >= 0.0f ? 0u : 1u;
    }
    if (a.y >= a.z)
    {
        return direction.y >= 0.0f ? 2u : 3u;
    }
    return direction.z >= 0.0f ? 4u : 5u;
}

// Reconstructs a normalized cubemap direction from face-local UV (u right, v down).
// Matches the face bases used by PointLightShadowMap::BuildFaceViewProjections.
float3 CubeDirectionFromUV(uint face, float2 uv)
{
    const float2 s = float2(uv.x * 2.0f - 1.0f, 1.0f - uv.y * 2.0f);
    if (face == 0u) return normalize(float3( 1.0f,  s.y, -s.x));
    if (face == 1u) return normalize(float3(-1.0f,  s.y,  s.x));
    if (face == 2u) return normalize(float3(-s.x,  1.0f,  s.y));
    if (face == 3u) return normalize(float3(-s.x, -1.0f, -s.y));
    if (face == 4u) return normalize(float3( s.x,  s.y,  1.0f));
    return                 normalize(float3(-s.x,  s.y, -1.0f));
}

uint FindPointShadowSlot(uint localLightIndex)
{
    const uint count = min(
        (uint)max(g_PointShadowParams.x, 0.0f), MAX_POINT_SHADOW_LIGHTS);
    [unroll]
    for (uint slot = 0; slot < MAX_POINT_SHADOW_LIGHTS; ++slot)
    {
        if (slot < count &&
            (uint)(g_PointShadowLightIndices[slot].x + 0.5f) == localLightIndex)
        {
            return slot;
        }
    }
    return MAX_POINT_SHADOW_LIGHTS;
}

// 3x3 tap hardware-PCF lookup in one face of a point light's cube shadow map.
// The face is selected from the unperturbed light-to-pixel direction; the
// comparison depth is computed from the same face's perspective projection as
// the depth pass, so depth stays continuous across cube face boundaries.
float ComputePointShadow(
    uint shadowSlot, float3 worldPos, float3 N, float3 lightPosition)
{
    const float3 toPixel = worldPos - lightPosition;
    const float dist = length(toPixel);
    if (dist <= g_PointShadowParams.z ||
        dist >= g_PointShadowFarPlanes[shadowSlot].x)
    {
        return 1.0f;
    }

    const uint face = ComputeCubeFace(toPixel / max(dist, 1e-4f));
    const float3 biasedWorldPos = worldPos + N * g_PointShadowParams.z;
    const row_major float4x4 faceVP =
        g_PointShadowViewProjections[shadowSlot * CUBE_FACE_COUNT + face];
    const float4 clip = mul(float4(biasedWorldPos, 1.0f), faceVP);
    const float3 ndc = clip.xyz / max(clip.w, 1e-5f);
    const float2 uv = float2(ndc.x * 0.5f + 0.5f, 0.5f - ndc.y * 0.5f);
    if (uv.x <= 0.0f || uv.x >= 1.0f || uv.y <= 0.0f || uv.y >= 1.0f ||
        ndc.z <= 0.0f || ndc.z >= 1.0f)
    {
        return 1.0f;
    }

    const float compareDepth = ndc.z - g_PointShadowParams.y;
    const float stepUV = g_PointShadowParams.w;
    float visibility = 0.0f;
    [unroll]
    for (int y = -1; y <= 1; ++y)
    {
        [unroll]
        for (int x = -1; x <= 1; ++x)
        {
            const float3 dir = CubeDirectionFromUV(face, uv + float2(x, y) * stepUV);
            visibility += g_PointShadowMaps.SampleCmpLevelZero(
                g_ShadowSampler, float4(dir, (float)shadowSlot), compareDepth);
        }
    }
    return visibility / 9.0f;
}

// Screen-space contact shadow: reconstruct the visible surface's view-space
// position from the depth-only prepass, march a short ray toward the
// directional light, and detect nearby geometry that occludes the ray. Uses
// raw Load() depth reads so no depth-SRV filtering restrictions apply.
// Returns visibility in [1 - strength, 1].
float ComputeContactShadow(
    float2 pixel, float3 geometricNormal, float3 dirToLight)
{
    if (g_ContactShadowParams.x <= 0.5f)
    {
        return 1.0f;
    }

    const float2 viewport = max(g_ContactShadowViewport.xy, float2(1.0f, 1.0f));
    const int2 pixelCoord = int2(pixel);
    const float depth = g_ContactShadowDepth.Load(int3(pixelCoord, 0)).r;
    if (depth >= 0.999999f)
    {
        return 1.0f;
    }

    const float2 uv = (float2(pixelCoord) + 0.5f) / viewport;
    const float2 ndcXY = float2(uv.x * 2.0f - 1.0f, 1.0f - uv.y * 2.0f);
    const float4 originH = mul(
        float4(ndcXY, depth, 1.0f), g_ContactInvProjection);
    const float3 origin = originH.xyz / max(originH.w, 1e-5f);

    const float3 Nview = normalize(
        mul(float4(normalize(geometricNormal), 0.0f), g_ContactView).xyz);
    const float3 Lview = normalize(
        mul(float4(normalize(dirToLight), 0.0f), g_ContactView).xyz);

    const float steps = clamp(g_ContactShadowViewport.z, 4.0f, 16.0f);
    const float stepLength = g_ContactShadowParams.y / steps;
    const float bias = g_ContactShadowParams.z;
    float occlusion = 0.0f;

    [unroll]
    for (uint s = 0u; s < 16u; ++s)
    {
        if ((float)s >= steps)
        {
            break;
        }
        const float3 rayPos = origin + Nview * (bias * 0.5f) +
                              Lview * (stepLength * (float)(s + 1u));
        const float4 clip = mul(float4(rayPos, 1.0f), g_ContactProjection);
        if (clip.w <= 1e-5f)
        {
            break;
        }
        const float3 rayNdc = clip.xyz / clip.w;
        const float2 rayUv = float2(
            rayNdc.x * 0.5f + 0.5f, 0.5f - rayNdc.y * 0.5f);
        if (rayUv.x <= 0.0f || rayUv.x >= 1.0f ||
            rayUv.y <= 0.0f || rayUv.y >= 1.0f)
        {
            break;
        }

        const int2 rayPixel = clamp(
            int2(rayUv * viewport), int2(0, 0), int2(viewport) - int2(1, 1));
        const float sceneDepth = g_ContactShadowDepth.Load(int3(rayPixel, 0)).r;
        if (sceneDepth >= 0.999999f)
        {
            continue;
        }
        const float2 rayNdcXY = float2(
            rayUv.x * 2.0f - 1.0f, 1.0f - rayUv.y * 2.0f);
        const float4 sceneH = mul(
            float4(rayNdcXY, sceneDepth, 1.0f), g_ContactInvProjection);
        const float sceneZ = sceneH.z / max(sceneH.w, 1e-5f);

        // Positive delta means scene geometry lies between the camera and the
        // ray sample, i.e. it blocks the light. Reject very large deltas to
        // avoid darkening distant background surfaces behind thin occluders.
        const float delta = rayPos.z - sceneZ;
        const float thickness =
            1.0f - smoothstep(bias * 4.0f, bias * 12.0f, delta);
        const float hit = smoothstep(bias, bias * 2.0f, delta) * thickness;
        occlusion = max(occlusion, hit * (1.0f - (float)s / steps));
    }

    return 1.0f - g_ContactShadowParams.w * occlusion;
}

#ifndef AETHER_DEFERRED_LIGHTING_PS
float4 PSMain(PSInput input) : SV_TARGET
{
    float3 albedo, emissive;
    float metallic, roughness, ao, alpha;
    EvaluatePBRMaps(
        input.UV, input.Color,
        albedo, metallic, roughness, ao, emissive, alpha);
    const float3 N = ApplyTangentSpaceNormal(
        input.Normal, input.Tangent, input.Bitangent, input.UV);

    const float3 V = normalize(g_CameraPosition.xyz - input.WorldPos);

    // Dielectrics reflect ~4% at normal incidence; metals tint F0 with albedo.
    const float3 F0 = lerp(float3(0.04f, 0.04f, 0.04f), albedo, metallic);

    // Directional light (legacy frame slot, always active) with shadow map.
    const float3 dirL = normalize(-g_LightDirection.xyz);
    const float viewDepth = dot(
        input.WorldPos - g_CameraPosition.xyz, normalize(g_CameraForward.xyz));
    // Shadow offset uses the geometric normal so normal-mapped brick and
    // stone relief cannot pull the lookup point into the wall itself.
    const float directionalShadow =
        ComputeDirectionalShadow(input.WorldPos, input.Normal, dirL, viewDepth);
    const float contactShadow =
        ComputeContactShadow(input.Position.xy, input.Normal, dirL);
    float3 direct = EvaluateLight(
        N, V, dirL, g_LightColor.rgb, albedo, metallic, roughness, F0)
        * directionalShadow * contactShadow;

    // Point / spot / extra directional lights.
    const uint localCount = min((uint)max(g_LightCounts.x, 0.0f), MAX_LIGHTS);
    for (uint i = 0; i < localCount; ++i)
    {
        const LightData light = g_Lights[i];
        const uint type = (uint)(light.PositionAndType.w + 0.5f);
        float3 L = float3(0.0f, 0.0f, 1.0f);
        float attenuation = 1.0f;

        if (type == 1u || type == 2u) // point or spot
        {
            const float3 toLight = light.PositionAndType.xyz - input.WorldPos;
            const float dist = length(toLight);
            if (light.Params.x > 0.0f && dist >= light.Params.x)
            {
                continue;
            }
            L = toLight / max(dist, 1e-4f);
            attenuation = DistanceAttenuation(dist, light.Params.x);
            if (type == 2u) // spot cone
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
        else // directional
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
                    shadowSlot, input.WorldPos, N, light.PositionAndType.xyz);
            }
        }

        const float3 radiance = light.ColorAndIntensity.rgb *
                                light.ColorAndIntensity.w * attenuation;
        direct += EvaluateLight(
            N, V, L, radiance, albedo, metallic, roughness, F0) * pointShadow;
    }

    // Image-based lighting replaces the diffuse-only ambient placeholder when
    // an environment map is bound; without it the legacy ambient stays intact.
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
        ambient = (diffuseIBL + specularIBL) * ao * iblIntensity;
    }
    else
    {
        ambient = g_AmbientLight.rgb * albedo * ao * (1.0f - metallic);
    }
    // Keep linear HDR radiance intact; the Stage 7 tone-mapping pass maps it
    // to display range. Saturating here would destroy emissive HDR highlights.
    return float4(direct + ambient + emissive, alpha);
}
#endif
