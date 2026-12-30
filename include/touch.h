#pragma once

#include <imgui.h>

#include <utility>

struct ImGuiWindow;

namespace tagwerk
{
    // Bedienung mit dem Finger. ImGui kennt nur die Maus: Tippen wird zum Klick, Wischen scrollt,
    // Ziehen zur Seite oder nach langem Drücken bewegt Regler und Zeitstrahl.
    class Touch
    {
    public:
        void down(ImVec2 at);
        void move(ImVec2 at);
        void up();
        void cancel();
        void frame();                     // nach ImGui::NewFrame()
        void keepVisible(float bottom);   // Tastatur ist aufgegangen: das getippte Feld über bottom halten
        bool busy() const { return m_state != State::None || m_speed.x != 0 || m_speed.y != 0 || m_keep > 0; }
        bool tapped() { return std::exchange(m_tapped, false); } // seit dem letzten Fragen wurde getippt

    private:
        enum class State { None, Waiting, Press, Scroll };
        State m_state = State::None;
        ImVec2 m_start, m_last, m_todo, m_speed, m_tap;
        double m_since = 0;
        ImGuiID m_window = 0; // wird gerade gescrollt
        bool m_tapped = false;
        int m_keep = 0;
        float m_bottom = 0;
    };
}
