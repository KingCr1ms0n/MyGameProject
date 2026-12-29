#pragma once

#include <array>
#include <cstdint>
#include <map>
#include <vector>

#include "Renderer/Texture/VirtualTexturePhysicalPool.h"

namespace Aether::Renderer
{

struct VirtualTextureConfig
{
    // Virtual pages per axis at the coarsest mip level.
    uint32_t RootPageCount = 4u;
    // Number of virtual mip levels (0 = finest, MipCount - 1 = coarsest).
    uint32_t MipCount = 6u;
    // Edge length of one physical page in texels.
    uint32_t PageSize = 128u;
    // Number of slots in the physical page pool.
    uint32_t PhysicalPageCount = 48u;
    // Per-frame residency budget for feedback-driven page loads.
    uint32_t MaxLoadsPerFrame = 4u;
    // Maximum explicit LRU evictions in one call.
    uint32_t MaxEvictionsPerFrame = 8u;
    // Width of the downsampled software feedback grid in pixels.
    uint32_t FeedbackWidth = 64u;
    // Height of the downsampled software feedback grid in pixels.
    uint32_t FeedbackHeight = 64u;

    bool Validate() const noexcept;
    uint32_t GetMaxMipLevel() const noexcept { return MipCount > 0u ? MipCount - 1u : 0u; }
};

// Address of a single virtual page in the mip hierarchy.
struct VirtualPageKey
{
    uint32_t MipLevel = 0;
    uint32_t X = 0;
    uint32_t Y = 0;

    bool operator==(const VirtualPageKey& other) const noexcept
    {
        return MipLevel == other.MipLevel && X == other.X && Y == other.Y;
    }
    // Coarsest mip first so parent pages are resident before their children.
    bool operator<(const VirtualPageKey& other) const noexcept
    {
        if (MipLevel != other.MipLevel) return MipLevel > other.MipLevel;
        if (Y != other.Y) return Y < other.Y;
        return X < other.X;
    }
};

// Packed 32-bit page-table entry consumed by HLSL StructuredBuffer<uint>:
//   bits [0..13]  : physical slot (0..16383)
//   bit  14       : resident flag
//   bits [15..18] : stored mip level
//   bits [19..25] : residency generation tag
//   bits [26..31] : reserved (0)
struct VirtualTexturePageEntry
{
    static constexpr uint32_t kSlotMask = 0x3FFFu;
    static constexpr uint32_t kResidentBit = 0x4000u;

    static uint32_t Pack(uint32_t slot, uint32_t mip, uint32_t generation) noexcept;
    static uint32_t GetSlot(uint32_t packed) noexcept { return packed & kSlotMask; }
    static bool IsResident(uint32_t packed) noexcept { return (packed & kResidentBit) != 0u; }
    static uint32_t GetMip(uint32_t packed) noexcept { return (packed >> 15) & 0xFu; }
    static uint32_t GetGeneration(uint32_t packed) noexcept { return (packed >> 19) & 0x7Fu; }
};

// CPU-side virtual page -> physical slot mapping with LRU eviction. The
// flattened page-table layout matches VirtualTexture.hlsl exactly:
//   index(mip, x, y) = MipOffset(mip) + y * PagesPerRow(mip) + x
// where the coarsest mip is stored first and has RootPageCount pages per axis.
class VirtualTexturePageTable
{
public:
    static constexpr uint32_t kInvalidSlot = VirtualTexturePhysicalPool::kInvalidSlot;
    static constexpr uint32_t kMaxMipLevels = 10u;

    bool Initialize(const VirtualTextureConfig& config, VirtualTexturePhysicalPool& pool);
    void Shutdown() noexcept;
    bool IsInitialized() const noexcept { return m_initialized; }

    uint32_t PagesPerRow(uint32_t mipLevel) const noexcept;
    uint32_t MipOffset(uint32_t mipLevel) const noexcept;
    uint32_t GetTotalEntryCount() const noexcept { return m_totalEntries; }
    uint32_t PageTableIndex(const VirtualPageKey& key) const noexcept;
    bool IsValidKey(const VirtualPageKey& key) const noexcept;

    bool Contains(const VirtualPageKey& key) const;
    uint32_t GetPhysicalSlot(const VirtualPageKey& key) const;
    // Returns true when a new mapping was created; false when already resident
    // (in which case the slot's LRU timestamp is refreshed) or on invalid input.
    bool Map(const VirtualPageKey& key, uint32_t* outEvictedSlot = nullptr,
             uint32_t* outAssignedSlot = nullptr,
             VirtualPageKey* outEvictedKey = nullptr);
    bool Unmap(const VirtualPageKey& key);
    bool Touch(const VirtualPageKey& key);
    // Explicitly evicts up to `count` least-recently-used pages and returns
    // the number evicted.
    uint32_t EvictLeastRecentlyUsed(uint32_t count);
    // Writes the complete flattened page table (mipOffset[0] .. totalEntries)
    // into outEntries; returns the number of entries written.
    uint32_t BuildPageTableEntries(std::vector<uint32_t>& outEntries) const;
    std::vector<VirtualPageKey> GetResidentPages() const;

    uint32_t GetResidentCount() const noexcept { return m_residentCount; }
    uint32_t GetResidentCountAtMip(uint32_t mipLevel) const noexcept;
    uint64_t GetMapCount() const noexcept { return m_mapCount; }
    uint64_t GetEvictionCount() const noexcept { return m_evictionCount; }
    const VirtualTextureConfig& GetConfig() const noexcept { return m_config; }

private:
    VirtualTextureConfig m_config{};
    VirtualTexturePhysicalPool* m_pool = nullptr;
    std::map<VirtualPageKey, uint32_t> m_pageToSlot;
    std::vector<VirtualPageKey> m_slotToPage;
    std::array<uint32_t, kMaxMipLevels> m_mipOffsets{};
    std::array<uint32_t, kMaxMipLevels> m_residentByMip{};
    uint32_t m_totalEntries = 0;
    uint32_t m_residentCount = 0;
    uint64_t m_mapCount = 0;
    uint64_t m_evictionCount = 0;
    bool m_initialized = false;
};

} // namespace Aether::Renderer
