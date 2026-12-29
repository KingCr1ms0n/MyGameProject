// OW-021 GPU linear-blend skinning compute pass.
// CPU updates only pose / bone skinning matrices; vertices are deformed here.
//
// Row-vector convention (v' = v * M, translation in row 3) matches
// Aether::Animation::Skinning.h and Aether::Renderer::Vertex (64 bytes).
//
// Bindings:
//   b0 : SkinningConstants (root CBV)
//   t0 : g_RestVertices   (StructuredBuffer<float4>, 4 float4 per vertex)
//   t1 : g_JointWeights   (StructuredBuffer<float4>, 2 float4 per vertex:
//                          [0] = uint4 joint indices bitcast to float4,
//                          [1] = float4 weights)
//   t2 : g_BoneMatrices   (StructuredBuffer<float4>, 4 float4 per bone = 64 B)
//   u0 : g_OutVertices    (RWStructuredBuffer<float4>, 4 float4 per vertex)
//
// Vertex packing (4 x float4 = 64 bytes):
//   [0] = (Position.x, Position.y, Position.z, Normal.x)
//   [1] = (Normal.y,   Normal.z,   UV.x,       UV.y)
//   [2] = (Tangent.x,  Tangent.y,  Tangent.z,  Tangent.w)
//   [3] = (Color.x,    Color.y,    Color.z,    Color.w)

cbuffer SkinningConstants : register(b0)
{
    uint4 g_Dispatch; // x=vertexOffset, y=boneOffset, z=vertexCount, w=boneCount
};

StructuredBuffer<float4> g_RestVertices : register(t0);
StructuredBuffer<float4> g_JointWeights : register(t1);
StructuredBuffer<float4> g_BoneMatrices : register(t2);
RWStructuredBuffer<float4> g_OutVertices : register(u0);

static const uint kFloatsPerVertex = 4u;
static const uint kFloatsPerBone = 4u;
static const uint kThreadsPerGroup = 64u;

float3 MultiplyPoint(float3 v, uint boneBase)
{
    const float4 m0 = g_BoneMatrices[boneBase + 0u];
    const float4 m1 = g_BoneMatrices[boneBase + 1u];
    const float4 m2 = g_BoneMatrices[boneBase + 2u];
    const float4 m3 = g_BoneMatrices[boneBase + 3u];
    return v.x * m0.xyz + v.y * m1.xyz + v.z * m2.xyz + m3.xyz;
}

float3 MultiplyDirection(float3 v, uint boneBase)
{
    const float4 m0 = g_BoneMatrices[boneBase + 0u];
    const float4 m1 = g_BoneMatrices[boneBase + 1u];
    const float4 m2 = g_BoneMatrices[boneBase + 2u];
    return v.x * m0.xyz + v.y * m1.xyz + v.z * m2.xyz;
}

[numthreads(kThreadsPerGroup, 1, 1)]
void SkinMain(uint3 threadId : SV_DispatchThreadID)
{
    const uint localVertex = threadId.x;
    if (localVertex >= g_Dispatch.z)
    {
        return;
    }

    const uint globalVertex = g_Dispatch.x + localVertex;
    const uint vBase = globalVertex * kFloatsPerVertex;
    const float4 v0 = g_RestVertices[vBase + 0u];
    const float4 v1 = g_RestVertices[vBase + 1u];
    const float4 v2 = g_RestVertices[vBase + 2u];
    const float4 v3 = g_RestVertices[vBase + 3u];

    const float3 position = v0.xyz;
    const float3 normal = float3(v0.w, v1.x, v1.y);
    const float3 tangent = v2.xyz;

    const uint4 joints = asuint(g_JointWeights[globalVertex * 2u + 0u]);
    const float4 weights = g_JointWeights[globalVertex * 2u + 1u];

    float total = weights.x + weights.y + weights.z + weights.w;
    if (total <= 1e-6f)
    {
        g_OutVertices[vBase + 0u] = v0;
        g_OutVertices[vBase + 1u] = v1;
        g_OutVertices[vBase + 2u] = v2;
        g_OutVertices[vBase + 3u] = v3;
        return;
    }
    const float invTotal = 1.0f / total;

    float3 skinnedPosition = float3(0.0f, 0.0f, 0.0f);
    float3 skinnedNormal = float3(0.0f, 0.0f, 0.0f);
    float3 skinnedTangent = float3(0.0f, 0.0f, 0.0f);

    [unroll] for (uint k = 0u; k < 4u; ++k)
    {
        const float weight = weights[k] * invTotal;
        const uint joint = joints[k];
        if (weight <= 1e-6f || joint >= g_Dispatch.w)
        {
            continue;
        }
        const uint boneBase = (g_Dispatch.y + joint) * kFloatsPerBone;
        skinnedPosition += MultiplyPoint(position, boneBase) * weight;
        skinnedNormal += MultiplyDirection(normal, boneBase) * weight;
        skinnedTangent += MultiplyDirection(tangent, boneBase) * weight;
    }

    const float normalLen = length(skinnedNormal);
    const float3 finalNormal = normalLen > 1e-6f
        ? skinnedNormal / normalLen : float3(0.0f, 1.0f, 0.0f);
    const float tangentLen = length(skinnedTangent);
    const float3 finalTangent = tangentLen > 1e-6f
        ? skinnedTangent / tangentLen : float3(1.0f, 0.0f, 0.0f);

    g_OutVertices[vBase + 0u] = float4(skinnedPosition, finalNormal.x);
    g_OutVertices[vBase + 1u] = float4(finalNormal.y, finalNormal.z, v1.z, v1.w);
    g_OutVertices[vBase + 2u] = float4(finalTangent, v2.w);
    g_OutVertices[vBase + 3u] = v3;
}
