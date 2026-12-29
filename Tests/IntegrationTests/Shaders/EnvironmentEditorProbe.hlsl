cbuffer Constants : register(b0)
{
    row_major float4x4 ViewProjection;
};

struct VSInput
{
    float3 Position : POSITION;
    float4 Color    : COLOR;
};

struct VSOutput
{
    float4 Position : SV_POSITION;
    float4 Color    : COLOR;
    float  Height   : TEXCOORD0;
};

VSOutput VSMain(VSInput input)
{
    VSOutput output;
    output.Position = mul(float4(input.Position, 1.0f), ViewProjection);
    output.Color = input.Color;
    output.Height = input.Position.y;
    return output;
}

float4 PSMain(VSOutput input) : SV_Target
{
    // Encode height into luminance so top-down orthographic regressions can
    // detect terrain sculpt edits even though Y only maps to depth.
    const float h = saturate((input.Height + 6.0f) / 18.0f);
    return float4(input.Color.rgb * (0.55f + 0.45f * h), 1.0f);
}
