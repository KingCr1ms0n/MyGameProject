// OW-011: GPU integration test shader for adjacent terrain chunks at different
// LOD levels. Uses an oblique orthographic camera with an X component so skirt
// walls on X-constant chunk seams have nonzero projected area.
cbuffer CameraParams : register(b0)
{
    float4 Center;
    float4 Right;
    float4 Up;
    float4 Forward;
    float4 Scale;
};

struct VSInput
{
    float3 Position : POSITION;
};

struct VSOutput
{
    float4 Position : SV_Position;
    float Height : TEXCOORD0;
};

VSOutput VSMain(VSInput input)
{
    VSOutput output;
    const float3 p = input.Position - Center.xyz;
    const float x = dot(p, Right.xyz) * Scale.x;
    const float y = dot(p, Up.xyz) * Scale.y;
    const float z = dot(p, Forward.xyz) * Scale.z * 0.5 + 0.5;
    output.Position = float4(x, y, z, 1.0);
    output.Height = input.Position.y;
    return output;
}

float4 PSMain(VSOutput input) : SV_Target
{
    const float h = saturate(input.Height * 0.025 + 0.5);
    return float4(0.18 + 0.62 * h, 0.55 + 0.25 * h, 0.92 - 0.55 * h, 1.0);
}
