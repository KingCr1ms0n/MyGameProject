// Stage 12 OW-022: compute-side filtering of the software feedback buffer.
//
// Bindings (root signature built by VirtualTextureRenderer):
//   b0 : FeedbackConstants (root CBV)
//   t0 : StructuredBuffer<uint> raw feedback entries from VTSamplePS
//   u0 : RWStructuredBuffer<uint> resolved entries (zeroed when invalid)
//
// CPU-side VirtualTextureFeedback::Parse performs deduplication, request
// merging and LRU scheduling on the resolved buffer.

cbuffer FeedbackConstants : register(b0)
{
    uint4 g_FeedbackParams; // x=entryCount, y=mipCount, z=rootPageCount, w=pad
};

StructuredBuffer<uint> g_RawFeedback : register(t0);
RWStructuredBuffer<uint> g_ResolvedFeedback : register(u0);

[numthreads(64, 1, 1)]
void FeedbackResolveCS(uint3 threadId : SV_DispatchThreadID)
{
    const uint index = threadId.x;
    if (index >= g_FeedbackParams.x)
    {
        return;
    }

    const uint raw = g_RawFeedback[index];
    const uint mip = (raw >> 24u) & 0xFu;
    const uint status = (raw >> 28u) & 0x7u;
    const uint pageX = raw & 0xFFFu;
    const uint pageY = (raw >> 12u) & 0xFFFu;

    const bool validBit = (raw & 0x80000000u) != 0u;
    const bool validMip = mip < g_FeedbackParams.y;
    const bool validStatus = status <= 2u;
    const uint dim = validMip
        ? (g_FeedbackParams.z << (g_FeedbackParams.y - 1u - mip))
        : 0u;
    const bool validPage = dim > 0u && pageX < dim && pageY < dim;

    g_ResolvedFeedback[index] =
        (validBit && validMip && validStatus && validPage) ? raw : 0u;
}
