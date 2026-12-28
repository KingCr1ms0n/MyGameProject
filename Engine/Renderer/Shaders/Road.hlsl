// OW-015 road surface shader: conformed ribbon with procedural asphalt/gravel/
// dirt layering, shoulder and blend-to-terrain masks, wear tracks, markings and
// sun lighting. Depth-writing guarantees no interpenetration with the terrain.

cbuffer RoadConstants : register(b0)
{
    row_major float4x4 ViewProjection;
    float4 CameraParams;  // xyz = camera position, w = time seconds
    float4 SunParams;     // xyz = direction toward sun, w = intensity
    float4 RoadParams;    // x = materialBlendEnabled, y = shoulderEnabled, z = conformBias, w = tileMeters
    float4 FogParams;     // xyz = fog color, w = fog density
};

struct RoadVSIn
{
    float3 Position     : POSITION;
    float  EdgeMask     : EDGEMASK;
    float3 Normal       : NORMAL;
    float  ShoulderMask : SHOULDERMASK;
    float2 UV           : TEXCOORD;
    float  SurfaceType  : SURFACETYPE;
    float  CutFill      : CUTFILL;
};

struct RoadVSOut
{
    float4 Position     : SV_Position;
    float3 WorldPos     : WORLD_POS;
    float3 Normal       : NORMAL;
    float  EdgeMask     : EDGEMASK;
    float  ShoulderMask : SHOULDERMASK;
    float2 UV           : TEXCOORD;
    float  SurfaceType  : SURFACETYPE;
    float  CutFill      : CUTFILL;
};

RoadVSOut VSMain(RoadVSIn input)
{
    RoadVSOut output;
    float3 worldPos = input.Position;
    worldPos.y += RoadParams.z;
    output.Position = mul(float4(worldPos, 1.0f), ViewProjection);
    output.WorldPos = worldPos;
    output.Normal = normalize(input.Normal);
    output.EdgeMask = input.EdgeMask;
    output.ShoulderMask = input.ShoulderMask;
    output.UV = input.UV;
    output.SurfaceType = input.SurfaceType;
    output.CutFill = input.CutFill;
    return output;
}

float Hash21(float2 p)
{
    p = frac(p * float2(123.34f, 456.21f));
    p += dot(p, p + 45.32f);
    return frac(p.x * p.y);
}

float ValueNoise(float2 p)
{
    const float2 i = floor(p);
    const float2 f = frac(p);
    const float2 u = f * f * (3.0f - 2.0f * f);
    const float a = Hash21(i);
    const float b = Hash21(i + float2(1.0f, 0.0f));
    const float c = Hash21(i + float2(0.0f, 1.0f));
    const float d = Hash21(i + float2(1.0f, 1.0f));
    return lerp(lerp(a, b, u.x), lerp(c, d, u.x), u.y);
}

float4 PSMain(RoadVSOut input) : SV_Target
{
    const float blend = saturate(RoadParams.x);
    const float shoulderEnabled = saturate(RoadParams.y);
    const float tile = max(RoadParams.w, 0.5f);
    const float2 uv = input.UV;

    // World-scale procedural aggregate / gravel detail.
    const float fine = ValueNoise(uv * 6.0f);
    const float coarse = ValueNoise(uv * 1.4f);
    const float grain = lerp(coarse, fine, 0.55f);

    const float3 asphalt = float3(0.17f, 0.185f, 0.205f) * (0.78f + 0.42f * grain);
    const float3 gravel = float3(0.38f, 0.34f, 0.28f) * (0.76f + 0.48f * grain);
    const float3 dirt = float3(0.44f, 0.32f, 0.20f) * (0.74f + 0.50f * grain);
    const float3 shoulderColor = float3(0.42f, 0.37f, 0.28f) * (0.72f + 0.52f * grain);
    const float3 terrainColor = float3(0.24f, 0.34f, 0.16f) * (0.78f + 0.44f * coarse);

    const float type = saturate(input.SurfaceType);
    const float3 paved = type < 0.5f
        ? asphalt
        : lerp(gravel, dirt, saturate((type - 0.5f) * 2.0f));

    // Shoulder and blend-to-natural-terrain transition.
    const float shoulderMask = saturate(input.ShoulderMask * shoulderEnabled);
    float3 albedo = lerp(paved, shoulderColor, shoulderMask);
    const float edgeMask = saturate(input.EdgeMask);
    albedo = lerp(albedo, terrainColor, edgeMask * blend);

    // Wheel wear tracks and a faded dashed center marking on paved roads.
    const float lateralMeters = uv.x * tile;
    const float wear = 1.0f - 0.10f * blend * (1.0f - shoulderMask) *
        (1.0f - edgeMask) * exp(-pow((abs(lateralMeters) - 1.35f) / 0.42f, 2.0f));
    albedo *= wear;

    const float dash = step(0.45f, frac(uv.y * 0.125f));
    const float centerLine = (1.0f - smoothstep(0.035f, 0.075f, abs(lateralMeters))) *
        dash * (1.0f - shoulderMask) * (1.0f - edgeMask) *
        (1.0f - saturate(type * 2.0f)) * blend;
    albedo = lerp(albedo, float3(0.78f, 0.76f, 0.66f), centerLine * 0.75f);

    // Cut/fill tint: fill dust and cut bedrock cues.
    const float cutFill = clamp(input.CutFill * 0.25f, -1.0f, 1.0f);
    albedo = lerp(albedo, albedo * float3(0.84f, 0.87f, 0.92f),
        saturate(-cutFill) * blend * (1.0f - edgeMask) * 0.35f);
    albedo = lerp(albedo, albedo * float3(1.06f, 1.02f, 0.94f),
        saturate(cutFill) * blend * (1.0f - edgeMask) * 0.25f);

    const float3 N = normalize(input.Normal);
    const float3 L = normalize(SunParams.xyz);
    const float3 V = normalize(CameraParams.xyz - input.WorldPos);
    const float ndl = max(dot(N, L), 0.0f);
    const float3 H = normalize(L + V);
    const float spec = pow(saturate(dot(N, H)), 24.0f) *
        (1.0f - shoulderMask) * (1.0f - edgeMask) * 0.12f * SunParams.w;
    const float3 lit = albedo * (0.38f + 0.72f * ndl * SunParams.w) +
        float3(1.0f, 0.95f, 0.86f) * spec;

    const float distance = length(CameraParams.xyz - input.WorldPos);
    const float fogFactor = 1.0f - exp(-distance * FogParams.w * 0.0025f);
    const float3 color = lerp(lit, FogParams.xyz, saturate(fogFactor));
    return float4(color, 1.0f);
}
