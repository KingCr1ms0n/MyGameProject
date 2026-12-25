// Stage 5 directional light shadow depth pass.
// Depth-only pipeline (no pixel shader) writes light-space depth into a
// D32_FLOAT shadow map that PBR.hlsl samples with hardware PCF.
// Uses row-major matrices and row vectors to match Aether::Math::Matrix4x4.

cbuffer ShadowConstants : register(b0)
{
    row_major float4x4 g_ShadowViewProjection;
};

cbuffer ObjectConstants : register(b1)
{
    row_major float4x4 g_Model;
    row_major float4x4 g_NormalMatrix;
    float4 g_BaseColor;
};

struct VSInput
{
    float3 Position : POSITION;
    float3 Normal   : NORMAL;
    float2 UV       : TEXCOORD;
    float4 Tangent  : TANGENT;
    float4 Color    : COLOR;
};

float4 VSMain(VSInput input) : SV_POSITION
{
    const float4 worldPos = mul(float4(input.Position, 1.0f), g_Model);
    return mul(worldPos, g_ShadowViewProjection);
}
