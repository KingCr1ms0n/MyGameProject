#include "Renderer/Texture/VirtualTexturePhysicalPool.h"

#include <algorithm>

namespace Aether::Renderer
{

bool VirtualTexturePhysicalPool::Initialize(uint32_t slotCount, uint32_t pageSize)
{
    Shutdown();
    if (slotCount == 0u || slotCount > 16384u || pageSize < 16u || pageSize > 2048u)
    {
        return false;
    }

    m_slots.resize(slotCount);
    m_freeSlots.resize(slotCount);
    for (uint32_t i = 0; i < slotCount; ++i)
    {
        // Reverse order so Allocate pops slot 0 first.
        m_freeSlots[slotCount - 1u - i] = i;
    }
    m_slotCount = slotCount;
    m_pageSize = pageSize;
    m_residentCount = 0;
    m_clock = 0;
    m_evictionCount = 0;
    return true;
}

void VirtualTexturePhysicalPool::Shutdown() noexcept
{
    m_slots.clear();
    m_freeSlots.clear();
    m_slotCount = 0;
    m_pageSize = 0;
    m_residentCount = 0;
    m_clock = 0;
    m_evictionCount = 0;
}

uint32_t VirtualTexturePhysicalPool::Allocate()
{
    if (m_slotCount == 0u)
    {
        return kInvalidSlot;
    }

    uint32_t slot = kInvalidSlot;
    if (!m_freeSlots.empty())
    {
        slot = m_freeSlots.back();
        m_freeSlots.pop_back();
    }
    else
    {
        slot = GetEvictionCandidate();
        if (slot == kInvalidSlot)
        {
            return kInvalidSlot;
        }
        ++m_evictionCount;
    }

    Slot& entry = m_slots[slot];
    ++entry.Generation;
    entry.LastUse = ++m_clock;
    entry.InUse = true;
    ++m_residentCount;
    return slot;
}

bool VirtualTexturePhysicalPool::Release(uint32_t slot)
{
    if (slot >= m_slotCount || !m_slots[slot].InUse)
    {
        return false;
    }
    m_slots[slot].InUse = false;
    m_freeSlots.push_back(slot);
    --m_residentCount;
    return true;
}

bool VirtualTexturePhysicalPool::Touch(uint32_t slot)
{
    if (slot >= m_slotCount || !m_slots[slot].InUse)
    {
        return false;
    }
    m_slots[slot].LastUse = ++m_clock;
    return true;
}

uint32_t VirtualTexturePhysicalPool::GetEvictionCandidate() const
{
    if (m_slotCount == 0u || m_residentCount == 0u)
    {
        return kInvalidSlot;
    }

    uint32_t bestSlot = kInvalidSlot;
    uint64_t oldestUse = UINT64_MAX;
    for (uint32_t slot = 0; slot < m_slotCount; ++slot)
    {
        if (m_slots[slot].InUse && m_slots[slot].LastUse < oldestUse)
        {
            oldestUse = m_slots[slot].LastUse;
            bestSlot = slot;
        }
    }
    return bestSlot;
}

uint32_t VirtualTexturePhysicalPool::GetSlotGeneration(uint32_t slot) const
{
    return slot < m_slotCount ? m_slots[slot].Generation : 0u;
}

} // namespace Aether::Renderer
