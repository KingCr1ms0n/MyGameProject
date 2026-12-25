// Stage 5 Environment Map: renders an HDR cubemap as the scene background.
// The view matrix is translation-free so the unit cube stays centered on the
// camera; the cube is scaled up to stay beyond the near plane and drawn first
// with depth testing and depth writing disabled.

cbuffer SkyboxConstants : register(b0)
{
    row_major float4x4 g_ViewProjection;
    float4 g_ExposureTint; // x = exposure, rgb = linear tint
};

TextureCube g_EnvironmentMap : register(t0);
SamplerState g_EnvironmentSampler : register(s0);

struct VSInput
{
    float3 Position : POSITION;
};

struct PSInput
{
    float4 Position  : SV_POSITION;
    float3 Direction : DIRECTION;
};

PSInput VSMain(VSInput input)
{
    PSInput output;
    // Keep the skybox geometry well past the near plane; direction is the
    // unit-cube local position, independent of this scale.
    output.Position = mul(float4(input.Position * 10.0f, 1.0f), g_ViewProjection);
    output.Direction = input.Position;
    return output;
}

float4 PSMain(PSInput input) : SV_TARGET
{
    const float3 radiance = g_EnvironmentMap.SampleLevel(
        g_EnvironmentSampler, normalize(input.Direction), 0.0f).rgb;
    const float3 color = radiance * g_ExposureTint.rgb * g_ExposureTint.x;
    return float4(saturate(color), 1.0f);
}
