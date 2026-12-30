#include "Gameplay/Crafting/CraftingSystem.h"

#include <algorithm>
#include <array>
#include <string>

#include "Gameplay/Inventory/InventorySystem.h"
#include "Scene/Component/InventoryComponent.h"
#include "Scene/World.h"

namespace Aether::Gameplay
{

namespace
{

constexpr float kWeightEpsilon = 1.0e-4f;
using Slots = std::array<Scene::InventoryItem, Scene::InventoryComponent::kSlotCount>;

float SumWeight(const Slots& slots) noexcept
{
    float total = 0.0f;
    for (const auto& slot : slots)
    {
        if (slot.Count > 0)
        {
            total += static_cast<float>(slot.Count) * slot.Weight;
        }
    }
    return total;
}

uint32_t EmptySlotCount(const Slots& slots) noexcept
{
    uint32_t empty = 0u;
    for (const auto& slot : slots)
    {
        if (slot.Count == 0u)
        {
            ++empty;
        }
    }
    return empty;
}

// Mirrors InventorySystem::RemoveItem's slot order on a working copy.
bool SimulateRemove(Slots& slots, std::string_view itemId, uint32_t count)
{
    uint32_t available = 0u;
    for (const auto& slot : slots)
    {
        if (slot.Id == itemId)
        {
            available += slot.Count;
        }
    }
    if (available < count)
    {
        return false;
    }
    uint32_t remaining = count;
    for (auto& slot : slots)
    {
        if (remaining == 0u) break;
        if (slot.Id != itemId || slot.Count == 0u) continue;
        if (slot.Count <= remaining)
        {
            remaining -= slot.Count;
            slot = Scene::InventoryItem{};
        }
        else
        {
            slot.Count -= remaining;
            remaining = 0u;
        }
    }
    return true;
}

// Mirrors InventorySystem::AddItem's stack-first policy and weight/slot caps.
bool SimulateAdd(Slots& slots, const InventoryItemDef& def, uint32_t count,
                 float maxCarryWeight)
{
    if (def.StackLimit == 0u || count == 0u)
    {
        return false;
    }
    if (SumWeight(slots) + static_cast<float>(count) * def.Weight >
        maxCarryWeight + kWeightEpsilon)
    {
        return false;
    }
    uint32_t stackable = 0u;
    for (const auto& slot : slots)
    {
        if (slot.Id == def.Id && slot.Count > 0u && slot.Count < def.StackLimit)
        {
            stackable += def.StackLimit - slot.Count;
        }
    }
    const uint32_t overflow = count > stackable ? count - stackable : 0u;
    const uint32_t neededSlots = (overflow + def.StackLimit - 1u) / def.StackLimit;
    if (neededSlots > EmptySlotCount(slots))
    {
        return false;
    }

    uint32_t remaining = count;
    for (auto& slot : slots)
    {
        if (remaining == 0u) break;
        if (slot.Count == 0u || slot.Id != def.Id || slot.Count >= def.StackLimit) continue;
        const uint32_t add = std::min(remaining, def.StackLimit - slot.Count);
        slot.Count += add;
        remaining -= add;
    }
    for (auto& slot : slots)
    {
        if (remaining == 0u) break;
        if (slot.Count != 0u) continue;
        const uint32_t add = std::min(remaining, def.StackLimit);
        slot.Id = def.Id;
        slot.Name = def.Name;
        slot.Description = def.Description;
        slot.Category = def.Category;
        slot.IconPath = def.IconPath;
        slot.Weight = def.Weight;
        slot.Count = add;
        remaining -= add;
    }
    return remaining == 0u;
}

bool CanApply(const Scene::InventoryComponent& inventory,
              const InventorySystem& items, const CraftingRecipe& recipe,
              std::string* reason)
{
    const InventoryItemDef* outputDef = items.FindDef(recipe.OutputId);
    if (outputDef == nullptr || recipe.OutputCount == 0u)
    {
        if (reason) *reason = "\u914d\u65b9\u4ea7\u7269\u672a\u6ce8\u518c";
        return false;
    }
    Slots working = inventory.Slots;
    for (const CraftIngredient& ingredient : recipe.Ingredients)
    {
        if (!SimulateRemove(working, ingredient.ItemId, ingredient.Count))
        {
            if (reason) *reason = "\u6750\u6599\u4e0d\u8db3";
            return false;
        }
    }
    if (!SimulateAdd(working, *outputDef, recipe.OutputCount, inventory.MaxCarryWeight))
    {
        if (reason) *reason = "\u80cc\u5305\u69fd\u4f4d\u6216\u8d1f\u91cd\u4e0d\u8db3";
        return false;
    }
    return true;
}

} // namespace

CraftingSystem::CraftingSystem()
{
    RegisterDefaultRecipes();
}

void CraftingSystem::RegisterDefaultRecipes()
{
    RegisterRecipe({ "trail_ration", "\u884c\u53e3\u7cae\u914d\u65b9",
        "\u5c06\u91ce\u751f\u6d46\u679c\u4e0e\u836f\u8349\u538b\u5236\u6210\u4fbf\u643a\u8865\u7ed9\u54c1\u3002",
        { { "berry", 2u }, { "herb", 1u } }, "trail_ration", 1u });
    RegisterRecipe({ "improvised_tool", "\u7b80\u6613\u5de5\u5177\u914d\u65b9",
        "\u7528\u6728\u6599\u4e0e\u77f3\u5757\u7ed1\u624e\u4e00\u4ef6\u6743\u5b9c\u5de5\u5177\u3002",
        { { "wood", 2u }, { "stone", 1u } }, "improvised_tool", 1u });
    RegisterRecipe({ "herbal_tonic", "\u836f\u8349\u996e\u54c1\u914d\u65b9",
        "\u4ee5\u836f\u8349\u548c\u6d46\u679c\u8c03\u5236\u53ef\u643a\u5e26\u7684\u89e3\u6e34\u996e\u54c1\u3002",
        { { "herb", 2u }, { "berry", 1u } }, "herbal_tonic", 1u });
}

void CraftingSystem::RegisterRecipe(CraftingRecipe recipe)
{
    if (recipe.Id.empty()) return;
    for (auto& existing : m_recipes)
    {
        if (existing.Id == recipe.Id)
        {
            existing = std::move(recipe);
            return;
        }
    }
    m_recipes.push_back(std::move(recipe));
}

const CraftingRecipe* CraftingSystem::FindRecipe(std::string_view recipeId) const
{
    for (const auto& recipe : m_recipes)
    {
        if (recipe.Id == recipeId)
        {
            return &recipe;
        }
    }
    return nullptr;
}

bool CraftingSystem::CanCraft(Scene::World& world, Scene::EntityId owner,
                              const InventorySystem& inventory,
                              std::string_view recipeId, std::string* reason) const
{
    const CraftingRecipe* recipe = FindRecipe(recipeId);
    if (recipe == nullptr)
    {
        if (reason) *reason = "\u672a\u77e5\u914d\u65b9";
        return false;
    }
    const auto* inv = world.GetComponent<Scene::InventoryComponent>(owner);
    if (!world.IsAlive(owner) || inv == nullptr || !inv->Enabled)
    {
        if (reason) *reason = "\u80cc\u5305\u4e0d\u53ef\u7528";
        return false;
    }
    return CanApply(*inv, inventory, *recipe, reason);
}

bool CraftingSystem::Craft(Scene::World& world, Scene::EntityId owner,
                           InventorySystem& inventory,
                           std::string_view recipeId, std::string* feedback) const
{
    std::string reason;
    if (!CanCraft(world, owner, inventory, recipeId, &reason))
    {
        if (feedback) *feedback = "\u5236\u4f5c\u5931\u8d25\uff1a" + reason;
        return false;
    }
    const CraftingRecipe* recipe = FindRecipe(recipeId);
    const InventoryItemDef* outputDef = inventory.FindDef(recipe->OutputId);
    for (const CraftIngredient& ingredient : recipe->Ingredients)
    {
        inventory.RemoveItem(world, owner, ingredient.ItemId, ingredient.Count);
    }
    inventory.AddItem(world, owner, outputDef->Id, recipe->OutputCount);
    if (feedback)
    {
        *feedback = "\u5236\u4f5c\u5b8c\u6210\uff1a" + outputDef->Name +
            (recipe->OutputCount > 1u
                ? " x" + std::to_string(recipe->OutputCount) : "");
    }
    return true;
}

} // namespace Aether::Gameplay
