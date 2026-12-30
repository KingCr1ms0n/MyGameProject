#include "Demo001/Source/UI/HudPanel.h"

#include <algorithm>
#include <string>

#include "imgui.h"

namespace Aether::Demo001
{

namespace
{

float UiScale() noexcept
{
    return std::clamp(ImGui::GetIO().DisplaySize.y / 900.0f, 1.0f, 1.6f);
}

void DrawStatBar(const char* label, float value, float maxValue, ImU32 color, float scale)
{
    const float safeMax = std::max(maxValue, 1.0e-4f);
    const float fraction = std::clamp(value / safeMax, 0.0f, 1.0f);
    ImGui::PushStyleColor(ImGuiCol_PlotHistogram, color);
    ImGui::ProgressBar(fraction, ImVec2(172.0f * scale, 12.0f * scale), "");
    ImGui::PopStyleColor();
    ImGui::SameLine();
    ImGui::TextUnformatted(label);
    ImGui::SameLine();
    ImGui::Text("  %.0f / %.0f", value, maxValue);
}

void DrawBottomCentered(const char* id, const std::string& text, float yFromBottom,
                        ImU32 textColor, float scale)
{
    if (text.empty())
    {
        return;
    }
    const ImVec2 textSize = ImGui::CalcTextSize(text.c_str());
    const ImVec2 display = ImGui::GetIO().DisplaySize;
    const float width = textSize.x + 28.0f * scale;
    const float height = textSize.y + 14.0f * scale;
    ImGui::SetNextWindowPos(
        ImVec2(std::max(0.0f, (display.x - width) * 0.5f),
               std::max(0.0f, display.y - yFromBottom - height)),
        ImGuiCond_Always);
    ImGui::SetNextWindowSize(ImVec2(width, height), ImGuiCond_Always);
    ImGui::Begin(id, nullptr,
        ImGuiWindowFlags_NoTitleBar | ImGuiWindowFlags_NoResize |
        ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoCollapse |
        ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoBringToFrontOnFocus);
    ImGui::SetCursorPos(ImVec2(14.0f * scale, 7.0f * scale));
    ImGui::PushStyleColor(ImGuiCol_Text, textColor);
    ImGui::TextUnformatted(text.c_str());
    ImGui::PopStyleColor();
    ImGui::End();
}

} // namespace

void HudPanel::Draw(const UiDataBinding& binding) const
{
    const float scale = UiScale();
    const UiDataBinding::HudSnapshot hud = binding.ReadHud();
    const UiDataBinding::InteractionPromptView prompt = binding.ReadInteractionPrompt();

    ImGui::SetNextWindowPos(ImVec2(16.0f * scale, 16.0f * scale), ImGuiCond_Always);
    ImGui::SetNextWindowSize(ImVec2(320.0f * scale, 0.0f), ImGuiCond_FirstUseEver);
    ImGui::Begin("##Demo001Hud", nullptr,
        ImGuiWindowFlags_NoTitleBar | ImGuiWindowFlags_NoResize |
        ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoCollapse |
        ImGuiWindowFlags_NoScrollbar);

    ImGui::TextUnformatted("Aether Demo001 \u2014 \u5e84\u56ed\u751f\u5b58");
    ImGui::Separator();
    if (hud.HasStats)
    {
        DrawStatBar("\u751f\u547d\u503c", hud.Health, hud.MaxHealth,
            IM_COL32(220, 70, 70, 255), scale);
        DrawStatBar("\u4f53\u529b", hud.Stamina, hud.MaxStamina,
            IM_COL32(235, 190, 70, 255), scale);
        DrawStatBar("\u9965\u997f\u5ea6", hud.Hunger, hud.MaxHunger,
            IM_COL32(150, 200, 90, 255), scale);
        DrawStatBar("\u53e3\u6e34\u5ea6", hud.Thirst, hud.MaxThirst,
            IM_COL32(90, 175, 230, 255), scale);
        ImGui::Separator();
        ImGui::Text("\u79fb\u52a8\u901f\u5ea6 %.2f m/s   \u8d1f\u91cd %.2f / %.2f kg",
            hud.MovementSpeed, hud.CarryWeight, hud.MaxCarryWeight);
        // M8-04: survival warnings derived directly from the authoritative stats.
        const ImVec4 warning(1.0f, 0.48f, 0.36f, 1.0f);
        if (hud.CarryPenalty)
        {
            ImGui::TextColored(warning, "[%s] %s", "\u8b66\u544a",
                "\u8d1f\u91cd\u8fc7\u9ad8\uff0c\u79fb\u52a8\u901f\u5ea6\u4e0b\u964d");
        }
        if (hud.SprintExhausted)
        {
            ImGui::TextColored(warning, "[%s] %s", "\u8b66\u544a",
                "\u4f53\u529b\u8017\u5c3d\uff0c\u6062\u590d\u81f3 25% \u540e\u53ef\u518d\u5954\u8dd1");
        }
        if (hud.Starving)
        {
            ImGui::TextColored(warning, "[%s] %s", "\u8b66\u544a",
                "\u9965\u997f\u5f52\u96f6\uff0c\u751f\u547d\u6301\u7eed\u4e0b\u964d");
        }
        if (hud.Dehydrated)
        {
            ImGui::TextColored(warning, "[%s] %s", "\u8b66\u544a",
                "\u53e3\u6e34\u5f52\u96f6\uff0c\u751f\u547d\u6301\u7eed\u4e0b\u964d");
        }
    }
    else
    {
        ImGui::TextDisabled("\u672a\u7ed1\u5b9a\u89d2\u8272\u72b6\u6001\u7ec4\u4ef6");
    }
    if (hud.HasTime)
    {
        const std::string clock = UiDataBinding::FormatGameTime(hud);
        ImGui::Text("\u6e38\u620f\u65f6\u95f4 %s", clock.c_str());
        if (hud.Paused)
        {
            ImGui::SameLine();
            ImGui::TextColored(ImVec4(1.0f, 0.8f, 0.35f, 1.0f), "(\u6682\u505c)");
        }
    }
    else
    {
        ImGui::TextDisabled("\u672a\u7ed1\u5b9a\u6e38\u620f\u65f6\u95f4\u7ec4\u4ef6");
    }
    ImGui::End();

    // UI-only toast (result of DropItem / interaction feedback), never gameplay state.
    if (!binding.IsPaused() && !binding.IsInventoryOpen())
    {
        DrawBottomCentered("##Demo001Toast", binding.GetLastNotification(),
            66.0f * scale, IM_COL32(255, 225, 150, 255), scale);
    }

    // Interaction prompt comes exclusively from InteractionSystem::GetCurrentCandidate()->Prompt.
    if (prompt.HasPrompt && !binding.IsPaused() && !binding.IsInventoryOpen())
    {
        DrawBottomCentered("##Demo001Prompt", prompt.Prompt,
            18.0f * scale, IM_COL32(255, 245, 200, 255), scale);
    }
}

} // namespace Aether::Demo001
