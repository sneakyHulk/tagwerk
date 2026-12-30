#include "flowchart.h"

#include <algorithm>
#include <cmath>
#include <format>
#include <map>
#include <sstream>

namespace tagwerk
{
    namespace
    {
        constexpr float kFont = 14, kPad = 8, kGap = 8, kRowGap = 30;
        constexpr float kAxis = 72, kMinute = 9, kTick = 20; // Zeitstrahl: Breite, Höhe je Minute, Mindestabstand
        constexpr ImU32 kText = IM_COL32(237, 240, 245, 255), kDim = IM_COL32(160, 174, 196, 255);
        constexpr ImU32 kEdge = IM_COL32(112, 132, 166, 255), kSharedEdge = IM_COL32(236, 160, 90, 255);

        struct Box
        {
            float x = 0, y = 0, w = 0, h = 0; // x ist die Mitte
            float width = 0;                  // Platz für den ganzen Teilbaum
        };

        float longestWord(ImFont* font, const std::string& text)
        {
            float w = 0;
            std::istringstream words(text);
            for (std::string s; words >> s;)
                w = std::max(w, font->CalcTextSizeA(kFont, FLT_MAX, 0, s.c_str()).x);
            return w;
        }

        void edge(ImDrawList* list, ImVec2 a, ImVec2 b, ImU32 col, float thickness)
        {
            const float bend = (b.y - a.y) * .5f;
            list->AddBezierCubic(a, {a.x, a.y + bend}, {b.x, b.y - 6 - bend}, {b.x, b.y - 6}, col, thickness);
            list->AddTriangleFilled({b.x - 4, b.y - 7}, {b.x + 4, b.y - 7}, {b.x, b.y}, col);
        }
    }

    void drawFlowchart(const Flow& recipe, std::set<int>& done, ImFont* bold)
    {
        const auto& nodes = recipe.nodes;
        ImFont* regular = ImGui::GetFont();
        std::vector<Box> boxes(nodes.size());
        const auto subText = [&nodes](const FlowNode& n)
        {
            if (n.ingredient())
                return n.amount;
            if (&n == &nodes.back())
                return n.start > 0 ? std::format("nach {} Min.", n.start) : std::string();
            return std::format("{} Min.", n.minutes);
        };

        // Breite von unten nach oben, Kinder stehen in der Liste immer vorher.
        for (size_t i = 0; i < nodes.size(); ++i)
        {
            const FlowNode& n = nodes[i];
            float children = 0;
            for (const int in : n.inputs)
                children += boxes[size_t(in)].width;
            const float least = n.ingredient() ? 62.f : 112.f;
            boxes[i].w = std::max({least, longestWord(bold, n.text) + 2 * kPad + 2,
                                   n.ingredient() ? regular->CalcTextSizeA(kFont, FLT_MAX, 0, n.amount.c_str()).x + 2 * kPad
                                                  : 0.f});
            boxes[i].width = std::max(boxes[i].w + kGap, children);
        }
        const bool timed = nodes.back().start > 0; // ohne Schritte gibt es keine Zeiten
        const float axis = timed ? kAxis : 0;
        const float avail = ImGui::GetContentRegionAvail().x - axis, total = std::max(avail, boxes.back().width);
        const float stretch = total / boxes.back().width;

        // Von der Wurzel zu den Zutaten: Platz verteilen
        std::vector<float> left(nodes.size(), 0);
        for (size_t i = nodes.size(); i-- > 0;)
        {
            Box& b = boxes[i];
            const FlowNode& n = nodes[i];
            const float space = b.width * stretch;
            b.x = left[i] + space / 2;
            b.w = std::min(space - kGap, std::max(b.w, n.ingredient() ? 130.f : 210.f));
            float children = 0;
            for (const int in : n.inputs)
                children += boxes[size_t(in)].width * stretch;
            float x = left[i] + (space - children) / 2;
            for (const int in : n.inputs)
            {
                left[size_t(in)] = x;
                x += boxes[size_t(in)].width * stretch;
            }
        }

        for (size_t i = 0; i < nodes.size(); ++i)
        {
            Box& b = boxes[i];
            const float wrap = b.w - 2 * kPad;
            b.h = 2 * kPad + 2 + bold->CalcTextSizeA(kFont, FLT_MAX, wrap, nodes[i].text.c_str()).y +
                  regular->CalcTextSizeA(kFont, FLT_MAX, wrap, subText(nodes[i]).c_str()).y;
        }

        // Zeitstrahl von oben nach unten. Kurze Schritte brauchen Platz für ihren Text, deshalb wird er dort gedehnt.
        std::map<int, float> at; // Minute -> Höhe
        for (const FlowNode& n : nodes)
            if (!n.ingredient())
                at[n.start] = at[n.start + n.minutes] = 0;
        for (auto it = std::next(at.begin()); it != at.end(); ++it)
        {
            const auto before = std::prev(it);
            it->second = before->second + std::clamp(float(it->first - before->first) * kMinute, kTick, 160.f);
            for (size_t i = 0; i < nodes.size(); ++i)
                if (!nodes[i].ingredient() && nodes[i].minutes > 0 && nodes[i].start + nodes[i].minutes == it->first)
                    it->second = std::max(it->second, at[nodes[i].start] + boxes[i].h + kRowGap);
        }
        for (size_t i = 0; i < nodes.size(); ++i)
        {
            const FlowNode& n = nodes[i];
            if (n.ingredient())
                continue;
            Box& b = boxes[i];
            b.y = at[n.start];
            for (const int in : n.inputs) // nur bei Schritten ohne Dauer nötig
                if (!nodes[size_t(in)].ingredient())
                    b.y = std::max(b.y, boxes[size_t(in)].y + boxes[size_t(in)].h + kRowGap);
            b.h = std::max(b.h, at[n.start + n.minutes] - kRowGap - b.y); // so lang wie der Schritt dauert
            for (const int in : n.inputs)
                if (nodes[size_t(in)].ingredient())
                    boxes[size_t(in)].y = b.y - kRowGap - boxes[size_t(in)].h;
        }
        float top = 0, bottom = 0;
        for (const Box& b : boxes)
        {
            top = std::min(top, b.y);
            bottom = std::max(bottom, b.y + b.h);
        }
        const float height = bottom - top + 4;

        ImGui::BeginChild("diagramm", {0, height + 18}, ImGuiChildFlags_None, ImGuiWindowFlags_HorizontalScrollbar);
        const ImVec2 origin = ImGui::GetCursorScreenPos();
        ImDrawList* list = ImGui::GetWindowDrawList();
        for (Box& b : boxes)
        {
            b.x += origin.x + axis;
            b.y += origin.y - top;
        }
        if (timed)
        {
            const float x = origin.x + axis - 14, zero = origin.y - top;
            list->AddLine({x, zero + at.begin()->second}, {x, zero + at.rbegin()->second}, kEdge, 2);
            for (const auto& [minute, y] : at)
            {
                const std::string label = std::format("{} Min.", minute);
                const float w = regular->CalcTextSizeA(kFont, FLT_MAX, 0, label.c_str()).x;
                list->AddLine({x, zero + y}, {x + 14 + total, zero + y}, IM_COL32(112, 132, 166, 50), 1);
                list->AddCircleFilled({x, zero + y}, 4, kText);
                list->AddText(regular, kFont, {x - 10 - w, zero + y - kFont / 2}, kText, label.c_str());
            }
        }

        for (size_t i = 0; i < nodes.size(); ++i)
        {
            const Box& to = boxes[i];
            const size_t count = nodes[i].inputs.size();
            size_t k = 0;
            const auto entry = [&] { return to.x + to.w * .8f * ((float(++k) - .5f) / float(count) - .5f); };
            // Geteilte Zutaten kommen aus dem linken Nachbarstrang und gehen seitlich hinein, frei von anderen Knoten.
            for (const int in : nodes[i].shared)
            {
                const Box& from = boxes[size_t(in)];
                const ImVec2 b{to.x - to.w / 2, to.y + to.h / 2};
                if (b.y >= from.y && b.y <= from.y + from.h)
                    list->AddLine({from.x + from.w / 2, b.y}, {b.x - 5, b.y}, kSharedEdge, 2);
                else
                {
                    const ImVec2 a{std::min(from.x + from.w / 4, b.x - 12), from.y > b.y ? from.y : from.y + from.h};
                    list->AddBezierCubic(a, {a.x, b.y}, {a.x, b.y}, {b.x - 5, b.y}, kSharedEdge, 2);
                }
                list->AddTriangleFilled({b.x - 7, b.y - 5}, {b.x - 7, b.y + 5}, {b.x, b.y}, kSharedEdge);
            }
            for (const int in : nodes[i].inputs)
            {
                const Box& from = boxes[size_t(in)];
                edge(list, {from.x, from.y + from.h}, {entry(), to.y}, kEdge, 2);
            }
        }

        for (size_t i = 0; i < nodes.size(); ++i)
        {
            const FlowNode& n = nodes[i];
            const Box& b = boxes[i];
            const ImVec2 p{b.x - b.w / 2, b.y}, q{b.x + b.w / 2, b.y + b.h};
            const bool last = i + 1 == nodes.size(), checked = done.contains(int(i));
            ImU32 fill = n.ingredient() ? IM_COL32(26, 74, 73, 255)
                         : last         ? IM_COL32(37, 99, 184, 255)
                                        : IM_COL32(38, 52, 80, 255);
            if (checked)
                fill = IM_COL32(24, 32, 48, 255);
            ImGui::SetCursorScreenPos(p);
            ImGui::PushID(int(i));
            if (ImGui::InvisibleButton("knoten", {b.w, b.h}))
                toggleDone(recipe, done, int(i));
            const bool hovered = ImGui::IsItemHovered();
            ImGui::PopID();
            const float round = n.ingredient() ? 16.f : 6.f;
            list->AddRectFilled(p, q, fill, round);
            if (hovered || checked)
                list->AddRect(p, q, hovered ? kText : IM_COL32(60, 75, 105, 255), round);
            const float wrap = b.w - 2 * kPad;
            const float textHeight = 2 + bold->CalcTextSizeA(kFont, FLT_MAX, wrap, n.text.c_str()).y +
                                     regular->CalcTextSizeA(kFont, FLT_MAX, wrap, subText(n).c_str()).y;
            const auto centered = [&](ImFont* font, const std::string& s, float top, ImU32 col)
            {
                // Umbruch selbst machen, damit jede Zeile mittig steht
                const char* at = s.c_str();
                const char* end = at + s.size();
                while (at < end)
                {
                    const char* stop = font->CalcWordWrapPosition(kFont, at, end, wrap);
                    if (stop == at)
                        stop = end;
                    const float w = font->CalcTextSizeA(kFont, FLT_MAX, 0, at, stop).x;
                    list->AddText(font, kFont, {b.x - w / 2, top}, col, at, stop);
                    top += kFont;
                    at = stop;
                    while (at < end && *at == ' ')
                        ++at;
                }
                return top;
            };
            const float next = centered(bold, n.text, p.y + (b.h - textHeight) / 2, checked ? kDim : kText);
            centered(regular, subText(n), next + 2, checked ? kDim : IM_COL32(200, 211, 228, 255));
            if (checked)
                list->AddLine({p.x + 8, (p.y + q.y) / 2}, {q.x - 8, (p.y + q.y) / 2}, kDim, 1.5f);
        }
        ImGui::SetCursorScreenPos(origin);
        ImGui::Dummy({axis + total, height});
        ImGui::EndChild();
    }
}
