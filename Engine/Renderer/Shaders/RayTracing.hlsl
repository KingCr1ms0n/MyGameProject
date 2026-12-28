// Stage 11 Ray Tracing (DXR inline RayQuery, lib_6_6).
// One-bounce ray traced reflection and ray traced sun shadow, composited onto
// the deferred HDR result. Reads the GBuffer/Depth produced by the deferred
// geometry pass and writes an HDR UAV consumed by the following atmosphere /
// post-processing passes.
//
// Bindings:
//   b0 : RayTracingConstants (root CBV)
//   t0 : GBuffer0 (albedo.rgb, metallic)
//   t1 : GBuffer1 (world normal.xyz, roughness)
//   t2 : Depth (D32_FLOAT)
//   t3 : HDR (deferred lighting result)
//   t4 : TLAS (raytracing acceleration structure)
//   t5 : RTMaterial structured buffer (32 bytes per instance)
//   u0 : Output (R16G16B16A16_FLOAT UAV)

cbuffer RayTracingConstants : register(b0)
{
    row_major float4x4 g_InvViewProjection;
    row_major float4x4 g_ViewProjection;
    float4 g_CameraPosition;
    float4 g_LightDirection;       // xyz = direction light travels
    float4 g_LightColorIntensity;  // rgb = sun color, w = intensity
    float4 g_AmbientLight;
    float4 g_RTParams;             // x=reflectionEnabled, y=reflectionStrength,
                                   // z=shadowEnabled, w=shadowStrength
    float4 g_ScreenSize;           // x=width, y=height, z=1/width, w=1/height
};

struct RTMaterial
{
    float4 BaseColor;
    float4 Surface; // x=metallic, y=roughness
};

Texture2D<float4> g_GBuffer0 : register(t0);
Texture2D<float4> g_GBuffer1 : register(t1);
Texture2D<float>  g_Depth : register(t2);
Texture2D<float4> g_HDR : register(t3);
RaytracingAccelerationStructure g_Scene : register(t4);
StructuredBuffer<RTMaterial> g_Materials : register(t5);
RWTexture2D<float4> g_Output : register(u0);

float3 SkyRadiance(float3 dir)
{
    const float t = saturate(dir.y * 0.5f + 0.5f);
    const float3 horizon = float3(0.52f, 0.58f, 0.68f);
    const float3 zenith = float3(0.16f, 0.28f, 0.52f);
    const float3 sunDir = normalize(-g_LightDirection.xyz);
    const float sunGlow = pow(saturate(dot(dir, sunDir)), 64.0f);
    return lerp(horizon, zenith, t) +
        g_LightColorIntensity.rgb * g_LightColorIntensity.w * sunGlow * 0.6f;
}

[shader("raygeneration")]
void RayGen()
{
    const uint3 dispatchIdx = DispatchRaysIndex();
    const float2 uv = (dispatchIdx.xy + 0.5f) * g_ScreenSize.zw;
    const float2 ndc = float2(uv.x * 2.0f - 1.0f, 1.0f - uv.y * 2.0f);
    const float depth = g_Depth[dispatchIdx.xy];
    float3 hdr = g_HDR[dispatchIdx.xy].rgb;

    // Sky pixels are handled by the atmospheric scattering pass; leave them
    // untouched so the sky and sun disc stay consistent with the raster path.
    if (depth >= 0.9999f)
    {
        g_Output[dispatchIdx.xy] = float4(hdr, 1.0f);
        return;
    }

    // Row-vector convention: v' = v * M (matches PostCommon.hlsl).
    const float4 H = mul(float4(ndc, depth, 1.0f), g_InvViewProjection);
    const float3 worldPos = H.xyz / max(H.w, 1e-5f);
    const float4 albedoMetallic = g_GBuffer0[dispatchIdx.xy];
    const float4 normalRoughness = g_GBuffer1[dispatchIdx.xy];
    const float3 N = normalize(normalRoughness.xyz);
    const float3 V = normalize(g_CameraPosition.xyz - worldPos);
    const float3 sunDir = normalize(-g_LightDirection.xyz);

    float sunVisibility = 1.0f;
    if (g_RTParams.z > 0.5f)
    {
        RayQuery<RAY_FLAG_NONE> shadowQuery;
        RayDesc shadowRay;
        shadowRay.Origin = worldPos + N * 0.025f;
        shadowRay.Direction = sunDir;
        shadowRay.TMin = 0.002f;
        shadowRay.TMax = 90.0f;
        shadowQuery.TraceRayInline(g_Scene, RAY_FLAG_NONE, 0xFF, shadowRay);
        while (shadowQuery.Proceed()) {}
        if (shadowQuery.CommittedStatus() == COMMITTED_TRIANGLE_HIT)
        {
            sunVisibility = 0.0f;
        }
    }

    const float shadowFactor = lerp(1.0f, sunVisibility, g_RTParams.w);
    float3 result = hdr * shadowFactor;

    float reflectionHit = 0.0f;
    if (g_RTParams.x > 0.5f)
    {
        const float roughness = clamp(normalRoughness.w, 0.045f, 1.0f);
        const float3 R = reflect(-V, N);
        RayQuery<RAY_FLAG_NONE> reflectionQuery;
        RayDesc reflectionRay;
        reflectionRay.Origin = worldPos + N * 0.025f;
        reflectionRay.Direction = R;
        reflectionRay.TMin = 0.002f;
        reflectionRay.TMax = 80.0f;
        reflectionQuery.TraceRayInline(g_Scene, RAY_FLAG_NONE, 0xFF, reflectionRay);
        while (reflectionQuery.Proceed()) {}

        float3 reflected;
        if (reflectionQuery.CommittedStatus() == COMMITTED_TRIANGLE_HIT)
        {
            reflectionHit = 1.0f;
            const uint materialId = reflectionQuery.CommittedInstanceID();
            const RTMaterial mat = g_Materials[materialId];
            const float sunDiffuse = saturate(dot(-R, sunDir)) * 0.65f + 0.35f;
            reflected = mat.BaseColor.rgb *
                (g_AmbientLight.rgb +
                 g_LightColorIntensity.rgb * g_LightColorIntensity.w * sunDiffuse);
        }
        else
        {
            reflected = SkyRadiance(R);
        }

        // A single mirror ray concentrates the energy of a wider specular lobe.
        // Compensate dielectrics with a roughness-dependent clearcoat term so
        // ray traced reflections stay visible on glossy non-metal surfaces.
        const float f0 = saturate(lerp(0.04f, 1.0f, albedoMetallic.w) +
                                  (1.0f - roughness) * 0.45f);
        const float fresnel = f0 + (1.0f - f0) * pow(1.0f - saturate(dot(N, V)), 5.0f);
        const float gloss = pow(saturate(1.0f - roughness), 0.5f);
        const float weight = saturate(g_RTParams.y * fresnel * gloss);
        result = lerp(result, reflected, weight);
    }

    g_Output[dispatchIdx.xy] = float4(result, 1.0f);
}
