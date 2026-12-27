// Stage 7 deferred GBuffer pass. Reuses PBR.hlsl's vertex transform and
// material declarations; writes three R16G16B16A16_FLOAT targets:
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
