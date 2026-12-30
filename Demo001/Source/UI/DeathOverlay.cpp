#include "Demo001/Source/UI/DeathOverlay.h"

#include <algorithm>

#include "imgui.h"

namespace Aether::Demo001
{

void DeathOverlay::Draw(UiDataBinding& binding) const
{
    if (!binding.IsDead())
    {
        return;
    }
    const float scale = std::clamp(ImGui::GetIO().DisplaySize.y / 900.0f, 1.0f, 1.6f);
    const ImVec2 display = ImGui::GetIO().DisplaySize;
    ImGui::SetNextWindowPos(ImVec2(0.0f, 0.0f), ImGuiCond_Always);
    ImGui::SetNextWindowSize(display, ImGuiCond_Always);
    ImGui::Begin("##Demo001DeathOverlay", nullptr,
        ImGuiWindowFlags_NoTitleBar | ImGuiWindowFlags_NoResize |
        ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoCollapse |
        ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoBackground);
    ImGui::GetWindowDrawList()->AddRectFilled(
        ImVec2(0.0f, 0.0f), display, IM_COL32(24, 4, 4, 205));

    const ImVec2 cardSize(440.0f * scale, 220.0f * scale);
    ImGui::SetCursorPos(ImVec2(
        std::max(0.0f, (display.x - cardSize.x) * 0.5f),
        std::max(0.0f, (display.y - cardSize.y) * 0.5f)));
    if (ImGui::BeginChild("##Demo001DeathCard", cardSize, ImGuiChildFlags_Border))
    {
        const ImVec2 center = ImGui::GetContentRegionAvail();
        const char* title = "\u4f60\u5df2\u6b7b\u4ea1";
        ImGui::SetCursorPosX((center.x - ImGui::CalcTextSize(title).x) * 0.5f);
        ImGui::TextColored(ImVec4(1.0f, 0.38f, 0.32f, 1.0f), "%s", title);
        ImGui::Spacing();
        ImGui::TextWrapped("%s",
            "\u9965\u997f\u6216\u53e3\u6e34\u5f52\u96f6\u5bfc\u81f4\u751f\u547d\u8017\u5c3d\u3002");
        ImGui::TextWrapped("%s",
            "\u91cd\u7f6e\u540e\uff1a\u751f\u547d/\u4f53\u529b/\u9965\u997f/\u53e3\u6e34\u6062\u590d\u6ee1\u503c\uff0c\u80cc\u5305\u6e05\u7a7a\uff1b\u95e8\u4e0e\u91c7\u96c6\u70b9\u72b6\u6001\u3001\u6e38\u620f\u65f6\u95f4\u4fdd\u7559\u3002");
        ImGui::Spacing();
        const char* label = "\u56de\u5230\u5e84\u56ed\u8d77\u70b9\u91cd\u7f6e (R)";
        ImGui::SetCursorPosX((center.x - ImGui::CalcTextSize(label).x - 28.0f * scale) * 0.5f);
        if (ImGui::Button(label, ImVec2(0.0f, 32.0f * scale)))
        {
            binding.ResetAfterDeath();
        }
    }
    ImGui::EndChild();
    ImGui::End();
}

} // namespace Aether::Demo001
