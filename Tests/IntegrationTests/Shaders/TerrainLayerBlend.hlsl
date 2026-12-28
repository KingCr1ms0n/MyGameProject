// OW-010: GPU integration test shader for 4-layer terrain splatmap blending.
struct VSInput
{
    float3 Position : POSITION;
    float2 UV : TEXCOORD0;
};

struct VSOutput
{
    float4 Position : SV_Position;
    float2 UV : TEXCOORD0;
};

cbuffer LayerColors : register(b0)
{
    float4 LayerColor[4];
};

Texture2D<float4> SplatWeights : register(t0);
SamplerState SplatSampler : register(s0);

VSOutput VSMain(VSInput input)
{
    VSOutput output;
    output.Position = float4(input.Position, 1.0);
    output.UV = input.UV;
    return output;
}

float4 PSMain(VSOutput input) : SV_Target
{
    float4 w = SplatWeights.Sample(SplatSampler, input.UV);
    float total = max(w.r + w.g + w.b + w.a, 1e-5);
    float4 blended = (LayerColor[0] * w.r + LayerColor[1] * w.g +
                      LayerColor[2] * w.b + LayerColor[3] * w.a) / total;
    return float4(blended.rgb, 1.0);
}
