// Stage 11.9 GPU-driven instanced GBuffer pass. Consumes the instance stream
// produced by GpuCulling.hlsl and is invoked through ExecuteIndirect with
// GPU-generated D3D12_DRAW_INDEXED_ARGUMENTS. Output format matches GBuffer.hlsl
// so the remaining deferred / atmospheric / post-processing chain is unchanged.
//
// Bindings:
//   b0 : GpuDrivenConstants (ViewProjection)
//   b1 : GpuDrivenMaterialConstants (one per mesh group)
//   t0 : GpuInstanceData structured buffer (group-local slice)
//   s0 : linear clamp sampler

cbuffer GpuDrivenConstants : register(b0)
{
    row_major float4x4 g_ViewProjection;
    float4 g_Params;
};

cbuffer GpuDrivenMaterialConstants : register(b1)
{
    float4 g_BaseColorFactor;
    float4 g_PBRParams; // x=metallic, y=roughness, z=AO, w=emissiveIntensity
    float4 g_EmissiveColor;
    float4 g_NormalParams;
};

struct GpuInstanceData
{
    row_major float4x4 World;
    row_major float4x4 NormalMatrix;
    float4 BaseColor;
    float4 Bounds;
    uint4 Meta;
};

StructuredBuffer<GpuInstanceData> g_Instances : register(t0);
SamplerState g_GpuDrivenSampler : register(s0);

struct VSInput
{
    float3 Position : POSITION;
    float3 Normal   : NORMAL;
    float2 UV       : TEXCOORD;
    float4 Tangent  : TANGENT;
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
};

PSInput VSMain(VSInput input, uint instanceID : SV_InstanceID)
{
    const GpuInstanceData instance = g_Instances[instanceID];
    const float4 worldPos = mul(float4(input.Position, 1.0f), instance.World);
    PSInput output;
    output.Position = mul(worldPos, g_ViewProjection);
    output.Normal = normalize(mul(float4(input.Normal, 0.0f), instance.NormalMatrix).xyz);
    output.Tangent = normalize(mul(float4(input.Tangent.xyz, 0.0f), instance.NormalMatrix).xyz);
    output.Bitangent = cross(output.Normal, output.Tangent) * input.Tangent.w;
    output.UV = input.UV;
    output.Color = input.Color * instance.BaseColor;
    return output;
}

struct GBufferOutput
{
    float4 AlbedoMetallic : SV_Target0;
    float4 NormalRoughness : SV_Target1;
    float4 EmissiveAO      : SV_Target2;
};

GBufferOutput GBufferPSMain(PSInput input)
{
    const float3 N = normalize(input.Normal);
    GBufferOutput output;
    output.AlbedoMetallic = float4(
        g_BaseColorFactor.rgb * input.Color.rgb,
        saturate(g_PBRParams.x));
    output.NormalRoughness = float4(N, clamp(g_PBRParams.y, 0.045f, 1.0f));
    output.EmissiveAO = float4(
        g_EmissiveColor.rgb * g_PBRParams.w,
        saturate(g_PBRParams.z));
    return output;
}
