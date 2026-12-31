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

StructuredBuffer<GpuInstanceData> g_Instances : register(t9);
StructuredBuffer<float4> g_WindData : register(t10);
StructuredBuffer<float4> g_VegetationParams : register(t11);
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
    float3 N = normalize(input.Normal);
    if (g_NormalParams.y > 0.5f)
    {
        const float3 encoded = g_NormalMap.Sample(g_NormalSampler, input.UV).rgb;
        float3 tangentNormal = encoded * 2.0f - 1.0f;
        tangentNormal.xy *= g_NormalParams.x;
        tangentNormal = normalize(tangentNormal);

        const float3 T = normalize(input.Tangent - N * dot(N, input.Tangent));
        const float3 crossNT = cross(N, T);
        const float3 B = normalize(crossNT) * (dot(input.Bitangent, crossNT) >= 0.0f ? 1.0f : -1.0f);
        N = normalize(T * tangentNormal.x + B * tangentNormal.y + N * tangentNormal.z);
    }

    GBufferOutput output;
    output.AlbedoMetallic = float4(
        SampleBaseColorMap(
            input.UV, g_BaseColorFactor.rgb * g_BaseColor.rgb * input.Color.rgb),
        saturate(g_PBRParams.x));
    output.NormalRoughness = float4(
        N, clamp(g_PBRParams.y, 0.045f, 1.0f));
    output.EmissiveAO = float4(
        g_EmissiveColor.rgb * g_PBRParams.w,
        saturate(g_PBRParams.z));
    return output;
}
