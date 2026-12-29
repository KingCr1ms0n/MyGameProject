#include "Renderer/Texture/VirtualTextureFeedback.h"

#include <algorithm>
#include <iterator>
#include <set>

namespace Aether::Renderer
{

uint32_t VirtualTextureFeedback::Encode(
    uint32_t pageX, uint32_t pageY, uint32_t mipLevel,
    VirtualTextureFeedbackStatus status) noexcept
{
    return kValidBit |
           (pageX & kPageXMask) |
           ((pageY & kPageYMask) << 12) |
           ((mipLevel & kMipMask) << 24) |
           ((static_cast<uint32_t>(status) & kStatusMask) << 28);
}

bool VirtualTextureFeedback::Decode(
    uint32_t raw, VirtualPageKey& outKey,
    VirtualTextureFeedbackStatus& outStatus) noexcept
{
    if ((raw & kValidBit) == 0u)
    {
        return false;
    }
    outKey = VirtualPageKey{
        (raw >> 24) & kMipMask,
        raw & kPageXMask,
        (raw >> 12) & kPageYMask
    };
    outStatus = static_cast<VirtualTextureFeedbackStatus>((raw >> 28) & kStatusMask);
    return true;
}

bool VirtualTextureFeedback::Initialize(uint32_t mipCount, uint32_t rootPageCount)
{
    if (mipCount == 0u || mipCount > VirtualTexturePageTable::kMaxMipLevels ||
        rootPageCount == 0u || rootPageCount > 64u)
    {
        Shutdown();
        return false;
    }
    m_mipCount = mipCount;
    m_rootPageCount = rootPageCount;
    return true;
}

void VirtualTextureFeedback::Shutdown() noexcept
{
    m_mipCount = 0u;
    m_rootPageCount = 0u;
}

uint32_t VirtualTextureFeedback::PagesPerRow(uint32_t mipLevel) const noexcept
{
    if (mipLevel >= m_mipCount)
    {
        return 0u;
    }
    return m_rootPageCount << (m_mipCount - 1u - mipLevel);
}

VirtualTextureFeedbackResult VirtualTextureFeedback::Parse(
    const uint32_t* raw, std::size_t count) const
{
    VirtualTextureFeedbackResult result{};
    result.RawEntries = static_cast<uint64_t>(count);
    if (!IsInitialized() || !raw || count == 0u)
    {
        return result;
    }

    std::set<VirtualPageKey> uniqueKeys;
    for (std::size_t i = 0; i < count; ++i)
    {
        VirtualPageKey key{};
        VirtualTextureFeedbackStatus status = VirtualTextureFeedbackStatus::Invalid;
        if (!Decode(raw[i], key, status))
        {
            ++result.InvalidEntries;
            continue;
        }
        ++result.ValidEntries;

        const uint32_t dim = PagesPerRow(key.MipLevel);
        if (dim == 0u || key.X >= dim || key.Y >= dim)
        {
            ++result.InvalidEntries;
            continue;
        }
        if (status != VirtualTextureFeedbackStatus::Request &&
            status != VirtualTextureFeedbackStatus::Locked)
        {
            ++result.DiscardedStatusEntries;
            continue;
        }
        uniqueKeys.insert(key);
    }

    result.Requests.assign(uniqueKeys.begin(), uniqueKeys.end());
    result.UniqueEntries = static_cast<uint64_t>(result.Requests.size());
    return result;
}

std::vector<VirtualPageKey> VirtualTextureFeedback::MergeUnique(
    const std::vector<VirtualPageKey>& a, const std::vector<VirtualPageKey>& b)
{
    std::vector<VirtualPageKey> merged;
    merged.reserve(a.size() + b.size());
    std::set_union(a.begin(), a.end(), b.begin(), b.end(),
                   std::back_inserter(merged));
    return merged;
}

} // namespace Aether::Renderer
