#pragma once

#include <array>
#include <string>

namespace Aether::Scene
{

// Demo001 contract: 20-slot inventory. Pure data component, serialized with
// the owning entity; UI reads this component and never keeps a parallel copy.
struct InventoryItem
{
    std::string Id;
    std::string Name;
    std::string Description;
    std::string Category;
    std::string IconPath;
    uint32_t    Count = 0;
    float       Weight = 0.0f; // per-item weight in kilograms
};

struct InventoryComponent
{
    static constexpr uint32_t kSlotCount = 20;
    std::array<InventoryItem, kSlotCount> Slots{};
    float MaxCarryWeight = 60.0f;
    bool  Enabled = true;
};

} // namespace Aether::Scene
