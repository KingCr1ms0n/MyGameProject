// Stage 5 IBL: GPU cube-map convolution for diffuse irradiance and
// roughness-partitioned GGX prefiltered specular radiance.
// Draws a full-screen triangle into one cube face / mip at a time.
// Uses row-vector / DirectX cube-face conventions matching EnvironmentMap.

static const float PI = 3.14159265359f;

cbuffer ConvolutionConstants : register(b0)
{
    float4 Params;     // x=faceIndex, y=mipLevel, z=roughness, w=mode (0=irradiance, 1=prefilter)
    float4 Dimensions; // x=targetFaceSize, y=sampleCount, z=maxMipLevel, w=unused
};

TextureCube g_SourceCube : register(t0);
SamplerState g_SourceSampler : register(s0);

struct VSOutput
{
    float4 Position : SV_POSITION;
};

VSOutput VSMain(uint vertexID : SV_VertexID)
{
    VSOutput output;
    const float2 xy = float2((vertexID << 1) & 2, vertexID & 2) * 2.0f - 1.0f;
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

// Matches EnvironmentMap::FaceDirection: u in [-1,1] left->right,
// v in [-1,1] bottom->top of each cube face.
float3 FaceDirection(uint face, float u, float v)
{
    float3 direction;
    if (face == 0u)      direction = float3( 1.0f,  v, -u); // +X
    else if (face == 1u) direction = float3(-1.0f,  v,  u); // -X
    else if (face == 2u) direction = float3( u,  1.0f, -v); // +Y
    else if (face == 3u) direction = float3( u, -1.0f,  v); // -Y
    else if (face == 4u) direction = float3( u,  v,  1.0f); // +Z
    else                 direction = float3(-u,  v, -1.0f); // -Z
    return normalize(direction);
}

void BuildTBN(float3 N, out float3 T, out float3 B)
{
    const float3 helper = abs(N.y) < 0.999f
        ? float3(0.0f, 1.0f, 0.0f)
        : float3(1.0f, 0.0f, 0.0f);
    T = normalize(cross(helper, N));
    B = cross(N, T);
}

// Cosine-weighted hemisphere sample; pdf = cos(theta) / PI.
float3 ImportanceSampleCosine(float2 xi, float3 T, float3 B, float3 N)
{
    const float r = sqrt(xi.x);
    const float phi = 2.0f * PI * xi.y;
    return normalize(
        T * (r * cos(phi)) + B * (r * sin(phi)) +
        N * sqrt(max(0.0f, 1.0f - xi.x)));
}

// GGX / Trowbridge-Reitz importance sample (alpha = roughness^2).
float3 ImportanceSampleGGX(float2 xi, float roughness, float3 T, float3 B, float3 N)
{
    const float a = roughness * roughness;
    const float phi = 2.0f * PI * xi.x;
    const float cosTheta = sqrt(
        (1.0f - xi.y) / max(1.0f + (a * a - 1.0f) * xi.y, 1e-5f));
    const float sinTheta = sqrt(max(0.0f, 1.0f - cosTheta * cosTheta));
    return normalize(
        T * (sinTheta * cos(phi)) + B * (sinTheta * sin(phi)) + N * cosTheta);
}

float4 PSMain(VSOutput input) : SV_TARGET
{
    const float faceSize = max(Dimensions.x, 1.0f);
    const float u = (input.Position.x / faceSize) * 2.0f - 1.0f;
    const float v = 1.0f - (input.Position.y / faceSize) * 2.0f;
    const float3 N = FaceDirection((uint)(Params.x + 0.5f), u, v);
    const uint sampleCount = max((uint)Dimensions.y, 1u);

    float3 T;
    float3 B;
    BuildTBN(N, T, B);

    float3 sum = float3(0.0f, 0.0f, 0.0f);
    float totalWeight = 0.0f;

    if (Params.w < 0.5f)
    {
        // Diffuse irradiance: E(N) = (1/PI) * integral L(w) * cos(theta) dw.
        // Self-normalized cosine importance sampling cancels the PI factor.
        for (uint i = 0u; i < sampleCount; ++i)
        {
            const float3 L = ImportanceSampleCosine(
                Hammersley(i, sampleCount), T, B, N);
            const float NdotL = saturate(dot(N, L));
            sum += g_SourceCube.SampleLevel(g_SourceSampler, L, 0.0f).rgb * NdotL;
            totalWeight += NdotL;
        }
    }
    else
    {
        // Specular prefilter: V == N in convolution space, so R = reflect(-N, H).
        const float roughness = clamp(Params.z, 0.045f, 1.0f);
        for (uint i = 0u; i < sampleCount; ++i)
        {
            const float3 H = ImportanceSampleGGX(
                Hammersley(i, sampleCount), roughness, T, B, N);
            const float3 L = reflect(-N, H);
            const float NdotL = dot(N, L);
            if (NdotL > 0.0f)
            {
                sum += g_SourceCube.SampleLevel(g_SourceSampler, L, 0.0f).rgb * NdotL;
                totalWeight += NdotL;
            }
        }
    }

    return float4(sum / max(totalWeight, 1e-4f), 1.0f);
}
