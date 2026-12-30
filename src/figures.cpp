// Übungsfiguren aus uebungen.py, hier live gezeichnet statt als Video.
#include "figures.h"

#include <algorithm>
#include <cmath>
#include <numbers>
#include <vector>

namespace tagwerk
{
    namespace
    {
        constexpr float G = 960, SH = 150, TH = 155, TO = 190, UA = 110, FA = 105; // Boden und Gliedmaßen
        constexpr float kTop = 285, kBottom = 990, kWorldWidth = 1080;             // sichtbarer Ausschnitt
        constexpr ImU32 kBg = IM_COL32(18, 26, 41, 255);
        constexpr ImU32 kFigure = IM_COL32(237, 240, 245, 255);
        constexpr ImU32 kFar = IM_COL32(128, 140, 163, 255);
        constexpr ImU32 kHot = IM_COL32(255, 115, 82, 255);
        constexpr ImU32 kProp = IM_COL32(61, 79, 107, 255);
        constexpr ImU32 kPack = IM_COL32(69, 158, 153, 255);
        constexpr ImU32 kPocket = IM_COL32(43, 112, 110, 255);
        constexpr ImU32 kFloor = IM_COL32(33, 46, 69, 255);

        struct P
        {
            float x, y;
        };
        using Path = std::vector<P>;

        float mix(float a, float b, float p) { return a + (b - a) * p; }
        float deg(float rad) { return rad * 180 / std::numbers::pi_v<float>; }
        P at(P o, float length, float degrees)
        {
            const float r = degrees * std::numbers::pi_v<float> / 180;
            return {o.x + length * std::cos(r), o.y - length * std::sin(r)};
        }
        // Gelenkpunkt zwischen a und b bei gegebenen Längen
        P joint(P a, P b, float l1, float l2, float side)
        {
            const float dx = b.x - a.x, dy = b.y - a.y;
            const float d = std::max(1e-6f, std::hypot(dx, dy)), k = std::min(d, l1 + l2 - .5f);
            const float x = (l1 * l1 - l2 * l2 + k * k) / (2 * k), h = std::sqrt(std::max(0.f, l1 * l1 - x * x));
            const float ux = dx / d, uy = dy / d;
            return {a.x + ux * x - uy * h * side, a.y + uy * x + ux * h * side};
        }

        struct Canvas
        {
            ImDrawList* list;
            ImVec2 origin;
            float scale;

            ImVec2 map(P p) const { return {origin.x + p.x * scale, origin.y + (p.y - kTop) * scale}; }
            void line(const Path& pts, float w, ImU32 col) const
            {
                for (size_t i = 0; i + 1 < pts.size(); ++i)
                    list->AddLine(map(pts[i]), map(pts[i + 1]), col, w * scale);
                for (const P& p : pts) // runde Enden und Gelenke
                    dot(p, w / 2, col);
            }
            void dot(P p, float r, ImU32 col) const { list->AddCircleFilled(map(p), r * scale, col); }
            void rect(float x, float y, float w, float h, float r, ImU32 col) const
            {
                list->AddRectFilled(map({x, y}), map({x + w, y + h}), col, r * scale);
            }
            void pack(P p) const
            {
                line({{p.x - 20, p.y + 22}, {p.x - 12, p.y}, {p.x + 12, p.y}, {p.x + 20, p.y + 22}}, 9, kPack);
                rect(p.x - 46, p.y + 16, 92, 104, 22, kPack);
                rect(p.x - 30, p.y + 66, 60, 38, 10, kPocket);
            }
        };

        enum Hot : unsigned
        {
            Thigh = 1,
            Torso = 2,
            Back = 4,
            Glute = 8,
            Arm = 16
        };

        void body(const Canvas& c, P hip, P shoulder, P head, const Path& arm, const Path& leg, const Path& foot,
                  unsigned hot, const Path& farLeg = {}, const Path& farFoot = {})
        {
            c.line(farLeg, 38, kFar);
            c.line(farFoot, 26, kFar);
            c.line(leg, 42, kFigure);
            c.line(foot, 27, kFigure);
            c.line({hip, shoulder}, 62, kFigure);
            c.line({shoulder, head}, 26, kFigure);
            c.dot(head, 43, kFigure);
            if (hot & Thigh)
                c.line({leg[0], leg[1]}, 20, kHot);
            if (hot & Torso)
                c.line({hip, shoulder}, 28, kHot);
            if (hot & Back)
                c.line({{mix(hip.x, shoulder.x, .45f), mix(hip.y, shoulder.y, .45f)}, shoulder}, 28, kHot);
            if (hot & Glute)
                c.dot(hip, 21, kHot);
            c.line(arm, 44, kBg); // Kontur, damit sich der Arm vom Rumpf abhebt
            c.line(arm, 31, kFigure);
            if (hot & Arm)
                c.line({arm[0], arm[1]}, 16, kHot);
        }

        void squat(const Canvas& c, float p)
        {
            const P a{600, G - 25}, hip{mix(565, 505, p), mix(G - 322, G - 190, p)}, rear{335, G - 180};
            c.rect(215, G - 160, 170, 20, 6, kProp);
            c.rect(228, G - 142, 14, 142, 0, kProp);
            c.rect(358, G - 142, 14, 142, 0, kProp);
            c.rect(215, G - 330, 14, 190, 0, kProp);
            const P sh = at(hip, TO, mix(86, 74, p)), head = at(sh, 85, mix(86, 78, p)), hand{sh.x + 12, sh.y + 208};
            body(c, hip, sh, head, {sh, joint(sh, hand, UA, FA, 1), hand}, {hip, joint(hip, a, TH, SH, -1), a},
                 {a, {655, G - 14}}, Thigh | Glute, {hip, joint(hip, rear, TH, SH, -1), rear},
                 {rear, {282, G - 174}});
        }

        void pushUp(const Canvas& c, float p)
        {
            const P a{230, G - 48}, hand{700, G - 14};
            const float an = deg(std::asin((a.y - mix(G - 228, G - 92, p)) / 495));
            const P sh = at(a, 495, an);
            body(c, at(a, SH + TH, an), sh, at(sh, 82, an + 4),
                 {sh, joint(sh, hand, UA, FA, 1), hand, {738, G - 13}}, {at(a, SH + TH, an), at(a, SH, an), a},
                 {a, {248, G - 13}}, Back | Arm);
        }

        void row(const Canvas& c, float p)
        {
            const P a{500, G - 25}, hip{425, G - 300}, sh = at(hip, TO, 36);
            const P hand{mix(sh.x + 5, 500, p), mix(sh.y + 210, G - 318, p)};
            c.pack(hand);
            body(c, hip, sh, at(sh, 84, 32), {sh, joint(sh, hand, UA, FA, 1), hand},
                 {hip, joint(hip, a, TH, SH, -1), a}, {a, {556, G - 14}}, Back | Arm);
        }

        void deadlift(const Canvas& c, float p)
        {
            const P a{500, G - 25}, hip{mix(495, 405, p), mix(G - 325, G - 298, p)};
            const P sh = at(hip, TO, mix(86, 17, p));
            const P hand{mix(558, sh.x - 12, p), mix(sh.y + 200, sh.y + 212, p)};
            c.pack(hand);
            body(c, hip, sh, at(sh, 84, mix(86, 20, p)), {sh, joint(sh, hand, UA, FA, 1), hand},
                 {hip, joint(hip, a, TH, SH, -1), a}, {a, {556, G - 14}}, Thigh | Glute);
        }

        void pike(const Canvas& c, float p)
        {
            const P a{285, G - 48}, hand{683, G - 14};
            const float an = mix(63, 50, p);
            const P hip = at(a, SH + TH, an), top = joint(hip, hand, TO, UA + FA - 3, 1);
            const float t0 = deg(std::atan2(-(top.y - hip.y), top.x - hip.x));
            const P sh = at(hip, TO, mix(t0, -38, p));
            body(c, hip, sh, at(sh, 80, mix(t0 - 8, -56, p)),
                 {sh, joint(sh, hand, UA, FA, 1), hand, {721, G - 13}}, {hip, at(a, SH, an), a}, {a, {303, G - 13}},
                 Arm);
        }

        void plank(const Canvas& c, float p)
        {
            const P a{230, G - 48};
            const float an = deg(std::asin((a.y - (G - 134 + 3 * p)) / 495));
            const P hip = at(a, SH + TH, an), sh = at(a, 495, an), elbow{sh.x, G - 20};
            body(c, hip, sh, at(sh, 82, an + 2), {sh, elbow, {elbow.x + 100, G - 17}}, {hip, at(a, SH, an), a},
                 {a, {248, G - 13}}, Torso | Glute);
        }

        struct Motion
        {
            void (*draw)(const Canvas&, float);
            const char* first;
            const char* second;
            int mode; // 0: langsam hin, 1: langsam zurück, 2: halten
        };
        constexpr Motion kMotions[]{{squat, "Runter", "Hoch", 0},    {pushUp, "Runter", "Hoch", 0},
                                    {row, "Ziehen", "Ablassen", 1},  {deadlift, "Runter", "Hoch", 0},
                                    {pike, "Runter", "Hoch", 0},     {plank, "Halten", "Halten", 2}};

        float ease(float x) { return (1 - std::cos(std::numbers::pi_v<float> * std::clamp(x, 0.f, 1.f))) / 2; }
        float phase(float t, int mode)
        {
            if (mode == 2)
                return t < 2 ? ease(t / 2) : 1 - ease((t - 2) / 2);
            const float there = mode == 0 ? 2.f : 1.2f, back = mode == 0 ? 1.2f : 2.f;
            if (t < .6f + there)
                return ease((t - .3f) / there);
            return 1 - ease((t - .6f - there) / back);
        }
    }

    float exerciseHeight(float width) { return width * (kBottom - kTop) / kWorldWidth; }

    void drawExercise(int index, double seconds, float width, bool labels)
    {
        const Motion& m = kMotions[index];
        const float t = float(std::fmod(seconds, 4.0));
        const ImVec2 pos = ImGui::GetCursorScreenPos();
        const Canvas c{ImGui::GetWindowDrawList(), pos, width / kWorldWidth};
        const ImVec2 size{width, (kBottom - kTop) * c.scale};
        const ImVec2 end{pos.x + size.x, pos.y + size.y};
        c.list->AddRectFilled(pos, end, kBg, 10);
        c.list->PushClipRect(pos, end, true);
        c.rect(0, G, kWorldWidth, 8, 0, kFloor);
        m.draw(c, phase(t, m.mode));
        c.list->PopClipRect();

        if (!labels)
            return ImGui::Dummy(size);
        const char* label = t < (m.mode == 0 ? 2.45f : 1.65f) ? m.first : m.second;
        const float fs = ImGui::GetFontSize();
        c.list->AddText(ImGui::GetFont(), fs * 1.4f, {pos.x + 16, pos.y + 12}, kFigure, label);
        const float ly = pos.y + 20 + fs * 2.2f;
        c.list->AddCircleFilled({pos.x + 21, ly}, 5, kHot);
        c.list->AddText({pos.x + 34, ly - fs / 2}, IM_COL32(160, 174, 196, 255), "hier arbeitet der Muskel");
        ImGui::Dummy(size);
    }
}
