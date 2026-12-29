#pragma once

#include <cstdint>
#include <vector>

namespace Aether::Renderer
{

// Fixed-size pool of physical virtual-texture page slots with LRU residency
// tracking. Slot indices are stable for the lifetime of the pool; a 32-bit
// generation counter is bumped on every allocation so stale page-table entries
// can be detected by comparing generations.
class VirtualTexturePhysicalPool
{
public:
    static constexpr uint32_t kInvalidSlot = 0xFFFFFFFFu;

    bool Initialize(uint32_t slotCount, uint32_t pageSize);
    void Shutdown() noexcept;

    // Returns a free slot, or forcibly evicts the least-recently-used occupied
    // slot when the pool is full. Returns kInvalidSlot when uninitialized.
    uint32_t Allocate();
    // Marks an occupied slot as free again (caller must remove its mapping).
    bool Release(uint32_t slot);
    // Updates the LRU clock for an occupied slot.
    bool Touch(uint32_t slot);

    uint32_t GetEvictionCandidate() const;
    uint32_t GetSlotGeneration(uint32_t slot) const;
    uint32_t GetSlotCount() const noexcept { return m_slotCount; }
    uint32_t GetPageSize() const noexcept { return m_pageSize; }
    uint32_t GetFreeCount() const noexcept { return m_freeSlots.empty() ? 0u : static_cast<uint32_t>(m_freeSlots.size()); }
    uint32_t GetResidentCount() const noexcept { return m_residentCount; }
    uint64_t GetEvictionCount() const noexcept { return m_evictionCount; }
    uint64_t GetClock() const noexcept { return m_clock; }
    bool IsInitialized() const noexcept { return m_slotCount > 0u; }

private:
    struct Slot
    {
        bool InUse = false;
        uint64_t LastUse = 0;
        uint32_t Generation = 0;
    };

    std::vector<Slot> m_slots;
    std::vector<uint32_t> m_freeSlots;
    uint32_t m_slotCount = 0;
    uint32_t m_pageSize = 0;
    uint32_t m_residentCount = 0;
    uint64_t m_clock = 0;
    uint64_t m_evictionCount = 0;
};

} // namespace Aether::Renderer
