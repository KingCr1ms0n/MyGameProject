cbuffer Constants : register(b0)
{
    row_major float4x4 ViewProjection;
    float4 Tint;
};

struct VSInput
{
    float3 Position : POSITION;
    float3 Normal : NORMAL;
};

struct VSOutput
{
    float4 Position : SV_POSITION;
    float3 Normal : NORMAL;
};

VSOutput VSMain(VSInput input)
{
    VSOutput output;
    output.Position = mul(float4(input.Position, 1.0f), ViewProjection);
    output.Normal = input.Normal;
    return output;
}

float4 PSMain(VSOutput input) : SV_TARGET
{
    const float3 n = normalize(input.Normal);
    const float3 lightDir = normalize(float3(0.45f, 0.85f, -0.30f));
    const float ndl = saturate(dot(n, lightDir));
    return float4(Tint.rgb * (0.35f + 0.65f * ndl), 1.0f);
}
