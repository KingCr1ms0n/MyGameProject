#include "Demo001/Source/UI/PauseMenu.h"

#include <algorithm>

#include "imgui.h"

namespace Aether::Demo001
{

void PauseMenu::Draw(UiDataBinding& binding)
{
    if (!binding.IsPaused())
    {
        return;
    }

    const float scale = std::clamp(ImGui::GetIO().DisplaySize.y / 900.0f, 1.0f, 1.6f);
    const ImVec2 display = ImGui::GetIO().DisplaySize;
    ImGui::SetNextWindowPos(ImVec2(0.0f, 0.0f), ImGuiCond_Always);
    ImGui::SetNextWindowSize(display, ImGuiCond_Always);
    ImGui::Begin("##Demo001PauseOverlay", nullptr,
        ImGuiWindowFlags_NoTitleBar | ImGuiWindowFlags_NoResize |
        ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoCollapse |
        ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoBackground);
    ImGui::GetWindowDrawList()->AddRectFilled(
        ImVec2(0.0f, 0.0f), display, IM_COL32(8, 10, 16, 165));

    const ImVec2 cardSize(340.0f * scale, 225.0f * scale);
    ImGui::SetCursorPos(ImVec2(
        std::max(0.0f, (display.x - cardSize.x) * 0.5f),
        std::max(0.0f, (display.y - cardSize.y) * 0.5f)));
    if (ImGui::BeginChild("##Demo001PauseCard", cardSize, ImGuiChildFlags_Border))
    {
        const ImVec2 center = ImGui::GetContentRegionAvail();
        ImGui::SetCursorPosX((center.x - ImGui::CalcTextSize("\u6e38\u620f\u5df2\u6682\u505c").x) * 0.5f);
        ImGui::Text("\u6e38\u620f\u5df2\u6682\u505c");
        ImGui::Spacing();
        ImGui::SetCursorPosX((center.x - ImGui::CalcTextSize("Esc \u7ee7\u7eed  |  Tab / I \u80cc\u5305").x) * 0.5f);
        ImGui::TextDisabled("Esc \u7ee7\u7eed  |  Tab / I \u80cc\u5305");
        ImGui::Spacing();
        ImGui::SetCursorPosX((center.x - 140.0f * scale) * 0.5f);
        if (ImGui::Button("\u7ee7\u7eed\u6e38\u620f", ImVec2(140.0f * scale, 0.0f)))
        {
            binding.TogglePause();
        }
        ImGui::Spacing();
        if (ImGui::Button("\u4fdd\u5b58\u8fdb\u5ea6 (F5)", ImVec2(140.0f * scale, 0.0f)))
        {
            binding.SaveProgress();
        }
        ImGui::SameLine();
        if (ImGui::Button("\u5f00\u59cb\u65b0\u6e38\u620f", ImVec2(140.0f * scale, 0.0f)))
        {
            binding.StartNewGame();
        }
    }
    ImGui::EndChild();
    ImGui::End();
}

} // namespace Aether::Demo001
