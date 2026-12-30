#include "Demo001/Source/UI/InventoryPanel.h"

#include <algorithm>
#include <array>
#include <cstdint>
#include <string>

#include "Gameplay/Crafting/CraftingSystem.h"
#include "Gameplay/Inventory/InventorySystem.h"
#include "imgui.h"

namespace Aether::Demo001
{

namespace
{

float UiScale() noexcept
{
    return std::clamp(ImGui::GetIO().DisplaySize.y / 900.0f, 1.0f, 1.6f);
}

// IconPath binding note:
// InventoryItem::IconPath is a relative Content path (e.g.
// "Demo001/Textures/Icon_Apple.png"). To avoid OW-026's ImGui user-texture
// assertion, this build intentionally creates NO custom ImTextureData and does
// NOT call ImGui::RegisterUserTexture; slots display a category-colored swatch
// plus a short text glyph instead. To enable real icons later, load each unique
// IconPath once into an ImTextureData(ImTextureFormat_RGBA32), call
// ImGui::RegisterUserTexture(tex) while the ImGui context is alive, cache the
// tex->GetTexRef() keyed by IconPath, draw with ImGui::ImageButton(id, texRef,
// size), and call ImGui::UnregisterUserTexture(tex) before DestroyContext().
uint32_t CategoryHash(const std::string& category) noexcept
{
    uint32_t hash = 2166136261u;
    for (char c : category)
    {
        hash ^= static_cast<uint8_t>(c);
        hash *= 16777619u;
    }
    return hash;
}

ImVec4 CategoryColor(const std::string& category) noexcept
{
    if (category == "Food") return ImVec4(0.76f, 0.44f, 0.30f, 1.0f);
    if (category == "Tool") return ImVec4(0.42f, 0.58f, 0.78f, 1.0f);
    if (category == "Key")  return ImVec4(0.85f, 0.72f, 0.28f, 1.0f);
    if (category == "Quest") return ImVec4(0.62f, 0.44f, 0.78f, 1.0f);
    constexpr ImVec4 kPalette[] = {
        { 0.35f, 0.62f, 0.52f, 1.0f },
        { 0.62f, 0.52f, 0.42f, 1.0f },
        { 0.48f, 0.62f, 0.36f, 1.0f },
        { 0.58f, 0.45f, 0.62f, 1.0f }
    };
    return kPalette[CategoryHash(category) % std::size(kPalette)];
}

std::string CategoryGlyph(const std::string& category)
{
    if (category == "Food") return "\u98df";
    if (category == "Tool") return "\u5177";
    if (category == "Key")  return "\u94a5";
    if (category == "Quest") return "\u4efb";
    return category.empty() ? "?" : category.substr(0, 1);
}

} // namespace

void InventoryPanel::Draw(UiDataBinding& binding)
{
    if (!binding.IsInventoryOpen())
    {
        m_selectedSlot = -1;
        return;
    }

    const float scale = UiScale();
    const ImVec2 display = ImGui::GetIO().DisplaySize;
    const ImVec2 windowSize(650.0f * scale, 660.0f * scale);
    ImGui::SetNextWindowPos(
        ImVec2(std::max(0.0f, (display.x - windowSize.x) * 0.5f),
               std::max(0.0f, (display.y - windowSize.y) * 0.5f)),
        ImGuiCond_Always);
    ImGui::SetNextWindowSize(windowSize, ImGuiCond_Always);
    if (!ImGui::Begin("\u80cc\u5305 (Tab / I \u5173\u95ed)", nullptr,
            ImGuiWindowFlags_NoResize | ImGuiWindowFlags_NoMove |
            ImGuiWindowFlags_NoCollapse))
    {
        ImGui::End();
        return;
    }

    const UiDataBinding::HudSnapshot hud = binding.ReadHud();
    ImGui::Text("\u89d2\u8272\u72b6\u6001  \u751f\u547d %.0f/%.0f  \u4f53\u529b %.0f/%.0f  \u9965\u997f %.0f/%.0f  \u53e3\u6e34 %.0f/%.0f",
        hud.Health, hud.MaxHealth, hud.Stamina, hud.MaxStamina,
        hud.Hunger, hud.MaxHunger, hud.Thirst, hud.MaxThirst);
    ImGui::Text("\u8d1f\u91cd %.2f / %.2f kg   \u79fb\u52a8\u901f\u5ea6 %.2f m/s   \u6e38\u620f\u65f6\u95f4 %s",
        hud.CarryWeight, hud.MaxCarryWeight, hud.MovementSpeed,
        UiDataBinding::FormatGameTime(hud).c_str());
    ImGui::SameLine();
    if (ImGui::Button("\u5173\u95ed (Tab / I)"))
    {
        binding.SetInventoryOpen(false);
    }
    ImGui::SeparatorText("\u7269\u54c1\u680f (20 \u69fd)");

    // 20 slots mirror InventoryComponent::Slots in index order.
    const auto slots = binding.ReadSlots();
    const Math::Vector3 dropPosition = binding.GetDropPosition();
    for (uint32_t i = 0; i < slots.size(); ++i)
    {
        const auto& slot = slots[i];
        if (i % 4u != 0u)
        {
            ImGui::SameLine();
        }
        ImGui::PushID(static_cast<int>(i));
        ImGui::BeginGroup();
        if (slot.Occupied)
        {
            const std::string glyph = CategoryGlyph(slot.Category);
            ImGui::PushStyleColor(ImGuiCol_Button, CategoryColor(slot.Category));
            if (ImGui::Button(glyph.c_str(), ImVec2(30.0f * scale, 30.0f * scale)))
            {
                m_selectedSlot = static_cast<int>(i);
            }
            ImGui::PopStyleColor();
            ImGui::SameLine();
            ImGui::Text("#%02u  x%u", i + 1u, slot.Count);
            ImGui::TextWrapped("%s", slot.Name.c_str());
            ImGui::TextDisabled("%s", slot.Category.c_str());
            if (ImGui::SmallButton("\u6254\u5f03"))
            {
                if (binding.DropSlot(i, dropPosition))
                {
                    m_selectedSlot = -1;
                }
            }
        }
        else
        {
            ImGui::InvisibleButton("##empty", ImVec2(30.0f * scale, 30.0f * scale));
            ImGui::SameLine();
            ImGui::TextDisabled("#%02u", i + 1u);
            ImGui::TextDisabled("\u7a7a");
        }
        ImGui::EndGroup();
        ImGui::PopID();
    }

    ImGui::Separator();
    if (m_selectedSlot >= 0 &&
        m_selectedSlot < static_cast<int>(slots.size()) &&
        slots[static_cast<std::size_t>(m_selectedSlot)].Occupied)
    {
        const auto& slot = slots[static_cast<std::size_t>(m_selectedSlot)];
        ImGui::Text("\u9009\u4e2d: %s  [\u7c7b\u522b %s]  \u6570\u91cf %u  \u5355\u4ef6\u91cd\u91cf %.2f kg",
            slot.Name.c_str(), slot.Category.c_str(), slot.Count, slot.Weight);
        ImGui::TextWrapped("\u63cf\u8ff0: %s", slot.Description.c_str());
        ImGui::TextDisabled("IconPath: %s", slot.IconPath.empty() ? "(default)" : slot.IconPath.c_str());
        if (slot.Category == "Food")
        {
            ImGui::SameLine();
            if (ImGui::Button("\u4f7f\u7528"))
            {
                binding.UseSlot(static_cast<uint32_t>(m_selectedSlot));
            }
        }
    }
    else
    {
        ImGui::TextDisabled("\u70b9\u51fb\u7269\u54c1\u56fe\u6807\u67e5\u770b\u8be6\u7ec6\u63cf\u8ff0\u4e0e\u56fe\u6807\u8def\u5f84");
    }
    // M8-04: crafting panel consumes existing materials under the same 20-slot
    // and carry-weight rules as the inventory.
    ImGui::SeparatorText("\u5236\u4f5c\u914d\u65b9 (M8-04)");
    if (const auto* crafting = binding.GetCraftingSystem())
    {
        const auto* items = binding.GetInventorySystem();
        if (ImGui::BeginChild("##Demo001CraftList",
                ImVec2(0.0f, 165.0f * scale), ImGuiChildFlags_Border))
        {
            for (const auto& recipe : crafting->GetRecipes())
            {
                ImGui::PushID(recipe.Id.c_str());
                std::string ingredients;
                for (std::size_t i = 0; i < recipe.Ingredients.size(); ++i)
                {
                    if (i > 0) ingredients += " + ";
                    const auto& ing = recipe.Ingredients[i];
                    const auto* def = items ? items->FindDef(ing.ItemId) : nullptr;
                    ingredients += (def ? def->Name : ing.ItemId) + " x" +
                        std::to_string(ing.Count);
                }
                const auto* output = items ? items->FindDef(recipe.OutputId) : nullptr;
                ImGui::Text("%s: %s -> %s x%u",
                    recipe.Name.c_str(), ingredients.c_str(),
                    output ? output->Name.c_str() : recipe.OutputId.c_str(),
                    recipe.OutputCount);
                ImGui::SameLine();
                if (ImGui::SmallButton("\u5236\u4f5c"))
                {
                    binding.CraftRecipe(recipe.Id);
                }
                ImGui::PopID();
            }
        }
        ImGui::EndChild();
    }
    else
    {
        ImGui::TextDisabled("\u672a\u7ed1\u5b9a\u5236\u4f5c\u7cfb\u7edf");
    }
    if (!binding.GetLastNotification().empty())
    {
        ImGui::Separator();
        ImGui::TextWrapped("%s", binding.GetLastNotification().c_str());
    }
    ImGui::End();
}

} // namespace Aether::Demo001
