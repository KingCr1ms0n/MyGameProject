// Stage 12 OW-022: Virtual Texture page-table sampling and software feedback.
//
// Bindings (root signature built by VirtualTextureRenderer):
//   b0 : VTConstants (root CBV)
//   t0 : StructuredBuffer<uint> page table (flattened mip hierarchy)
//   t1 : Texture2DArray<float4> physical page pool (one array slice per slot)
//   t2 : Texture2D<float4> fallback tile used when no resident page is found
//   u0 : RWByteAddressBuffer software feedback buffer (one uint per cell)
//   s0 : static point clamp sampler
//
// Page-table layout mirrors VirtualTexturePageTable.cpp: coarsest mip (maxMip)
// is stored first with rootPageCount pages per axis; each finer mip doubles the
// axis count.

cbuffer VTConstants : register(b0)
{
    float4 g_VTParams;       // x=rootPageCount, y=mipCount, z=pageSize, w=vtActive
    float4 g_FeedbackParams; // x=feedbackWidth, y=feedbackHeight, z=downsampleScale, w=pad
    float4 g_UVParams;       // x=uvScaleU, y=uvScaleV, z=uvOffsetU, w=uvOffsetV
    uint4 g_VTFlags;         // x=maxMipLevel, y=feedbackWriteMask, z=debugFlags, w=pad
};

StructuredBuffer<uint> g_PageTable : register(t0);
Texture2DArray<float4> g_PhysicalAtlas : register(t1);
Texture2D<float4> g_FallbackTexture : register(t2);
RWByteAddressBuffer g_FeedbackRaw : register(u0);
SamplerState g_VTSampler : register(s0);

struct FullscreenVSOut
{
    float4 Position : SV_POSITION;
    float2 UV       : TEXCOORD;
};

uint PagesPerRow(uint mipLevel)
{
    return (uint)g_VTParams.x << (g_VTFlags.x - mipLevel);
}

uint MipOffset(uint mipLevel)
{
    uint pages = (uint)g_VTParams.x; // coarsest mip
    uint offset = 0u;
    for (uint mip = g_VTFlags.x; mip > mipLevel; --mip)
    {
        offset += pages * pages;
        pages <<= 1u;
    }
    return offset;
}

uint EncodeFeedback(uint2 pageCoord, uint mipLevel, uint status)
{
    return 0x80000000u |
           (pageCoord.x & 0xFFFu) |
           ((pageCoord.y & 0xFFFu) << 12u) |
           ((mipLevel & 0xFu) << 24u) |
           ((status & 0x7u) << 28u);
}

float4 VTSamplePS(FullscreenVSOut input) : SV_Target
{
    const float2 uv = frac(input.UV * g_UVParams.xy + g_UVParams.zw);

    // Select the desired virtual mip from screen-space UV derivatives. One
    // virtual page should cover roughly 16 screen pixels per axis at the
    // requested level; coarser resident ancestors are used as fallback.
    const float footprint = max(length(ddx(uv)), length(ddy(uv)));
    const float virtualTexels =
        (float)((uint)g_VTParams.x << g_VTFlags.x) * max(g_VTParams.z, 1.0f);
    const float lod = log2(max(footprint * virtualTexels / 16.0f, 1.0f));
    const uint requestMip = clamp((uint)ceil(lod), 0u, g_VTFlags.x);
    const uint requestDim = PagesPerRow(requestMip);
    const uint2 requestPage = clamp(
        (uint2)floor(uv * (float)requestDim),
        uint2(0u, 0u), uint2(requestDim - 1u, requestDim - 1u));

    uint slot = 0xFFFFu;
    uint chosenMip = g_VTFlags.x;
    uint chosenDim = PagesPerRow(chosenMip);
    for (uint mip = requestMip; mip <= g_VTFlags.x; ++mip)
    {
        const uint dim = PagesPerRow(mip);
        const uint baseIndex = MipOffset(mip);
        const uint2 pageCoord = clamp(
            (uint2)floor(uv * (float)dim),
            uint2(0u, 0u), uint2(dim - 1u, dim - 1u));
        const uint entry = g_PageTable[baseIndex + pageCoord.y * dim + pageCoord.x];
        if ((entry & 0x4000u) != 0u)
        {
            slot = entry & 0x3FFFu;
            chosenMip = mip;
            chosenDim = dim;
            break;
        }
    }

    float4 color;
    if (slot != 0xFFFFu)
    {
        const float2 localUV = frac(uv * (float)chosenDim);
        color = g_PhysicalAtlas.SampleLevel(
            g_VTSampler, float3(localUV, (float)slot), 0.0f);
    }
    else
    {
        color = g_FallbackTexture.SampleLevel(g_VTSampler, uv, (float)requestMip);
    }

    if (g_VTFlags.y != 0u && g_VTParams.w > 0.5f)
    {
        const uint scale = max((uint)g_FeedbackParams.z, 1u);
        const uint2 pixel = (uint2)input.Position.xy;
        // Exactly one writer per downsampled feedback cell: multiple pixels
        // covering the same cell would otherwise race on the same UAV address
        // and make residency / rendered pixels non-deterministic across runs.
        if ((pixel.x % scale) == 0u && (pixel.y % scale) == 0u)
        {
            const uint2 fbCoord = min(
                pixel / scale,
                uint2((uint)g_FeedbackParams.x - 1u, (uint)g_FeedbackParams.y - 1u));
            const uint status =
                (slot != 0xFFFFu && chosenMip == requestMip) ? 1u : 0u;
            g_FeedbackRaw.Store(
                (fbCoord.y * (uint)g_FeedbackParams.x + fbCoord.x) * 4u,
                EncodeFeedback(requestPage, requestMip, status));
        }
    }
    return color;
}

// Ordinary texture sampling for the opt-out / unsupported-device path.
float4 VTDirectPS(FullscreenVSOut input) : SV_Target
{
    const float2 uv = frac(input.UV * g_UVParams.xy + g_UVParams.zw);
    return g_FallbackTexture.SampleLevel(g_VTSampler, uv, 0.0f);
}
