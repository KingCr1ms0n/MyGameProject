// Stage 7 deferred GBuffer pass. Reuses PBR.hlsl's vertex transform and
// material evaluation so Forward and Deferred agree on every PBR map:
//   RT0 = albedo.rgb, metallic
//   RT1 = world normal.xyz, roughness
//   RT2 = emissive.rgb, ambient occlusion
#include "PBR.hlsl"

struct GBufferOutput
{
    float4 AlbedoMetallic : SV_Target0;
    float4 NormalRoughness : SV_Target1;
    float4 EmissiveAO      : SV_Target2;
};

GBufferOutput GBufferPSMain(PSInput input)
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
