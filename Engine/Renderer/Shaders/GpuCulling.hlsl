// Stage 11.8 / 11.9 GPU frustum + distance culling and indirect argument
// generation. Runs as a compute shader over all scene instances and produces:
//   - compact visible instance indices for CPU-driven culling mode
//   - per-mesh-group D3D12_DRAW_INDEXED_ARGUMENTS for GPU-driven indirect draw
//
// Bindings:
//   b0 : CullingConstants (root CBV)
//   t0 : GpuInstanceData structured buffer
//   u0 : VisibleIndices (RWStructuredBuffer<uint>)
//   u1 : VisibleCount (RWByteAddressBuffer, 4-byte atomic counter)
//   u2 : GroupIndirectArgs (RWByteAddressBuffer, 20 bytes per command)
//   u3 : GroupCounts (RWByteAddressBuffer, 4-byte atomic per group)

cbuffer CullingConstants : register(b0)
{
    row_major float4x4 g_ViewProjection;
    float4 g_CameraPosition;
    float4 g_FrustumPlanes[6]; // ax + by + cz + d >= 0 is inside
    float4 g_Params;          // x=maxDistance, y=screenSizeThreshold, z=instanceCount, w=cullingEnabled
    float4 g_Viewport;        // x=width, y=height
};

struct GpuInstanceData
{
    row_major float4x4 World;
    row_major float4x4 NormalMatrix;
    float4 BaseColor;
    float4 Bounds; // xyz = world center, w = bounding radius
    uint4 Meta;    // x=groupIndex, y=indexCount, z=firstIndex, w=vertexCount
};

static const uint kMaxInstancesPerGroup = 256u;
static const uint kIndirectArgsStride = 20u;

StructuredBuffer<GpuInstanceData> g_Instances : register(t0);
RWStructuredBuffer<uint> g_VisibleIndices : register(u0);
RWByteAddressBuffer g_VisibleCount : register(u1);
RWByteAddressBuffer g_GroupIndirectArgs : register(u2);
RWByteAddressBuffer g_GroupCounts : register(u3);

[numthreads(64, 1, 1)]
void CullMain(uint3 threadId : SV_DispatchThreadID)
{
    const uint index = threadId.x;
    const uint instanceCount = (uint)g_Params.z;
    if (index >= instanceCount)
    {
        return;
    }

    const GpuInstanceData instance = g_Instances[index];
    bool visible = g_Params.w > 0.5f;
    if (visible)
    {
        const float3 center = instance.Bounds.xyz;
        const float radius = instance.Bounds.w;
        const float distance = length(center - g_CameraPosition.xyz);
        if (distance - radius > g_Params.x)
        {
            visible = false;
        }
        if (visible)
        {
            [unroll] for (uint plane = 0; plane < 6; ++plane)
            {
                const float4 p = g_FrustumPlanes[plane];
                if (dot(p.xyz, center) + p.w + radius < 0.0f)
                {
                    visible = false;
                    break;
                }
            }
        }
        if (visible && g_Params.y > 0.0f)
        {
            const float4 clip = mul(float4(center, 1.0f), g_ViewProjection);
            const float projectedRadius = radius * 2.0f / max(clip.w, 0.001f);
            if (projectedRadius < g_Params.y)
            {
                visible = false;
            }
        }
    }
    if (!visible)
    {
        return;
    }

    uint slot;
    g_VisibleCount.InterlockedAdd(0, 1u, slot);
    g_VisibleIndices[slot] = index;

    const uint group = min(instance.Meta.x, 63u);
    uint groupSlot;
    g_GroupCounts.InterlockedAdd(group * 4u, 1u, groupSlot);
    if (groupSlot < kMaxInstancesPerGroup)
    {
        const uint baseAddress = group * (kMaxInstancesPerGroup * kIndirectArgsStride) +
                                 groupSlot * kIndirectArgsStride;
        g_GroupIndirectArgs.Store(baseAddress + 0u, instance.Meta.y);
        g_GroupIndirectArgs.Store(baseAddress + 4u, 1u);
        g_GroupIndirectArgs.Store(baseAddress + 8u, instance.Meta.z);
        g_GroupIndirectArgs.Store(baseAddress + 12u, 0u);
        g_GroupIndirectArgs.Store(baseAddress + 16u, 0u);
    }
}
