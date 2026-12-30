#pragma once

#include <string>
#include <string_view>
#include <vector>

#include "Scene/EntityId.h"

namespace Aether::Scene
{
class World;
}

namespace Aether::Gameplay
{

class InventorySystem;

struct CraftIngredient
{
    std::string ItemId;
    uint32_t    Count = 0;
};

// M8-04: data-driven crafting recipe consuming existing inventory items.
struct CraftingRecipe
{
    std::string              Id;
    std::string              Name;
    std::string              Description;
    std::vector<CraftIngredient> Ingredients;
    std::string              OutputId;
    uint32_t                 OutputCount = 1;
};

// Validates and executes recipes against the authoritative InventoryComponent
// and CharacterStatsComponent. Holds no gameplay state of its own.
class CraftingSystem
{
public:
    CraftingSystem();

    void RegisterDefaultRecipes();
    void RegisterRecipe(CraftingRecipe recipe);
    const std::vector<CraftingRecipe>& GetRecipes() const noexcept { return m_recipes; }
    const CraftingRecipe* FindRecipe(std::string_view recipeId) const;

    bool CanCraft(Scene::World& world, Scene::EntityId owner,
                  const InventorySystem& inventory,
                  std::string_view recipeId, std::string* reason = nullptr) const;

    // Atomically removes ingredients and adds the output; both the 20-slot cap
    // and MaxCarryWeight are enforced before any slot is mutated.
    bool Craft(Scene::World& world, Scene::EntityId owner,
               InventorySystem& inventory,
               std::string_view recipeId, std::string* feedback = nullptr) const;

private:
    std::vector<CraftingRecipe> m_recipes;
};

} // namespace Aether::Gameplay
