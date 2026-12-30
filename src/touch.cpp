#include "touch.h"

#include <imgui_internal.h>

#include <algorithm>
#include <cmath>

namespace tagwerk
{
    namespace
    {
        constexpr float kSlack = 9;       // so weit darf der Finger beim Tippen wackeln
        constexpr double kLongPress = .4; // danach zieht der Finger, statt zu scrollen

        // Das Fenster unter dem Finger, das sich in diese Richtung noch bewegen lässt
        ImGuiWindow* scrollable(ImGuiWindow* window, ImVec2 by)
        {
            ImGuiWindow* any = nullptr;
            for (ImGuiWindow* w = window; w; w = w->ParentWindow)
            {
                const bool sideways = std::abs(by.x) > std::abs(by.y);
                const float most = sideways ? w->ScrollMax.x : w->ScrollMax.y;
                const float now = sideways ? w->Scroll.x : w->Scroll.y;
                const float d = sideways ? by.x : by.y;
                if (most > 0)
                {
                    if (!any)
                        any = w;
                    if (d < 0 ? now < most : now > 0)
                        return w;
                }
                if (!(w->Flags & ImGuiWindowFlags_ChildWindow) || (w->Flags & ImGuiWindowFlags_Popup))
                    break;
            }
            return any;
        }
    }

    void Touch::down(ImVec2 at)
    {
        ImGuiIO& io = ImGui::GetIO();
        const bool rolling = m_speed.x != 0 || m_speed.y != 0;
        m_speed = m_todo = {};
        m_start = m_last = at;
        m_since = ImGui::GetTime();
        m_state = rolling ? State::Scroll : State::Waiting; // der Finger hält nur die Liste an
        io.AddMouseSourceEvent(ImGuiMouseSource_TouchScreen);
        io.AddMousePosEvent(at.x, at.y);
    }

    void Touch::move(ImVec2 at)
    {
        ImGuiIO& io = ImGui::GetIO();
        const ImVec2 all{at.x - m_start.x, at.y - m_start.y};
        if (m_state == State::Waiting && std::max(std::abs(all.x), std::abs(all.y)) > kSlack)
        {
            const ImGuiContext& g = *ImGui::GetCurrentContext();
            const bool sideways = std::abs(all.x) > std::abs(all.y);
            ImGuiWindow* w = scrollable(g.HoveredWindow, all);
            if (w && !(sideways && g.HoveredId != 0)) // zur Seite über einem Regler: der Regler ist gemeint
            {
                m_state = State::Scroll;
                m_window = w->ID;
            }
            else
            {
                m_state = State::Press;
                io.AddMouseButtonEvent(0, true); // Maus steht noch am Anfang
            }
        }
        if (m_state == State::Scroll)
        {
            m_todo.x += at.x - m_last.x;
            m_todo.y += at.y - m_last.y;
        }
        else if (m_state == State::Press)
            io.AddMousePosEvent(at.x, at.y);
        m_last = at;
    }

    void Touch::up()
    {
        ImGuiIO& io = ImGui::GetIO();
        if (m_state == State::Waiting)
        {
            m_tap = m_start;
            m_tapped = true;
            io.AddMouseButtonEvent(0, true);
        }
        if (m_state == State::Waiting || m_state == State::Press)
            io.AddMouseButtonEvent(0, false);
        if (m_state != State::Scroll)
            m_speed = {};
        io.AddMousePosEvent(-FLT_MAX, -FLT_MAX); // kein Finger, nichts hervorheben
        m_state = State::None;
    }

    void Touch::cancel()
    {
        if (m_state == State::Press)
            ImGui::GetIO().AddMouseButtonEvent(0, false);
        ImGui::GetIO().AddMousePosEvent(-FLT_MAX, -FLT_MAX);
        m_state = State::None;
        m_speed = m_todo = {};
    }

    void Touch::keepVisible(float bottom)
    {
        m_bottom = bottom;
        m_keep = 4; // das Fenster muss erst kleiner geworden sein
    }

    void Touch::frame()
    {
        const float dt = std::max(ImGui::GetIO().DeltaTime, .001f);
        if (m_state == State::Waiting && ImGui::GetTime() - m_since > kLongPress)
        {
            m_state = State::Press;
            ImGui::GetIO().AddMouseButtonEvent(0, true);
        }
        if (m_state == State::Scroll)
        {
            const float mix = std::min(1.f, dt * 20);
            m_speed.x += (m_todo.x / dt - m_speed.x) * mix;
            m_speed.y += (m_todo.y / dt - m_speed.y) * mix;
        }
        else if (m_speed.x != 0 || m_speed.y != 0) // Finger ist weg: ausrollen
        {
            m_todo = {m_speed.x * dt, m_speed.y * dt};
            const float slower = std::exp(-dt * 4);
            m_speed = {m_speed.x * slower, m_speed.y * slower};
            if (std::abs(m_speed.x) + std::abs(m_speed.y) < 25)
                m_speed = {};
        }
        if (ImGuiWindow* w = ImGui::FindWindowByID(m_window); w && (m_todo.x != 0 || m_todo.y != 0))
        {
            if (w->ScrollMax.x > 0 && m_todo.x != 0)
                ImGui::SetScrollX(w, std::clamp(w->Scroll.x - m_todo.x, 0.f, w->ScrollMax.x));
            if (w->ScrollMax.y > 0 && m_todo.y != 0)
                ImGui::SetScrollY(w, std::clamp(w->Scroll.y - m_todo.y, 0.f, w->ScrollMax.y));
        }
        m_todo = {};
        if (m_keep > 0 && --m_keep == 0)
        {
            const float hidden = m_tap.y + 50 - m_bottom;
            ImGuiWindow* w = ImGui::GetCurrentContext()->ActiveIdWindow;
            while (w && w->ScrollMax.y <= 0 && (w->Flags & ImGuiWindowFlags_ChildWindow))
                w = w->ParentWindow;
            if (w && hidden > 0)
                ImGui::SetScrollY(w, w->Scroll.y + hidden);
        }
    }
}
