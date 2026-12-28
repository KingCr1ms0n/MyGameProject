// OW-015 GPU regression terrain backdrop: analytic heightfield rendered with
// depth write so road/terrain interpenetration is detectable at pixel level.

cbuffer TerrainProbeConstants : register(b0)
{
    row_major float4x4 ViewProjection;
    float4 Params; // x = checker scale, y = terrain brightness
};

struct VSIn
{
    float3 Position : POSITION;
    float3 Normal   : NORMAL;
};

struct VSOut
{
    float4 Position : SV_Position;
    float3 WorldPos : WORLD_POS;
    float3 Normal   : NORMAL;
};

VSOut VSMain(VSIn input)
{
    VSOut output;
    output.Position = mul(float4(input.Position, 1.0f), ViewProjection);
    output.WorldPos = input.Position;
    output.Normal = normalize(input.Normal);
    return output;
}

float4 PSMain(VSOut input) : SV_Target
{
    const float3 N = normalize(input.Normal);
    const float3 L = normalize(float3(0.45f, 0.82f, 0.35f));
    const float ndl = max(dot(N, L), 0.0f);
    const float checker = fmod(floor(input.WorldPos.x / 4.0f) +
                              floor(input.WorldPos.z / 4.0f), 2.0f);
    const float3 grass = float3(0.20f, 0.56f, 0.18f) * (0.85f + 0.30f * checker);
    const float3 color = grass * (0.45f + 0.65f * ndl) * Params.y;
    return float4(color, 1.0f);
}
