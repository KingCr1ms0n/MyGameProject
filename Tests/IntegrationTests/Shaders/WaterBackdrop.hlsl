// OW-014 GPU test backdrop: spatially varying color so screen-space
// reflection/refraction UV offsets produce measurable pixel differences.

struct VSOut
{
    float4 Position : SV_Position;
    float2 UV       : TEXCOORD;
};

VSOut VSMain(uint vertexID : SV_VertexID)
{
    VSOut output;
    const float2 p = float2((float)((vertexID << 1) & 2), (float)(vertexID & 2));
    output.Position = float4(p * 2.0f - 1.0f, 0.0f, 1.0f);
    output.UV = float2(p.x, 1.0f - p.y);
    return output;
}

float4 PSMain(VSOut input) : SV_Target
{
    const float2 uv = input.UV;
    const float checker = fmod(floor(uv.x * 16.0f) + floor(uv.y * 12.0f), 2.0f);
    const float3 sky = lerp(float3(0.10f, 0.22f, 0.42f),
                            float3(0.65f, 0.78f, 0.90f), uv.y);
    const float3 ground = lerp(float3(0.32f, 0.28f, 0.20f),
                               float3(0.12f, 0.20f, 0.14f), uv.y);
    const float3 base = uv.y > 0.45f ? sky : ground;
    const float3 color = base + checker * float3(0.10f, 0.08f, 0.06f);
    return float4(color, 1.0f);
}
