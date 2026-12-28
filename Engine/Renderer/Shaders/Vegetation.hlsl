// OW-013: wind sway + LOD crossfade vertex shader for instanced vegetation.
// Consumes the OW-012 176-byte instance buffer plus an OW-013 wind/crossfade
// side buffer so CPU scatter and GPU shading stay in lockstep.
// Bindings:
//   b0 : VegetationParams (root CBV)
//   t0 : VegetationWindData structured buffer, float4 per instance:
//        x = windPhase, y = lodAlpha, z = speciesWindStrength, w = collidable
//   t1 : Instances structured buffer (GpuInstanceData, 176 bytes per instance)

cbuffer VegetationParams : register(b0)
{
    row_major float4x4 ViewProjection;
    float4 SceneParams;   // x=time, y=globalWindStrength, z=windFrequency, w=crossfadeEnabled
    float4 WindDirection; // xyz = normalized direction
    float4 CameraParams;  // xyz = camera position
    float4 Tint;          // rgb = base tint
};

struct GpuInstanceData
{
    row_major float4x4 World;
    row_major float4x4 NormalMatrix;
    float4 BaseColor;
    float4 Bounds;
    uint4 Meta;
};

struct VSInput
{
    float3 Position : POSITION;
};

struct VSOutput
{
    float4 Position : SV_Position;
    float Shade : TEXCOORD0;
};

StructuredBuffer<float4> VegetationWindData : register(t0);
StructuredBuffer<GpuInstanceData> Instances : register(t1);

VSOutput VSMain(VSInput input, uint instanceId : SV_InstanceID)
{
    VSOutput output;
    const float4 wind = VegetationWindData[instanceId];
    const float phase = wind.x;
    const float lodAlpha = wind.y;
    const float speciesStrength = wind.z;
    const float crossfade = SceneParams.w > 0.5f ? lodAlpha : 1.0f;

    float3 local = input.Position;
    local.y *= 0.45f + 0.55f * crossfade;
    const float3 baseWorld = mul(float4(local, 1.0f), Instances[instanceId].World).xyz;

    const float heightFactor = saturate(input.Position.y);
    const float wave = sin(SceneParams.x * SceneParams.z + phase +
        dot(baseWorld.xz, WindDirection.xz) * 0.1f);
    const float amplitude = wave * SceneParams.y * speciesStrength * heightFactor;
    const float3 sway = WindDirection.xyz * amplitude;
    const float3 worldPos = baseWorld + sway;

    output.Position = mul(float4(worldPos, 1.0f), ViewProjection);
    output.Shade = saturate(0.35f + 0.45f * crossfade + amplitude * 0.3f);
    return output;
}

float4 PSMain(VSOutput input) : SV_Target
{
    return float4(Tint.rgb * (0.35f + 0.65f * input.Shade), 1.0f);
}
