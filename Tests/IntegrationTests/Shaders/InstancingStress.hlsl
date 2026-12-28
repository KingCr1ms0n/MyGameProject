// OW-012: minimal shader for generic ExecuteIndirect instancing stress test.
// Instances are laid out on a 100x100 NDC grid using SV_InstanceID so pixel
// coverage proves the GPU consumed the indirect InstanceCount command.
struct VSInput
{
    float3 Position : POSITION;
};

struct VSOutput
{
    float4 Position : SV_Position;
    float Shade : TEXCOORD0;
};

VSOutput VSMain(VSInput input, uint instanceId : SV_InstanceID)
{
    VSOutput output;
    const float cell = (float)(instanceId % 10000u);
    const float col = fmod(cell, 100.0f);
    const float row = floor(cell / 100.0f);
    const float2 base = float2(col / 100.0f * 2.0f - 0.99f,
                               row / 100.0f * 2.0f - 0.99f);
    output.Position = float4(base + input.Position.xy * 0.02f, 0.0f, 1.0f);
    output.Shade = frac((float)instanceId * 0.00137f);
    return output;
}

float4 PSMain(VSOutput input) : SV_Target
{
    return float4(0.2f + 0.7f * input.Shade, 0.75f, 0.95f - 0.6f * input.Shade, 1.0f);
}
