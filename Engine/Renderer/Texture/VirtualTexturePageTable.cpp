#include "Renderer/Texture/VirtualTexturePageTable.h"

#include <algorithm>

namespace Aether::Renderer
{

bool VirtualTextureConfig::Validate() const noexcept
{
    if (RootPageCount < 1u || RootPageCount > 64u ||
        MipCount < 1u || MipCount > VirtualTexturePageTable::kMaxMipLevels ||
        PageSize < 32u || PageSize > 1024u ||
        (PageSize & (PageSize - 1u)) != 0u ||
        PhysicalPageCount < 1u || PhysicalPageCount > 16384u ||
        FeedbackWidth < 1u || FeedbackWidth > 4096u ||
        FeedbackHeight < 1u || FeedbackHeight > 4096u)
    {
        return false;
    }
    // Guard the flattened page table against uint32 overflow.
    const uint64_t scale = static_cast<uint64_t>(RootPageCount) * RootPageCount;
    const uint64_t factor = (1ULL << (2u * MipCount)) - 1ULL;
    return scale * factor / 3ULL <= 1000000ULL;
}

uint32_t VirtualTexturePageEntry::Pack(uint32_t slot, uint32_t mip, uint32_t generation) noexcept
{
    return (slot & kSlotMask) | kResidentBit |
           ((mip & 0xFu) << 15) | ((generation & 0x7Fu) << 19);
}

bool VirtualTexturePageTable::Initialize(
    const VirtualTextureConfig& config, VirtualTexturePhysicalPool& pool)
{
    Shutdown();
    if (!config.Validate() || !pool.IsInitialized() ||
        pool.GetSlotCount() < config.PhysicalPageCount ||
        pool.GetPageSize() != config.PageSize)
    {
        return false;
    }

    m_config = config;
    m_pool = &pool;
    m_mipOffsets.fill(0u);
    m_residentByMip.fill(0u);
    m_slotToPage.assign(pool.GetSlotCount(), VirtualPageKey{ UINT32_MAX, 0u, 0u });

    const uint32_t maxMip = config.GetMaxMipLevel();
    uint32_t runningOffset = 0u;
    for (uint32_t mip = maxMip + 1u; mip-- > 0u;)
    {
        m_mipOffsets[mip] = runningOffset;
        const uint32_t dim = PagesPerRow(mip);
        runningOffset += dim * dim;
    }
    m_totalEntries = runningOffset;
    m_initialized = true;
    return true;
}

void VirtualTexturePageTable::Shutdown() noexcept
{
    m_pageToSlot.clear();
    m_slotToPage.clear();
    m_mipOffsets.fill(0u);
    m_residentByMip.fill(0u);
    m_pool = nullptr;
    m_totalEntries = 0;
    m_residentCount = 0;
    m_mapCount = 0;
    m_evictionCount = 0;
    m_initialized = false;
}

uint32_t VirtualTexturePageTable::PagesPerRow(uint32_t mipLevel) const noexcept
{
    if (mipLevel >= m_config.MipCount)
    {
        return 0u;
    }
    return m_config.RootPageCount << (m_config.GetMaxMipLevel() - mipLevel);
}

uint32_t VirtualTexturePageTable::MipOffset(uint32_t mipLevel) const noexcept
{
    return mipLevel < m_config.MipCount ? m_mipOffsets[mipLevel] : m_totalEntries;
}

uint32_t VirtualTexturePageTable::PageTableIndex(const VirtualPageKey& key) const noexcept
{
    if (!IsValidKey(key))
    {
        return UINT32_MAX;
    }
    const uint32_t dim = PagesPerRow(key.MipLevel);
    return m_mipOffsets[key.MipLevel] + key.Y * dim + key.X;
}

bool VirtualTexturePageTable::IsValidKey(const VirtualPageKey& key) const noexcept
{
    if (!m_initialized || key.MipLevel >= m_config.MipCount)
    {
        return false;
    }
    const uint32_t dim = PagesPerRow(key.MipLevel);
    return key.X < dim && key.Y < dim;
}

bool VirtualTexturePageTable::Contains(const VirtualPageKey& key) const
{
    return m_pageToSlot.find(key) != m_pageToSlot.end();
}

uint32_t VirtualTexturePageTable::GetPhysicalSlot(const VirtualPageKey& key) const
{
    const auto it = m_pageToSlot.find(key);
    return it != m_pageToSlot.end() ? it->second : kInvalidSlot;
}

bool VirtualTexturePageTable::Map(
    const VirtualPageKey& key, uint32_t* outEvictedSlot, uint32_t* outAssignedSlot,
    VirtualPageKey* outEvictedKey)
{
    if (outEvictedSlot) *outEvictedSlot = kInvalidSlot;
    if (outAssignedSlot) *outAssignedSlot = kInvalidSlot;
    if (outEvictedKey) *outEvictedKey = VirtualPageKey{ UINT32_MAX, 0u, 0u };
    if (!IsValidKey(key))
    {
        return false;
    }

    const auto existing = m_pageToSlot.find(key);
    if (existing != m_pageToSlot.end())
    {
        m_pool->Touch(existing->second);
        return false;
    }

    const uint32_t slot = m_pool->Allocate();
    if (slot == kInvalidSlot)
    {
        return false;
    }

    const VirtualPageKey previous = m_slotToPage[slot];
    if (previous.MipLevel != UINT32_MAX)
    {
        m_pageToSlot.erase(previous);
        --m_residentByMip[previous.MipLevel];
        --m_residentCount;
        ++m_evictionCount;
        if (outEvictedSlot) *outEvictedSlot = slot;
        if (outEvictedKey) *outEvictedKey = previous;
    }

    m_pageToSlot[key] = slot;
    m_slotToPage[slot] = key;
    ++m_residentByMip[key.MipLevel];
    ++m_residentCount;
    ++m_mapCount;
    if (outAssignedSlot) *outAssignedSlot = slot;
    return true;
}

bool VirtualTexturePageTable::Unmap(const VirtualPageKey& key)
{
    const auto it = m_pageToSlot.find(key);
    if (it == m_pageToSlot.end())
    {
        return false;
    }
    const uint32_t slot = it->second;
    m_pageToSlot.erase(it);
    m_slotToPage[slot] = VirtualPageKey{ UINT32_MAX, 0u, 0u };
    m_pool->Release(slot);
    --m_residentByMip[key.MipLevel];
    --m_residentCount;
    return true;
}

bool VirtualTexturePageTable::Touch(const VirtualPageKey& key)
{
    const auto it = m_pageToSlot.find(key);
    if (it == m_pageToSlot.end())
    {
        return false;
    }
    return m_pool->Touch(it->second);
}

uint32_t VirtualTexturePageTable::EvictLeastRecentlyUsed(uint32_t count)
{
    uint32_t evicted = 0u;
    for (uint32_t i = 0; i < count && m_residentCount > 0u; ++i)
    {
        const uint32_t slot = m_pool->GetEvictionCandidate();
        if (slot == kInvalidSlot)
        {
            break;
        }
        const VirtualPageKey key = m_slotToPage[slot];
        if (key.MipLevel == UINT32_MAX || !Unmap(key))
        {
            break;
        }
        ++evicted;
        ++m_evictionCount;
    }
    return evicted;
}

uint32_t VirtualTexturePageTable::BuildPageTableEntries(
    std::vector<uint32_t>& outEntries) const
{
    if (!m_initialized)
    {
        outEntries.clear();
        return 0u;
    }
    outEntries.assign(m_totalEntries, 0u);
    for (const auto& [key, slot] : m_pageToSlot)
    {
        const uint32_t index = PageTableIndex(key);
        if (index < outEntries.size())
        {
            outEntries[index] = VirtualTexturePageEntry::Pack(
                slot, key.MipLevel, m_pool->GetSlotGeneration(slot));
        }
    }
    return static_cast<uint32_t>(outEntries.size());
}

std::vector<VirtualPageKey> VirtualTexturePageTable::GetResidentPages() const
{
    std::vector<VirtualPageKey> result;
    result.reserve(m_pageToSlot.size());
    for (const auto& [key, slot] : m_pageToSlot)
    {
        static_cast<void>(slot);
        result.push_back(key);
    }
    return result;
}

uint32_t VirtualTexturePageTable::GetResidentCountAtMip(uint32_t mipLevel) const noexcept
{
    return mipLevel < m_config.MipCount ? m_residentByMip[mipLevel] : 0u;
}

} // namespace Aether::Renderer
