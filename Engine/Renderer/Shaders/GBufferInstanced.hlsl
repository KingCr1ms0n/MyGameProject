// M7-02: GPU-instanced GBuffer pass for vegetation scattered by
// World::VegetationSystem. Consumes the OW-012 176-byte instance buffer
// (t9) and the OW-013 wind/crossfade side buffer (t10), then writes the
// exact same three GBuffer targets as GBuffer.hlsl so deferred lighting,
// SSAO, shadows and post-processing work unchanged.
#include "PBR.hlsl"

struct GpuInstanceData
{
    row_major float4x4 World;
    row_major float4x4 NormalMatrix;
    float4 BaseColor;
    float4 Bounds;
    uint4 Meta;
};

cbuffer FoliageBatchConstants : register(b3)
{
    uint g_InstanceOffset;
    uint3 _FoliageBatchPad;
};

// Pixel-side PBR maps occupy t0..t11, so vertex-side instance buffers start at t12.
StructuredBuffer<GpuInstanceData> g_Instances : register(t12);
StructuredBuffer<float4> g_WindData : register(t13);
StructuredBuffer<float4> g_VegetationParams : register(t14);
// g_VegetationParams[0] = (time, windStrength, frequency, crossfadeEnabled)
// g_VegetationParams[1] = (windDir.x, windDir.y, windDir.z, unused)

struct InstancedPSInput
{
    float4 Position  : SV_POSITION;
    float3 Normal    : NORMAL;
    float3 Tangent   : TANGENT;
    float3 Bitangent : BITANGENT;
    float2 UV        : TEXCOORD;
    float4 Color     : COLOR;
    float3 WorldPos  : WORLDPOS;
};

InstancedPSInput InstancedVSMain(VSInput input, uint instanceId : SV_InstanceID)
{
    const uint globalInstanceId = instanceId + g_InstanceOffset;
    const GpuInstanceData inst = g_Instances[globalInstanceId];
    const float4 wind = g_WindData[globalInstanceId];
    const float4 sceneParams = g_VegetationParams[0];
    const float4 windDir = g_VegetationParams[1];
    const float crossfade = sceneParams.w > 0.5f ? saturate(wind.y) : 1.0f;

    float3 local = input.Position;
    local.y *= 0.45f + 0.55f * crossfade;
    float4 worldPos = mul(float4(local, 1.0f), inst.World);

    const float heightFactor = saturate(input.Position.y);
    const float wave = sin(sceneParams.x * sceneParams.z +
        wind.x + dot(worldPos.xz, windDir.xz) * 0.1f);
    const float amplitude = wave * sceneParams.y * wind.z * heightFactor;
    worldPos.xyz += windDir.xyz * amplitude;

    InstancedPSInput output;
    output.Position = mul(worldPos, g_ViewProjection);
    output.WorldPos = worldPos.xyz;
    output.Normal = normalize(mul(float4(input.Normal, 0.0f), inst.NormalMatrix).xyz);
    output.Tangent = normalize(mul(float4(input.Tangent.xyz, 0.0f), inst.NormalMatrix).xyz);
    output.Bitangent = cross(output.Normal, output.Tangent) * input.Tangent.w;
    output.UV = input.UV;
    output.Color = input.Color * inst.BaseColor;
    return output;
}

struct GBufferOutput
{
    float4 AlbedoMetallic : SV_Target0;
    float4 NormalRoughness : SV_Target1;
    float4 EmissiveAO      : SV_Target2;
};

GBufferOutput GBufferInstancedPSMain(InstancedPSInput input)
{
    float3 albedo, emissive;
    float metallic, roughness, ao, alpha;
    EvaluatePBRMaps(
        input.UV, input.Color,
        albedo, metallic, roughness, ao, emissive, alpha);
    const float3 N = ApplyTangentSpaceNormal(
        input.Normal, input.Tangent, input.Bitangent, input.UV);

    GBufferOutput output;
    output.AlbedoMetallic = float4(albedo, metallic);
    output.NormalRoughness = float4(N, roughness);
    output.EmissiveAO = float4(emissive, ao);
    return output;
}
