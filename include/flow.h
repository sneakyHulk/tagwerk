#pragma once

#include <imgui.h>
#include <imgui_internal.h>

#include <algorithm>

// Dieselben Bedienelemente wie in ImGui, aber sie rücken in die nächste Zeile, wenn sie neben dem letzten keinen Platz haben,
// und werden schmaler, wenn das Fenster zu klein ist.
namespace tagwerk::flow
{
    constexpr float kTwoColumns = 700; // ab dieser Breite stehen zwei Karten nebeneinander

    inline float avail() { return ImGui::GetContentRegionAvail().x; }
    // Popups richten sich nach ihrem Inhalt, dort darf sich der Inhalt nicht nach dem Popup richten.
    inline bool fixed() { return !(ImGui::GetCurrentWindow()->Flags & (ImGuiWindowFlags_Popup | ImGuiWindowFlags_Tooltip)); }

    inline void fit(float width)
    {
        if (fixed() && ImGui::GetCurrentWindow()->DC.IsSameLine && width > avail() + 1)
            ImGui::NewLine();
    }
    // Breite für ein Feld, neben dem noch etwas steht. Ist es zu eng, bekommt das Feld die ganze Zeile.
    inline float rest(float beside) { return avail() - beside >= 150 ? avail() - beside : std::max(60.f, avail()); }

    inline float labelWidth(const char* label)
    {
        const float w = ImGui::CalcTextSize(label, nullptr, true).x;
        return w > 0 ? w + ImGui::GetStyle().ItemInnerSpacing.x : 0;
    }
    inline void field(const char* label)
    {
        if (!fixed())
            return;
        const float width = ImGui::CalcItemWidth(), beside = labelWidth(label);
        fit(width + beside);
        ImGui::SetNextItemWidth(width + beside > avail() + 1 ? std::max(60.f, avail() - beside) : width);
    }

    inline bool Button(const char* label)
    {
        fit(ImGui::CalcTextSize(label, nullptr, true).x + 2 * ImGui::GetStyle().FramePadding.x);
        return ImGui::Button(label);
    }
    inline bool SmallButton(const char* label)
    {
        fit(ImGui::CalcTextSize(label, nullptr, true).x + 2 * ImGui::GetStyle().FramePadding.x);
        return ImGui::SmallButton(label);
    }
    inline bool Checkbox(const char* label, bool* value)
    {
        fit(ImGui::GetFrameHeight() + labelWidth(label));
        return ImGui::Checkbox(label, value);
    }
    inline bool RadioButton(const char* label, bool active)
    {
        fit(ImGui::GetFrameHeight() + labelWidth(label));
        return ImGui::RadioButton(label, active);
    }
    template <class... A>
    bool InputText(const char* label, A&&... a)
    {
        field(label);
        return ImGui::InputText(label, std::forward<A>(a)...);
    }
    template <class... A>
    bool InputTextWithHint(const char* label, A&&... a)
    {
        field(label);
        return ImGui::InputTextWithHint(label, std::forward<A>(a)...);
    }
    template <class... A>
    bool InputDouble(const char* label, A&&... a)
    {
        field(label);
        return ImGui::InputDouble(label, std::forward<A>(a)...);
    }
    template <class... A>
    bool InputInt(const char* label, A&&... a)
    {
        field(label);
        return ImGui::InputInt(label, std::forward<A>(a)...);
    }
    template <class... A>
    bool BeginCombo(const char* label, A&&... a)
    {
        field(label);
        return ImGui::BeginCombo(label, std::forward<A>(a)...);
    }
    // least: so schmal darf der Text neben dem letzten Element umbrechen
    inline void TextUnformatted(const char* text, float least = 0)
    {
        const float width = ImGui::CalcTextSize(text).x;
        fit(least > 0 ? std::min(width, least) : width);
        const bool wrap = fixed() && width > avail() + 1;
        if (wrap)
            ImGui::PushTextWrapPos(0);
        ImGui::TextUnformatted(text);
        if (wrap)
            ImGui::PopTextWrapPos();
    }
    inline void BeginGroup(float least = 170)
    {
        fit(least);
        ImGui::BeginGroup();
    }
    // Eine oder zwei Spalten, je nach Platz
    inline bool columns(const char* id, float two = kTwoColumns, ImGuiTableFlags flags = 0)
    {
        return ImGui::BeginTable(id, avail() < two ? 1 : 2, flags);
    }
}
