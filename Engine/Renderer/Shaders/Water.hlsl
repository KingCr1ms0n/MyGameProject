// OW-014 water surface shader: Gerstner normals, shallow/deep tint, shoreline
// foam, screen-space reflection/refraction and underwater color blending.

cbuffer WaterConstants : register(b0)
{
    row_major float4x4 ViewProjection;
    float4 CameraParams;   // xyz = camera position, w = time seconds
    float4 WaterParams;    // x = reflectionStrength, y = refractionStrength, z = foamEnabled, w = shallowDepth
    float4 ColorParams;    // xyz = shallow tint, w = deep blend
    float4 SunParams;      // xyz = direction toward sun, w = intensity
    float4 ScreenParams;   // x = width, y = height, z = waveAnimEnabled, w = underwaterTintStrength
};

Texture2D SceneColor : register(t0);
Texture2D SceneDepth : register(t1);
SamplerState LinearSampler : register(s0);

struct WaterVSIn
{
    float3 Position : POSITION;
    float  Depth    : DEPTH;
    float3 Normal   : NORMAL;
    float  Foam     : FOAM;
    float2 UV       : TEXCOORD;
    float  WaveHeight : WAVEHEIGHT;
    float  Pad      : PAD;
};

struct WaterVSOut
{
    float4 Position     : SV_Position;
    float3 WorldPos     : WORLD_POS;
    float3 Normal       : NORMAL;
    float  Depth        : DEPTH;
    float  Foam         : FOAM;
    float2 UV           : TEXCOORD;
    float  WaveHeight   : WAVEHEIGHT;
};

WaterVSOut VSMain(WaterVSIn input)
{
    WaterVSOut output;
    output.Position = mul(float4(input.Position, 1.0f), ViewProjection);
    output.WorldPos = input.Position;
    output.Normal = normalize(input.Normal);
    output.Depth = input.Depth;
    output.Foam = input.Foam;
    output.UV = input.UV;
    output.WaveHeight = input.WaveHeight;
    return output;
}

// Fullscreen copy pass used by ModernPipeline to seed the Water render target
// with the upstream color buffer before drawing water geometry into it.
struct FullscreenVSOut
{
    float4 Position : SV_Position;
    float2 UV       : TEXCOORD;
};

FullscreenVSOut WaterCopyVS(uint vertexID : SV_VertexID)
{
    FullscreenVSOut output;
    output.UV = float2((vertexID << 1) & 2, vertexID & 2);
    output.Position = float4(output.UV * 2.0f - 1.0f, 0.0f, 1.0f);
    output.UV.y = 1.0f - output.UV.y;
    return output;
}

float4 WaterCopyPS(FullscreenVSOut input) : SV_Target
{
    return SceneColor.Sample(LinearSampler, input.UV);
}

float4 PSMain(WaterVSOut input) : SV_Target
{
    // M7-03: ScreenParams.z >= 1.5 enables the creek flow path on top of the
    // OW-014 baseline (z == 1.0 keeps every Stage 12 golden image identical).
    const bool creekFlow = ScreenParams.z > 1.5f;
    const float2 screenUV = input.Position.xy / max(ScreenParams.xy, float2(1.0f, 1.0f));
    float3 N = normalize(input.Normal);
    float flowRipple = 0.0f;

    if (creekFlow)
    {
        // Downstream flow runs along +X in Demo001; two crossing ripple layers
        // advect at different speeds so the surface reads as moving water.
        const float t = CameraParams.w;
        const float2 flowA = input.WorldPos.xz * float2(2.8f, 1.9f) - float2(t * 2.4f, t * 0.18f);
        const float2 flowB = input.WorldPos.xz * float2(5.6f, 3.7f) - float2(t * 3.8f, -t * 0.42f);
        const float rippleA = sin(flowA.x) * cos(flowA.y);
        const float rippleB = sin(flowB.x + 0.65f * sin(flowB.y));
        const float slopeA = cos(flowA.x) * cos(flowA.y);
        const float slopeB = cos(flowB.x + 0.65f * sin(flowB.y));
        flowRipple = 0.55f * rippleA + 0.45f * rippleB;
        N = normalize(N + float3(-0.11f * slopeA - 0.045f * slopeB,
                                  0.0f,
                                  0.075f * sin(flowA.x) * sin(flowA.y) - 0.035f * slopeB));
    }

    const float3 V = normalize(CameraParams.xyz - input.WorldPos);
    const float ndv = saturate(dot(N, V));
    const float fresnel = 0.04f + 0.96f * pow(1.0f - ndv, 5.0f);

    const float depthTint = saturate(input.Depth / max(WaterParams.w, 0.001f));
    const float3 shallowTint = ColorParams.xyz;
    const float3 deepTint = creekFlow
        ? shallowTint * float3(0.10f, 0.34f, 0.40f) + float3(0.006f, 0.022f, 0.028f)
        : shallowTint * float3(0.15f, 0.32f, 0.55f) + float3(0.01f, 0.03f, 0.08f);
    const float3 bodyColor = lerp(shallowTint, deepTint, depthTint * ColorParams.w);

    // Screen-space refraction: offset by the surface normal to bend the
    // underwater/backdrop color. Strength 0 disables the path entirely.
    const float2 refractUV = clamp(screenUV + N.xz * WaterParams.y * 0.035f,
                                   float2(0.001f, 0.001f), float2(0.999f, 0.999f));
    const float3 refracted = SceneColor.Sample(LinearSampler, refractUV).rgb;
    float3 underwater = lerp(bodyColor,
        lerp(bodyColor, refracted, 0.65f), WaterParams.y * ScreenParams.w);

    if (creekFlow)
    {
        // Shallow edges reveal the pebbled creek bed; deeper centre water
        // carries the green-blue body tint with mild refraction distortion.
        const float bedVisibility = saturate(1.0f - depthTint * 1.15f);
        underwater = lerp(bodyColor, refracted * float3(0.52f, 0.76f, 0.78f),
                          bedVisibility * (0.42f + 0.22f * WaterParams.y));
        underwater += shallowTint * (0.025f + 0.03f * flowRipple);
    }

    // Screen-space reflection approximation blended with a sky-tinted
    // Fresnel term so grazing angles show a distinct reflective response.
    const float2 reflectUV = clamp(screenUV - N.xz * WaterParams.x * 0.045f,
                                   float2(0.001f, 0.001f), float2(0.999f, 0.999f));
    const float3 reflectedScene = SceneColor.Sample(LinearSampler, reflectUV).rgb;
    const float3 skyTint = (creekFlow
        ? float3(0.20f, 0.36f, 0.56f)
        : float3(0.36f, 0.55f, 0.85f)) * (0.6f + 0.4f * max(N.y, 0.0f));
    const float3 reflected = lerp(reflectedScene, skyTint, 0.45f) + reflectedScene * 0.25f;

    const float reflectionWeight = saturate(WaterParams.x * (0.18f + fresnel * 0.82f)) *
        (creekFlow ? 0.62f : 1.0f);
    float3 color = lerp(underwater, reflected, reflectionWeight);

    // Sun specular glint on the animated wave normal.
    const float3 L = normalize(SunParams.xyz);
    const float3 H = normalize(L + V);
    const float spec = pow(saturate(dot(N, H)), 96.0f) * SunParams.w * WaterParams.x;
    color += float3(1.0f, 0.94f, 0.82f) * spec * 0.85f;

    // Shoreline + crest foam from the CPU-computed water vertex attribute.
    float foam = saturate(input.Foam * WaterParams.z);
    if (creekFlow)
    {
        // Thin white-water ribbon along both banks plus advected flow streaks.
        const float shoreBand = saturate(1.0f - input.Depth / 0.14f) *
                                smoothstep(0.0f, 0.03f, input.Depth);
        const float streak = saturate(flowRipple - 0.55f) * 0.18f * saturate(input.Depth * 2.0f);
        foam = saturate(max(foam * 0.30f, shoreBand * 0.42f + streak));
    }
    color = lerp(color, float3(0.86f, 0.92f, 0.95f), foam * (creekFlow ? 0.65f : 0.85f));

    return float4(color, 1.0f);
}
