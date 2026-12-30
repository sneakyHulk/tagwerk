#include "style.h"

#include <imgui.h>

namespace tagwerk
{
    void applyStyle()
    {
        ImGui::StyleColorsDark();
        ImGuiStyle& s = ImGui::GetStyle();
        s.WindowPadding = {18, 14};
        s.FramePadding = {10, 6};
        s.ItemSpacing = {10, 8};
        s.CellPadding = {8, 4};
        s.FrameRounding = s.ChildRounding = s.PopupRounding = 7;
        s.FontSizeBase = 16;
        const ImVec4 surface{.094f, .133f, .208f, 1}, control{.16f, .22f, .33f, 1}, hover{.21f, .29f, .43f, 1};
        s.Colors[ImGuiCol_WindowBg] = {.07f, .10f, .16f, 1};
        s.Colors[ImGuiCol_ChildBg] = {0, 0, 0, 0};
        s.Colors[ImGuiCol_PopupBg] = surface;
        s.Colors[ImGuiCol_Border] = s.Colors[ImGuiCol_Separator] = {.17f, .22f, .32f, 1};
        s.Colors[ImGuiCol_Text] = {.93f, .94f, .96f, 1};
        s.Colors[ImGuiCol_FrameBg] = s.Colors[ImGuiCol_Button] = s.Colors[ImGuiCol_Header] = control;
        s.Colors[ImGuiCol_FrameBgHovered] = s.Colors[ImGuiCol_ButtonHovered] = s.Colors[ImGuiCol_HeaderHovered] = hover;
    }
}
