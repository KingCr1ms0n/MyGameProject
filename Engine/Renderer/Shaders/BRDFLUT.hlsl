// Stage 5 BRDF LUT: precomputes the second split-sum integral of the specular
// environment BRDF:
//   A(NoV, roughness) = E[ (1 - Fc) * G * VdotH / (NdotH * NoV) ]
//   B(NoV, roughness) = E[ Fc * G * VdotH / (NdotH * NoV) ]
// so that runtime evaluation is simply F0 * A + B.
//
// Output (R16G16B16A16_FLOAT): R = A (scale), G = B (bias).
// UV.x = NoV in [0,1], UV.y = roughness in [0,1] (row 0 = top of texture).

static const float PI = 3.14159265359f;
static const uint LUT_SIZE = 256u;
static const uint SAMPLE_COUNT = 128u;

struct VSOutput
{
    float4 Position : SV_POSITION;
};

VSOutput VSMain(uint vertexID : SV_VertexID)
{
    VSOutput output;
    const float2 xy = float2((vertexID << 1) & 2u, vertexID & 2u) * 2.0f - 1.0f;
    output.Position = float4(xy, 0.0f, 1.0f);
    return output;
}

// Van der Corput radical inverse in base 2 (Hammersley low-discrepancy sequence).
float RadicalInverse_VdC(uint bits)
{
    bits = (bits << 16u) | (bits >> 16u);
    bits = ((bits & 0x55555555u) << 1u) | ((bits & 0xAAAAAAAAu) >> 1u);
    bits = ((bits & 0x33333333u) << 2u) | ((bits & 0xCCCCCCCCu) >> 2u);
    bits = ((bits & 0x0F0F0F0Fu) << 4u) | ((bits & 0xF0F0F0F0u) >> 4u);
    bits = ((bits & 0x00FF00FFu) << 8u) | ((bits & 0xFF00FF00u) >> 8u);
    return float(bits) * 2.3283064365386963e-10f;
}

float2 Hammersley(uint index, uint sampleCount)
{
    return float2(float(index) / float(sampleCount), RadicalInverse_VdC(index));
}

// GGX / Trowbridge-Reitz importance sample with alpha = roughness^2.
float3 ImportanceSampleGGX(float2 xi, float roughness)
{
    const float a = roughness * roughness;
    const float a2 = a * a;
    const float phi = 2.0f * PI * xi.x;
    const float cosTheta = sqrt(
        (1.0f - xi.y) / max(1.0f + (a2 - 1.0f) * xi.y, 1e-5f));
    const float sinTheta = sqrt(max(0.0f, 1.0f - cosTheta * cosTheta));
    return float3(sinTheta * cos(phi), sinTheta * sin(phi), cosTheta);
}

// Schlick-GGX geometry term for the IBL split-sum integral (k = roughness^2 / 2).
float GeometrySchlickGGX(float NdotX, float roughness)
{
    const float k = (roughness * roughness) * 0.5f;
    return NdotX / max(NdotX * (1.0f - k) + k, 1e-5f);
}

float4 PSMain(VSOutput input) : SV_TARGET
{
    const float2 uv = input.Position.xy / float(LUT_SIZE);
    const float NoV = clamp(uv.x, 0.001f, 1.0f);
    const float roughness = clamp(uv.y, 0.045f, 1.0f);

    // Integration space: N = (0,0,1), V lies in the XZ plane.
    const float3 N = float3(0.0f, 0.0f, 1.0f);
    const float3 V = float3(sqrt(max(0.0f, 1.0f - NoV * NoV)), 0.0f, NoV);

    float scale = 0.0f;
    float bias = 0.0f;
    for (uint i = 0u; i < SAMPLE_COUNT; ++i)
    {
        const float3 H = ImportanceSampleGGX(Hammersley(i, SAMPLE_COUNT), roughness);
        const float3 L = 2.0f * dot(V, H) * H - V;

        const float NdotL = saturate(L.z);
        const float NdotH = saturate(H.z);
        const float VdotH = saturate(dot(V, H));
        if (NdotL > 0.0f)
        {
            const float G = GeometrySchlickGGX(NoV, roughness) *
                            GeometrySchlickGGX(NdotL, roughness);
            const float GVis = (G * VdotH) / max(NdotH * NoV, 1e-5f);
            const float Fc = pow(1.0f - VdotH, 5.0f);
            scale += (1.0f - Fc) * GVis;
            bias += Fc * GVis;
        }
    }

    return float4(scale / float(SAMPLE_COUNT), bias / float(SAMPLE_COUNT), 0.0f, 1.0f);
}
