// Stage 4 basic forward lighting shader.
// Uses row-major matrices and row vectors to match Aether::Math::Matrix4x4.

cbuffer FrameConstants : register(b0)
{
    row_major float4x4 g_ViewProjection;
    float4 g_LightDirection; // direction the light travels (toward the scene)
    float4 g_CameraPosition;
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
    float4 Color    : COLOR;
};

struct PSInput
{
    float4 Position : SV_POSITION;
    float3 Normal   : NORMAL;
    float4 Color    : COLOR;
    float3 WorldPos : WORLDPOS;
};

PSInput VSMain(VSInput input)
{
    PSInput output;
    const float4 worldPos = mul(float4(input.Position, 1.0f), g_Model);
    output.Position = mul(worldPos, g_ViewProjection);
    output.WorldPos = worldPos.xyz;
    output.Normal = normalize(mul(float4(input.Normal, 0.0f), g_NormalMatrix).xyz);
    output.Color = input.Color;
    return output;
}

float4 PSMain(PSInput input) : SV_TARGET
{
    const float3 N = normalize(input.Normal);
    const float3 L = normalize(-g_LightDirection.xyz);
    const float ndl = saturate(dot(N, L));
    const float3 albedo = g_BaseColor.rgb * input.Color.rgb;
    const float3 lit = albedo * (0.25f + 0.75f * ndl);
    return float4(lit, g_BaseColor.a * input.Color.a);
}
