#include "ui.h"
#include "zip.h"
#include "log.h"

#include "figures.h"
#include "flowchart.h"
#include "flow.h"

#include <algorithm>
#include <cfloat>
#include <bit>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <format>
#include <fstream>
#include <sstream>

namespace tagwerk
{
    namespace
    {
        constexpr ImU32 kText = IM_COL32(237, 240, 245, 255);
        constexpr ImU32 kDim = IM_COL32(160, 174, 196, 255);
        constexpr ImU32 kGrid = IM_COL32(44, 57, 82, 255);
        constexpr ImU32 kSurface = IM_COL32(24, 34, 53, 255);
        constexpr ImU32 kBlue = IM_COL32(57, 135, 229, 255);
        constexpr ImU32 kTrack = IM_COL32(32, 54, 88, 255);
        constexpr ImU32 kWarn = IM_COL32(236, 131, 90, 255);

        std::string kcalText(Nutrition n)
        {
            return number(n.kcal) + " kcal · " + number(n.protein) + " g Eiweiß";
        }

        // Kopiert in ein Eingabefeld, ohne mitten in einem Umlaut abzuschneiden.
        template <size_t N>
        void setText(char (&field)[N], const std::string& text)
        {
            size_t n = std::min(text.size(), N - 1);
            while (n > 0 && n < text.size() && (static_cast<unsigned char>(text[n]) & 0xC0) == 0x80)
                --n;
            text.copy(field, n);
            field[n] = 0;
        }

        bool primary(const char* label)
        {
            ImGui::PushStyleColor(ImGuiCol_Button, IM_COL32(37, 99, 184, 255));
            ImGui::PushStyleColor(ImGuiCol_ButtonHovered, IM_COL32(45, 116, 212, 255));
            const bool clicked = flow::Button(label);
            ImGui::PopStyleColor(2);
            return clicked;
        }

        bool inputNumber(const char* label, double* v, double step, const char* format, double min, double max)
        {
            ImGui::SetNextItemWidth(150);
            const bool edited = flow::InputDouble(label, v, step, step * 5, format, ImGuiInputTextFlags_AutoSelectAll);
            if (edited)
                *v = std::isfinite(*v) ? std::clamp(*v, min, max) : min;
            return edited;
        }

        // Messwert, 0 ist ein leeres Feld. Aus dem leeren Feld zählen - und + vom letzten Wert weiter.
        void inputMeasure(const char* label, double* v, double step, double max, double last)
        {
            const bool empty = *v == 0;
            ImGui::SetNextItemWidth(150);
            if (!flow::InputDouble(label, v, step, step * 5, "%.1f",
                                    ImGuiInputTextFlags_AutoSelectAll | ImGuiInputTextFlags_DisplayEmptyRefVal |
                                        ImGuiInputTextFlags_ParseEmptyRefVal))
                return;
            if (empty && last > 0 && std::abs(std::abs(*v) - step) < 1e-9)
                *v += last;
            *v = std::isfinite(*v) ? std::clamp(*v, 0.0, max) : 0;
        }

        bool inputString(const char* label, std::string& s)
        {
            char text[160] = "";
            setText(text, s);
            if (!flow::InputText(label, text, sizeof text))
                return false;
            s = text;
            return true;
        }

        // Auswahl, was eine Portion ist
        bool unitCombo(std::string& unit)
        {
            bool chosen = false;
            ImGui::SetNextItemWidth(150);
            if (flow::BeginCombo("Einheit", unit.c_str()))
            {
                for (const char* name : {"Stück", "Scheibe", "Portion", "Glas", "Dose", "EL", "Zehe"})
                    if (ImGui::Selectable(name, unit == name))
                    {
                        unit = name;
                        chosen = true;
                    }
                ImGui::EndCombo();
            }
            return chosen;
        }

        // Einheit nach dem Namen vorschlagen; ein Gewicht aus der Datenbank geht vor.
        Food withUnit(Food food)
        {
            if (const auto guess = guessUnit(food.name))
            {
                food.portionName = guess->unit;
                if (food.portion == 100)
                    food.portion = guess->grams;
            }
            return food;
        }

        // Menge wahlweise in Stück oder Gramm; grams stimmt danach immer.
        void amountInput(const std::string& unit, double piece, bool& byPiece, double& count, double& grams)
        {
            if (flow::RadioButton(unit.c_str(), byPiece) && !byPiece)
            {
                byPiece = true;
                count = std::max(0.5, std::round(grams / piece * 2) / 2);
            }
            ImGui::SameLine();
            if (flow::RadioButton("Gramm", !byPiece))
                byPiece = false;
            if (byPiece)
            {
                const double whole = std::round(count);
                inputNumber((unitName(unit, 2) + "##anzahl").c_str(), &count, 1,
                            std::abs(count - whole) < 0.005 ? "%.0f" : "%.2f", 0, 100);
                grams = count * piece;
            }
            else
                inputNumber("Gramm##menge", &grams, 10, "%.0f", 0, 5000);
        }

        // "29.12.2026", das Jahr vierstellig
        std::string shortDate(Date date)
        {
            const std::chrono::year_month_day ymd(date);
            return std::format("{:02}.{:02}.{:04}", unsigned(ymd.day()), unsigned(ymd.month()), int(ymd.year()));
        }

        std::optional<Date> parseShortDate(const char* text)
        {
            unsigned day = 0, month = 0;
            int year = 0, end = 0;
            if (std::sscanf(text, "%2u.%2u.%4d%n", &day, &month, &year, &end) != 3 || text[end] || year < 2000)
                return std::nullopt;
            const std::chrono::year_month_day ymd{std::chrono::year(year), std::chrono::month(month),
                                                  std::chrono::day(day)};
            return ymd.ok() ? std::optional<Date>(ymd) : std::nullopt;
        }

        std::string kgText(double kg) { return number(kg, kg == std::round(kg) ? 0 : 1) + " kg"; }

        // Schieberegler, wie schwer es war. 0: noch nichts eingestellt
        void effortSlider(int& effort)
        {
            ImGui::SetNextItemWidth(std::min(300.f, flow::rest(170)));
            ImGui::PushStyleColor(ImGuiCol_SliderGrab, kBlue);
            ImGui::PushStyleVar(ImGuiStyleVar_GrabMinSize, 24);
            ImGui::SliderInt("##anstrengung", &effort, effort > 0 ? 1 : 0, 10, "", ImGuiSliderFlags_AlwaysClamp | ImGuiSliderFlags_NoInput);
            ImGui::PopStyleVar();
            ImGui::PopStyleColor();
            ImGui::SameLine();
            flow::TextUnformatted(effort > 0 ? effortText(effort).c_str() : "1 leicht bis 10 schwer");
        }

        std::string exerciseText(const Exercise& e)
        {
            return std::format("{} × {}{}", e.sets, e.reps.empty() ? "?" : e.reps, e.kg > 0 ? " · " + kgText(e.kg) : "");
        }

        // Beides möglich, das andere rechnet mit: 1 Stück oder 80 g
        bool gramsInput(const Food* food, double& grams)
        {
            bool edited = false;
            const bool pieces = food && food->portionName != "Portion";
            ImGui::SetNextItemWidth(130);
            if (pieces)
            {
                double count = grams / food->portion;
                if (flow::InputDouble((unitName(food->portionName, count) + "###anzahl").c_str(), &count, 1, 5, "%.4g", ImGuiInputTextFlags_AutoSelectAll))
                {
                    grams = std::isfinite(count) ? std::clamp(count, 0.0, 100.0) * food->portion : 0;
                    edited = true;
                }
                ImGui::SameLine(200);
                ImGui::SetNextItemWidth(60);
            }
            if (flow::InputDouble("g", &grams, pieces ? 0 : 10, pieces ? 0 : 50, "%.4g", ImGuiInputTextFlags_AutoSelectAll))
            {
                grams = std::isfinite(grams) ? std::clamp(grams, 0.0, 10000.0) : 0;
                edited = true;
            }
            return edited;
        }

        // Passende Lebensmittel: erst der genaue Name, dann Wortanfänge, dann der Rest. "ei" findet so zuerst Ei.
        std::vector<Food> foundFoods(const std::vector<Food>& foods, const std::string& query)
        {
            const auto rank = [&](const Food& f)
            {
                const auto same = [](char a, char b) { return std::tolower((unsigned char)a) == std::tolower((unsigned char)b); };
                int best = 3;
                for (auto at = f.name.begin();; ++at)
                {
                    at = std::search(at, f.name.end(), query.begin(), query.end(), same);
                    if (at == f.name.end())
                        return best;
                    if (at == f.name.begin())
                        return f.name.size() == query.size() ? 0 : 1;
                    if (at[-1] == ' ' || at[-1] == '-')
                        best = 2;
                }
            };
            std::vector<Food> out;
            for (const Food& f : foods)
                if (matchesFood(f, query))
                    out.push_back(f);
            if (!query.empty())
                std::stable_sort(out.begin(), out.end(), [&](const Food& a, const Food& b) { return rank(a) < rank(b); });
            return out;
        }

        bool beginCard(const char* id)
        {
            return ImGui::BeginChild(id, {0, 0}, ImGuiChildFlags_Borders | ImGuiChildFlags_AutoResizeY);
        }
    }

    Ui::Ui(Store& store, Fonts fonts, std::string message, std::shared_ptr<Platform> platform, Upload upload) :
        m_platform(std::move(platform)), m_http(m_platform->http()), m_camera(m_platform->camera()), m_store(store), m_fonts(fonts), m_message(std::move(message)), m_today(todayLocal()), m_date(m_today),
        m_upload(std::move(upload))
    {
        loadMeasurements();
        m_targetKcal = store.settings.targetKcal;
        m_targetProtein = store.settings.targetProtein;
    }

    void Ui::heading(const char* text, float size)
    {
        ImGui::PushFont(m_fonts.bold, size);
        flow::TextUnformatted(text);
        ImGui::PopFont();
    }

    void Ui::hint(const std::string& text)
    {
        ImGui::PushStyleColor(ImGuiCol_Text, kDim);
        ImGui::PushTextWrapPos(0);
        flow::TextUnformatted(text.c_str(), 200);
        ImGui::PopTextWrapPos();
        ImGui::PopStyleColor();
    }

    void Ui::changed()
    {
        m_saveFailed = !m_store.save();
        if (m_cloud)
            m_cloud->touch();
    }

    // Solange etwas offen ist, das auf einen bestimmten Eintrag zeigt, wird nichts neu geladen.
    // Beim Abgleich kam etwas dazu, das fast so heißt wie etwas von hier
    void Ui::sameQuestion()
    {
        if (m_clock || m_cameraOpen || m_draft || !m_editing.empty() || m_exerciseOpen || m_planOpen || !m_editKind.empty())
            return;
        const auto q = m_store.question();
        if (!q)
            return;
        using Kind = Store::Kind;
        const auto choice = [&](const std::string& name)
        {
            std::string text = "Zusammenlegen als „" + name + "“";
            if (q->kind == Kind::Food)
                for (const Food& f : m_store.ownFoods())
                    if (f.name == name)
                        text += std::format(", {} kcal", number(f.kcal100));
            return text;
        };
        ImGui::PushID("dasselbe");
        flow::TextUnformatted("Ist das dasselbe?");
        ImGui::PushTextWrapPos(0);
        hint("Auf zwei Geräten angelegt: „" + q->first + "“ und „" + q->second + "“");
        ImGui::PopTextWrapPos();
        const auto combine = [&](const std::string& keep, const std::string& drop)
        {
            m_store.combine(q->kind, keep, drop);
            changed();
        };
        if (flow::Button((choice(q->first) + "##1").c_str()))
            combine(q->first, q->second);
        ImGui::SameLine();
        if (flow::Button((choice(q->second) + "##2").c_str()))
            combine(q->second, q->first);
        ImGui::SameLine();
        if (flow::Button("Beide behalten"))
        {
            m_store.keepBoth(*q);
            changed();
        }
        ImGui::Separator();
        ImGui::PopID();
    }

    bool Ui::formOpen() const
    {
        return ImGui::IsAnyItemActive() || ImGui::IsPopupOpen("", ImGuiPopupFlags_AnyPopupId | ImGuiPopupFlags_AnyPopupLevel) || m_editEntry ||
               m_draft || m_exerciseOpen || m_planOpen || m_editWeighing || m_editBelly || m_editSport || !m_editing.empty() ||
               !m_editKind.empty() || m_clock || m_cameraOpen || m_receiptOpen || m_mensaScanning;
    }

    void Ui::updateCloud()
    {
        if (!m_cloud)
            return;
        const auto nameAt = [&](int i) { return i >= 0 && size_t(i) < m_store.training().size() ? m_store.training()[size_t(i)].name : ""; };
        const std::string exercise = nameAt(m_exercise);
        const Settings before = m_store.settings;
        if (!m_cloud->update(!formOpen()))
            return;
        for (int i = 0; m_exercise >= 0 && size_t(i) < m_store.training().size(); ++i)
            if (nameAt(i) == exercise)
                m_exercise = i;
        if (nameAt(m_exercise) != exercise)
            m_exercise = -1;
        if (m_store.settings.targetKcal != before.targetKcal)
            m_targetKcal = m_store.settings.targetKcal;
        if (m_store.settings.targetProtein != before.targetProtein)
            m_targetProtein = m_store.settings.targetProtein;
    }

    void Ui::add(Entry entry)
    {
        entry.minute = eatMinute().value_or(-1);
        m_store.edit(m_date).entries.push_back(std::move(entry));
        m_eatEdited = false; // der nächste Eintrag beginnt wieder mit der aktuellen Uhrzeit
        changed();
    }

    void Ui::loadMeasurements()
    {
        loadWeight();
        loadBelly();
        setText(m_dateText, shortDate(m_date));
        m_timeEdited = m_eatEdited = false;
        m_editSport.reset();
        m_editEntry.reset();
    }

    void Ui::loadWeight()
    {
        m_weight = 0; // leer, sonst sieht es nach einer neuen Messung aus
        if (m_editWeighing)
            m_worn = kUsuallyWorn;
        m_editWeighing.reset();
    }

    void Ui::loadBelly()
    {
        m_belly = 0;
        m_editBelly.reset();
    }

    void Ui::draw()
    {
        m_animating = false;
        m_cameraDrawn = false;
        if (m_message != m_loggedMessage)
        {
            m_loggedMessage = m_message;
            if (!m_message.empty())
                logLine("Meldung: " + m_message);
        }
        if (const Date now = todayLocal(); now != m_today) // Mitternacht
        {
            if (m_date == m_today)
            {
                m_date = now;
                loadMeasurements();
            }
            m_today = now;
        }

        const ImGuiViewport* vp = ImGui::GetMainViewport();
        ImGui::SetNextWindowPos(vp->WorkPos);
        ImGui::SetNextWindowSize(vp->WorkSize);
        ImGui::Begin("Tagwerk", nullptr, ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoMove |
                                          ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_NoBringToFrontOnFocus);
        if (!m_message.empty() || m_saveFailed)
        {
            ImGui::PushStyleColor(ImGuiCol_Text, kWarn);
            ImGui::TextWrapped("Achtung: %s", m_saveFailed ? "Speichern hat nicht geklappt. Letzte Eingaben gehen verloren."
                                                           : m_message.c_str());
            ImGui::PopStyleColor();
        }
        updateCloud();
        if (m_cloud && m_cloud->connected() && !m_cloud->error().empty())
        {
            ImGui::PushStyleColor(ImGuiCol_Text, kWarn);
            ImGui::TextWrapped("Abgleich: %s", m_cloud->error().c_str());
            ImGui::PopStyleColor();
        }
        updateArticle();
        runSession();
        sameQuestion();
        header();
        struct Tab
        {
            Page page;
            const char* name;
            void (Ui::*body)();
        };
        static constexpr Tab tabs[]{{Page::Lebensmittel, "Lebensmittel", &Ui::pageFoods},
                                    {Page::Mahlzeiten, "Mahlzeiten", &Ui::pageRecipes},
                                    {Page::Heute, "Essen", &Ui::pageToday},
                                    {Page::Sport, "Sport", &Ui::pageSport},
                                    {Page::Training, "Krafttraining", &Ui::pageTraining},
                                    {Page::Messen, "Messen", &Ui::pageMeasure},
                                    {Page::Auswertung, "Auswertung", &Ui::pageReview},
                                    {Page::Einstellungen, "Einstellungen", &Ui::pageSettings}};
        const auto open = [&](const Tab& t)
        {
            if (m_page != t.page)
            {
                m_page = t.page;
                leavePage();
            }
            if (ImGui::BeginChild("inhalt"))
                (this->*t.body)();
            ImGui::EndChild();
        };
        float needed = 0;
        for (const Tab& t : tabs)
            needed += ImGui::CalcTextSize(t.name).x + 2 * ImGui::GetStyle().FramePadding.x + ImGui::GetStyle().ItemInnerSpacing.x;
        const bool small = needed > flow::avail(); // dann Knöpfe in zwei Zeilen statt abgeschnittener Reiter
        if (small)
        {
            const Page before = m_wanted.value_or(m_page);
            m_wanted.reset();
            const Tab* chosen = &tabs[0];
            ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing, {5, 5});
            for (const Tab& t : tabs)
            {
                if (&t != tabs)
                    ImGui::SameLine();
                if (t.page == before)
                    chosen = &t;
                ImGui::PushStyleColor(ImGuiCol_Button, ImGui::GetStyleColorVec4(t.page == before ? ImGuiCol_TabSelected : ImGuiCol_Tab));
                if (flow::Button(t.name))
                    m_wanted = t.page; // ab dem nächsten Bild
                ImGui::PopStyleColor();
            }
            ImGui::PopStyleVar();
            ImGui::Separator();
            open(*chosen);
        }
        else if (ImGui::BeginTabBar("seiten"))
        {
            if (m_smallBefore && !m_wanted)
                m_wanted = m_page; // die Reiter kennen die gewählte Seite noch nicht
            for (const Tab& t : tabs)
            {
                const bool wanted = m_wanted == t.page;
                if (!ImGui::BeginTabItem(t.name, nullptr, wanted ? ImGuiTabItemFlags_SetSelected : 0))
                    continue;
                if (wanted)
                    m_wanted.reset();
                if (!m_wanted || m_page == t.page) // sonst kommt gleich noch eine andere Seite
                    open(t);
                ImGui::EndTabItem();
            }
            ImGui::EndTabBar();
        }
        m_smallBefore = small;
        ImGui::End();
        if (!m_cameraDrawn && m_camera->state() != Camera::State::Off)
            m_camera->stop(); // andere Seite offen: Kamera sofort aus
    }

    void Ui::header()
    {
        const Date before = m_date;
        if (ImGui::ArrowButton("zurück", ImGuiDir_Left))
            m_date -= days(1);
        ImGui::SameLine();
        if (ImGui::ArrowButton("vor", ImGuiDir_Right))
            m_date += days(1);
        ImGui::SameLine();
        {
            ImGui::PushFont(m_fonts.bold, 24);
            const bool room = ImGui::CalcTextSize(longDate(m_date).c_str()).x <= flow::avail();
            ImGui::PopFont();
            heading((room ? longDate(m_date) : shortDate(m_date)).c_str(), 24);
        }
        if (m_date != m_today)
        {
            ImGui::SameLine();
            if (flow::Button("Zu heute"))
                m_date = m_today;
        }
        if (m_date != before)
        {
            loadMeasurements();
        }

        if (const std::string sport = sportText(m_store.day(m_date)); !sport.empty())
        {
            ImGui::SameLine(0, 30);
            ImGui::AlignTextToFramePadding();
            hint("Sport: " + sport);
        }
    }

    void Ui::meter(const char* label, const char* unit, double value, double target, bool limit, float width)
    {
        const double rest = target - value;
        const bool over = limit && rest < -0.05 * target;
        flow::BeginGroup();
        flow::TextUnformatted(label);
        ImGui::PushFont(m_fonts.bold, 26);
        flow::TextUnformatted((number(value) + " " + unit).c_str());
        ImGui::PopFont();
        ImGui::SameLine();
        ImGui::AlignTextToFramePadding();
        hint(std::format("von {} · {}", number(target),
                         rest > 0.5     ? "noch " + number(rest)
                             : rest < -0.5 && limit ? number(-rest) + " darüber"
                                                    : std::string("erreicht")));
        const ImVec2 p = ImGui::GetCursorScreenPos();
        ImDrawList* list = ImGui::GetWindowDrawList();
        list->AddRectFilled(p, {p.x + width, p.y + 10}, kTrack, 5);
        const float fill = width * float(std::clamp(value / target, 0.0, 1.0));
        if (fill > 1)
            list->AddRectFilled(p, {p.x + std::max(fill, 10.f), p.y + 10}, over ? kWarn : kBlue, 5);
        ImGui::Dummy({width, 14});
        ImGui::EndGroup();
    }

    void Ui::openRecipe(const std::string& name)
    {
        if (name != m_recipe)
            m_recipeDone.clear();
        m_recipe = name;
    }

    void Ui::showRecipe(int index)
    {
        const auto& all = m_store.recipes();
        if (!all.empty())
            openRecipe(all[size_t(index) % all.size()].name);
    }

    std::optional<int> Ui::eatMinute() const { return parseTime(m_eatTime); }

    void Ui::eatTime()
    {
        if (!m_eatEdited)
            setText(m_eatTime, timeText(minuteNow()));
        ImGui::SetNextItemWidth(90);
        if (flow::InputText("Uhrzeit", m_eatTime, sizeof m_eatTime, ImGuiInputTextFlags_AutoSelectAll))
            m_eatEdited = true;
        if (m_eatEdited)
        {
            ImGui::SameLine();
            if (flow::Button("Jetzt"))
                m_eatEdited = false;
        }
        if (!eatMinute())
            hint("Bitte als Uhrzeit wie 12:30 eintragen.");
    }

    bool Ui::foodLine(const Food& food)
    {
        constexpr float size = 36;
        ImGui::PushID(food.name.c_str());
        const ImVec2 p = ImGui::GetCursorScreenPos();
        const bool clicked = ImGui::Selectable("##lebensmittel", false, 0, {0, size});
        if (ImGui::IsItemVisible())
        {
            drawFoodPicture(food, p, size);
            ImDrawList* list = ImGui::GetWindowDrawList();
            list->AddText({p.x + size + 10, p.y + 1}, kText, food.name.c_str());
            list->AddText({p.x + size + 10, p.y + 19}, kDim, (kcalText({food.kcal100, food.protein100}) + " je 100 g").c_str());
        }
        ImGui::PopID();
        return clicked;
    }

    std::optional<Food> Ui::pickFood(const char* id)
    {
        std::optional<Food> picked;
        if (!ImGui::BeginPopup(id))
            return picked;
        if (ImGui::IsWindowAppearing())
        {
            m_receiptFilter[0] = 0;
            ImGui::SetKeyboardFocusHere();
        }
        const float wide = std::min(380.f, ImGui::GetMainViewport()->WorkSize.x - 60);
        ImGui::SetNextItemWidth(wide);
        flow::InputTextWithHint("##lebensmittelsuche", "Suchen: Name, Artikelnummer oder PLU", m_receiptFilter,
                                 sizeof m_receiptFilter);
        if (ImGui::BeginChild("auswahl", {wide, 300}))
        {
            bool any = false;
            for (const Food& f : foundFoods(m_store.foods(), m_receiptFilter))
            {
                any = true;
                if (foodLine(f))
                    picked = f;
            }
            if (!any)
                hint(m_store.ownFoods().empty() ? "Noch keine Lebensmittel. Du legst sie im Tab „Lebensmittel“ an."
                                                : "Nichts gefunden. Neue legst du im Tab „Lebensmittel“ an.");
        }
        ImGui::EndChild();
        if (picked)
            ImGui::CloseCurrentPopup();
        ImGui::EndPopup();
        return picked;
    }

    void Ui::editRecipe(const RecipeData& recipe, const std::string& oldName)
    {
        m_draft = recipe;
        m_draftOld = oldName;
        m_draftDone.clear();
        m_partFilter[0] = 0;
        m_partOpen = false;
    }

    void Ui::recipeFilters()
    {
        RecipeFilter& f = m_recipeNarrow;
        const auto choice = [](const char* id, float width, auto& value, const auto& options)
        {
            const char* shown = options[0].second;
            for (const auto& [v, text] : options)
                if (v == value)
                    shown = text;
            ImGui::SetNextItemWidth(width);
            if (flow::BeginCombo(id, shown))
            {
                for (const auto& [v, text] : options)
                    if (ImGui::Selectable(text, v == value))
                        value = v;
                ImGui::EndCombo();
            }
            ImGui::SameLine();
        };
        using Sort = RecipeFilter::Sort;
        static constexpr std::pair<double, const char*> kcal[]{{0, "Kalorien: egal"}, {400, "bis 400 kcal"}, {600, "bis 600 kcal"}, {800, "bis 800 kcal"}};
        static constexpr std::pair<double, const char*> protein[]{{0, "Eiweiß: egal"}, {30, "ab 30 g Eiweiß"}, {40, "ab 40 g Eiweiß"}, {50, "ab 50 g Eiweiß"}};
        static constexpr std::pair<int, const char*> minutes[]{{0, "Dauer: egal"}, {15, "bis 15 Min."}, {25, "bis 25 Min."}, {40, "bis 40 Min."}};
        static constexpr std::pair<Sort, const char*> sort[]{{Sort::Name, "Nach Name"}, {Sort::Kcal, "Wenig Kalorien zuerst"}, {Sort::Protein, "Viel Eiweiß zuerst"}, {Sort::Minutes, "Schnelle zuerst"}};
        choice("##kcalfilter", 150, f.maxKcal, kcal);
        choice("##eiweissfilter", 160, f.minProtein, protein);
        choice("##dauerfilter", 130, f.maxMinutes, minutes);
        choice("##sortierung", 205, f.sort, sort);
        if (flow::Button("Mit Zutat ..."))
            ImGui::OpenPopup("zutatenfilter");
        ImGui::SetItemTooltip("Nur Mahlzeiten zeigen, in denen diese Zutat vorkommt");
        if (const auto food = pickFood("zutatenfilter"); food && std::find(f.foods.begin(), f.foods.end(), food->name) == f.foods.end())
            f.foods.push_back(food->name);
        if (f.narrowed() || f.sort != Sort::Name)
        {
            ImGui::SameLine();
            if (flow::Button("Zurücksetzen"))
                f = {};
        }
        std::optional<size_t> remove;
        for (size_t i = 0; i < f.foods.size(); ++i)
        {
            const std::string label = f.foods[i] + "  x";
            const float width = ImGui::CalcTextSize(label.c_str()).x + 2 * ImGui::GetStyle().FramePadding.x;
            if (i > 0 && ImGui::GetItemRectMax().x + 8 + width < ImGui::GetWindowPos().x + ImGui::GetWindowWidth() - 20)
                ImGui::SameLine();
            ImGui::PushID(int(i));
            if (primary(label.c_str()))
                remove = i;
            ImGui::PopID();
        }
        if (remove)
            f.foods.erase(f.foods.begin() + std::ptrdiff_t(*remove));
    }

    void Ui::pageRecipes()
    {
        if (m_draft)
            return recipeEditor();
        for (const RecipeData& r : m_store.recipes())
            if (r.name == m_recipe)
                return pageRecipe(RecipeData(r)); // Kopie, denn die Seite kann es löschen
        m_recipe.clear();

        if (primary("Neue Mahlzeit"))
            editRecipe({}, "");
        ImGui::SameLine();
        ImGui::SetNextItemWidth(320);
        flow::InputTextWithHint("##rezeptsuche", "Suchen: Mahlzeit oder Zutat", m_recipeFilter, sizeof m_recipeFilter);
        ImGui::SetItemTooltip("Mehrere Wörter gehen auch, zum Beispiel „ei lachs“. Artikelnummer und PLU findet die Suche ebenfalls.");
        recipeFilters();
        m_recipeNarrow.text = m_recipeFilter;
        const auto foods = m_store.foods();
        bool any = false;
        if (flow::columns("rezepte"))
        {
            for (const RecipeData& r : findRecipes(m_store.recipes(), foods, m_recipeNarrow))
            {
                std::string parts;
                for (const RecipePart& p : r.parts)
                    parts += (parts.empty() ? "" : ", ") + p.name;
                any = true;
                ImGui::TableNextColumn();
                if (beginCard(r.name.c_str()))
                {
                    heading(r.name.c_str(), 18);
                    std::vector<std::string> missing;
                    const Nutrition n = nutritionOf(r, foods, &missing);
                    hint((missing.empty() ? kcalText({n.kcal / r.portions, n.protein / r.portions}) + " je Portion"
                                          : std::format("Wartet auf {} Lebensmittel", missing.size())) +
                         (r.steps.empty() ? "" : std::format(" · {} Min.", flowOf(r, foods).minutes)));
                    ImGui::TextWrapped("%s", parts.c_str());
                    if (flow::Button("Öffnen"))
                        openRecipe(r.name);
                }
                ImGui::EndChild();
            }
            ImGui::EndTable();
        }
        if (!any)
            hint(m_store.recipes().empty() ? "Noch keine Mahlzeiten." : "Nichts gefunden.");

        // Einzelne Lebensmittel isst man auch ohne Mahlzeit
        const auto single = foundFoods(foods, m_recipeFilter);
        if (!single.empty() && !m_recipeNarrow.narrowed())
        {
            heading("Einzelne Zutat essen");
            hint("Anklicken, dann die Menge eintragen.");
            if (flow::columns("einzeln"))
            {
                for (const Food& f : single)
                {
                    ImGui::TableNextColumn();
                    if (foodLine(f))
                    {
                        chooseFood(f);
                        m_filter[0] = 0;
                        m_editEntry.reset();
                        show(Page::Heute);
                    }
                }
                ImGui::EndTable();
            }
        }
    }

    void Ui::pageRecipe(const RecipeData& recipe)
    {
        if (flow::Button("Zurück"))
        {
            m_recipe.clear();
            return;
        }
        ImGui::SameLine();
        heading(recipe.name.c_str(), 22);
        ImGui::SameLine();
        if (flow::Button("Ändern"))
            editRecipe(recipe, recipe.name);
        ImGui::SameLine();
        if (flow::Button("Löschen"))
            ImGui::OpenPopup("löschen");
        if (ImGui::BeginPopup("löschen"))
        {
            flow::TextUnformatted("Mahlzeit wirklich löschen?");
            if (flow::Button("Ja, löschen"))
            {
                m_store.removeRecipe(recipe.name);
                m_recipe.clear();
                changed();
                ImGui::CloseCurrentPopup();
            }
            ImGui::EndPopup();
        }

        const auto foods = m_store.foods();
        std::vector<std::string> missing;
        const Nutrition all = nutritionOf(recipe, foods, &missing);
        const Nutrition one{all.kcal / recipe.portions, all.protein / recipe.portions};
        const Flow flow = flowOf(recipe, foods);
        ImGui::TextWrapped("%s", (std::format("{} · ergibt {} {}",
                                              missing.empty() ? kcalText(one) + " je Portion" : "Nährwerte noch nicht vollständig",
                                              number(recipe.portions, recipe.portions == std::round(recipe.portions) ? 0 : 2),
                                              unitName("Portion", recipe.portions)) +
                                  (recipe.steps.empty() ? "" : std::format(" · mindestens {} Minuten", flow.minutes)))
                                     .c_str());
        if (!recipe.note.empty())
            hint(recipe.note);
        if (!missing.empty())
        {
            std::string names;
            for (const std::string& name : missing)
                names += (names.empty() ? "" : ", ") + name;
            hint("Wartet auf deine Lebensmittel: " + names + ". Leg sie mit genau diesem Namen an, oder wähle mit „Ändern“ "
                 "eines aus, das du schon hast.");
        }

        ImGui::BeginDisabled(m_recipePortions <= 0 || all.kcal <= 0 || !missing.empty() || !eatMinute()); // nie zu wenig eintragen
        if (primary("Als gegessen eintragen"))
        {
            add(entryOf(recipe, foods, m_recipePortions));
            m_recipePortions = 1;
            show(Page::Heute);
        }
        ImGui::EndDisabled();
        // Stimmt meistens schon, deshalb nur daneben
        ImGui::SameLine(0, 20);
        inputNumber("Portionen", &m_recipePortions, 0.5, "%.2f", 0, 20);
        ImGui::SetItemTooltip("1 Portion ist alles, was drinsteht, geteilt durch die Portionen der Mahlzeit.");
        ImGui::SameLine(0, 20);
        eatTime();

        if (recipe.steps.empty())
            hint("Kein Ablauf festgelegt, alles kommt direkt zusammen. Mit „Ändern“ kannst du Schritte ergänzen.");
        else
            hint("Grün sind die Zutaten. Links läuft die Zeit von oben nach unten: Jeder Schritt beginnt an seiner Oberkante. "
                 "Was nebeneinander steht, geht gleichzeitig. Anklicken hakt ab, mit allem, was davor kommt.");
        if (std::any_of(flow.nodes.begin(), flow.nodes.end(), [](const FlowNode& n) { return !n.shared.empty(); }))
            hint("Orange: Diese Zutat wird auf zwei Schritte aufgeteilt.");
        drawFlowchart(flow, m_recipeDone, m_fonts.bold);
    }

    std::optional<RecipePart> Ui::searchPart(const std::vector<Food>& foods, bool plain)
    {
        const float left = ImGui::GetCursorScreenPos().x, top = ImGui::GetCursorScreenPos().y;
        ImGui::SetNextItemWidth(-FLT_MIN);
        const bool enter = flow::InputTextWithHint("##zutatensuche", "Zutat suchen und hinzufügen: Name, Artikelnummer oder PLU",
                                                    m_partFilter, sizeof m_partFilter, ImGuiInputTextFlags_EnterReturnsTrue);
        m_partOpen |= ImGui::IsItemActivated() || ImGui::IsItemEdited();
        std::optional<RecipePart> added;
        if (m_partOpen)
        {
            const std::vector<Food> hits = foundFoods(foods, m_partFilter);
            const float line = 36 + ImGui::GetStyle().ItemSpacing.y;
            if (!hits.empty())
            {
                if (ImGui::BeginChild("zutatentreffer", {0, line * float(std::min<size_t>(hits.size(), 5)) + 14},
                                      ImGuiChildFlags_Borders))
                    for (const Food& f : hits)
                        if (foodLine(f))
                            added = RecipePart{f.name, f.portion};
                ImGui::EndChild();
            }
            if (enter && m_partFilter[0] && !hits.empty())
                added = RecipePart{hits[0].name, hits[0].portion};
            if (m_partFilter[0])
            {
                if (hits.empty())
                    hint("Nicht in deinen Lebensmitteln.");
                if (plain && flow::Button(std::format("„{}“ ohne Nährwerte hinzufügen", m_partFilter).c_str()))
                    added = RecipePart{m_partFilter, 0, "etwas", false};
            }
            const ImVec2 end{left + ImGui::GetContentRegionAvail().x, ImGui::GetCursorScreenPos().y};
            if (added)
            {
                m_partFilter[0] = 0;
            }
            if (added || ImGui::IsKeyPressed(ImGuiKey_Escape) ||
                (ImGui::IsMouseClicked(0) && !ImGui::IsMouseHoveringRect({left, top}, end, false)))
                m_partOpen = false;
        }
        return added;
    }

    void Ui::recipeEditor()
    {
        RecipeData& r = *m_draft;
        const auto foods = m_store.foods();
        // Ohne eigenen Namen einen aus den Zutaten bilden, der noch frei ist
        const auto taken = [&](const std::string& name)
        {
            return name != m_draftOld && std::any_of(m_store.recipes().begin(), m_store.recipes().end(),
                                                     [&](const RecipeData& o) { return o.name == name; });
        };
        const bool unnamed = r.name.find_first_not_of(' ') == std::string::npos;
        std::string name = unnamed ? nameFromParts(r, foods) : r.name;
        if (unnamed && !name.empty())
            for (int i = 2; taken(name); ++i)
                name = nameFromParts(r, foods) + " " + std::to_string(i);

        heading(m_draftOld.empty() ? "Neue Mahlzeit" : "Mahlzeit ändern", 22);
        ImGui::SameLine(0, 20);
        ImGui::BeginDisabled(name.empty() || taken(name) || r.parts.empty());
        const bool save = primary("Mahlzeit speichern");
        ImGui::EndDisabled();
        ImGui::SameLine();
        const bool cancel = flow::Button("Abbrechen");
        ImGui::SameLine(0, 20);
        const Nutrition n = nutritionOf(r, foods);
        ImGui::AlignTextToFramePadding();
        flow::TextUnformatted((kcalText({n.kcal / r.portions, n.protein / r.portions}) + " je Portion").c_str());

        if (beginCard("kopf"))
        {
            char text[160] = "";
            setText(text, r.name);
            ImGui::SetNextItemWidth(flow::rest(330));
            if (flow::InputTextWithHint("Name", name.empty() ? "Kommt sonst aus den Zutaten" : name.c_str(), text, sizeof text))
                r.name = text;
            ImGui::SetItemTooltip("Leer lassen, dann entsteht der Name aus den Zutaten.");
            ImGui::SameLine(0, 20);
            inputNumber("Portionen", &r.portions, 1, "%.4g", 0.25, 50);
            setText(text, r.note);
            ImGui::SetNextItemWidth(flow::rest(330));
            if (flow::InputTextWithHint("Notiz", "freiwillig", text, sizeof text))
                r.note = text;
            if (taken(name))
                hint("Eine Mahlzeit mit diesem Namen gibt es schon.");
        }
        ImGui::EndChild();

        const bool slim = flow::avail() < 660; // dann stehen die Felder eines Eintrags untereinander
        const auto cell = [&]
        {
            if (!slim)
                ImGui::TableNextColumn();
        };
        // Ziel einer Zutat oder eines Schritts: ein Schritt nach "after" oder der Teller
        const auto target = [&](const char* id, int& into, int after)
        {
            const auto label = [&](int i)
            {
                const std::string& text = r.steps[size_t(i)].text;
                return std::format("Schritt {}{}", i + 1, text.empty() ? "" : ": " + text);
            };
            ImGui::SetNextItemWidth(slim ? -40 : -FLT_MIN); // schmal: das x steht daneben
            if (flow::BeginCombo(id, into < 0 ? "Fertige Mahlzeit" : label(into).c_str()))
            {
                for (int i = after + 1; i < int(r.steps.size()); ++i)
                {
                    ImGui::PushID(i);
                    if (ImGui::Selectable(label(i).c_str(), i == into))
                        into = i;
                    ImGui::PopID();
                }
                if (ImGui::Selectable("Fertige Mahlzeit", into < 0))
                    into = -1;
                ImGui::EndCombo();
            }
        };

        if (beginCard("zutatenkarte"))
        {
            heading("Zutaten");
            if (auto added = searchPart(foods, true))
                r.parts.push_back(std::move(*added));

            std::optional<size_t> removePart;
            const bool flow = !r.steps.empty(); // ohne Schritte gibt es nichts zuzuordnen
            if (r.parts.empty())
                hint("Noch keine Zutaten. Such oben nach deinen Lebensmitteln.");
            else if (ImGui::BeginTable(slim ? "zutaten schmal" : flow ? "zutaten" : "zutaten ohne ablauf", slim ? 1 : flow ? 4 : 3, ImGuiTableFlags_BordersInnerH))
            {
                ImGui::TableSetupColumn("Zutat", ImGuiTableColumnFlags_WidthStretch, 1.2f);
                if (!slim)
                {
                    ImGui::TableSetupColumn("Menge", ImGuiTableColumnFlags_WidthFixed, 285);
                    if (flow)
                        ImGui::TableSetupColumn("Kommt in", ImGuiTableColumnFlags_WidthStretch, 1);
                    ImGui::TableSetupColumn("", ImGuiTableColumnFlags_WidthFixed, 26);
                }
                for (size_t i = 0; i < r.parts.size(); ++i)
                {
                    RecipePart& p = r.parts[i];
                    ImGui::PushID(int(i));
                    ImGui::TableNextColumn();
                    const auto food = std::find_if(foods.begin(), foods.end(),
                                                   [&](const Food& f) { return p.food && f.name == p.name; });
                    if (p.food)
                    {
                        // Anklicken tauscht das Lebensmittel, Menge und Schritt bleiben
                        constexpr float size = 36;
                        const ImVec2 at = ImGui::GetCursorScreenPos();
                        const float width = ImGui::GetContentRegionAvail().x;
                        if (ImGui::Selectable("##tauschen", false, 0, {width, size}))
                            ImGui::OpenPopup("tausch");
                        ImGui::SetItemTooltip("%s\nAnklicken: anderes Lebensmittel suchen", p.name.c_str());
                        const bool known = food != foods.end();
                        drawFoodPicture(known ? *food : Food{p.name, 0, 0, 100, "Portion"}, at, size);
                        ImDrawList* list = ImGui::GetWindowDrawList();
                        list->PushClipRect(at, {at.x + width, at.y + size + 4}, true);
                        list->AddText({at.x + size + 10, at.y + 1}, kText, p.name.c_str());
                        list->AddText({at.x + size + 10, at.y + 19}, kDim,
                                      known ? kcalText(food->forGrams(p.grams)).c_str() : "Fehlt in deinen Lebensmitteln");
                        list->PopClipRect();
                        if (const auto other = pickFood("tausch"))
                            p.name = other->name;
                    }
                    else
                    {
                        ImGui::SetNextItemWidth(-FLT_MIN);
                        inputString("##name", p.name);
                    }
                    cell();
                    if (!p.food)
                    {
                        ImGui::SetNextItemWidth(130);
                        inputString("##menge", p.amount);
                    }
                    else
                        gramsInput(food == foods.end() ? nullptr : &*food, p.grams);
                    if (flow)
                    {
                        cell();
                        target("##ziel", p.into, -1);
                    }
                    if (p.also == p.into)
                        p.also = -1;
                    if (p.also >= 0)
                    {
                        hint(std::format("Die Hälfte in Schritt {}", p.also + 1));
                        ImGui::SameLine();
                        if (flow::SmallButton("Nicht teilen"))
                            p.also = -1;
                    }
                    cell();
                    if (slim)
                        ImGui::SameLine();
                    if (flow::Button("x"))
                        removePart = i;
                    ImGui::SetItemTooltip("Zutat entfernen");
                    ImGui::PopID();
                }
                ImGui::EndTable();
            }
            if (removePart)
                r.parts.erase(r.parts.begin() + std::ptrdiff_t(*removePart));
        }
        ImGui::EndChild();

        if (beginCard("ablaufkarte"))
        {
            heading("Ablauf");
            if (r.steps.empty())
                hint("Freiwillig. Ohne Schritte kommt alles direkt zur fertigen Mahlzeit zusammen.");
            int removeStep = -1;
            if (!r.steps.empty() && ImGui::BeginTable(slim ? "schritte schmal" : "schritte", slim ? 1 : 5, ImGuiTableFlags_BordersInnerH))
            {
                if (!slim)
                {
                    ImGui::TableSetupColumn("", ImGuiTableColumnFlags_WidthFixed, 24);
                    ImGui::TableSetupColumn("Was machst du?", ImGuiTableColumnFlags_WidthStretch, 1.3f);
                    ImGui::TableSetupColumn("Dauer", ImGuiTableColumnFlags_WidthFixed, 190);
                    ImGui::TableSetupColumn("Danach", ImGuiTableColumnFlags_WidthStretch, 1);
                    ImGui::TableSetupColumn("", ImGuiTableColumnFlags_WidthFixed, 30);
                }
                for (size_t i = 0; i < r.steps.size(); ++i)
                {
                    RecipeStep& s = r.steps[i];
                    ImGui::PushID(int(i));
                    ImGui::TableNextColumn();
                    ImGui::AlignTextToFramePadding();
                    ImGui::Text("%d", int(i) + 1);
                    cell();
                    if (slim)
                        ImGui::SameLine();
                    ImGui::SetNextItemWidth(-FLT_MIN);
                    inputString("##text", s.text);
                    cell();
                    double minutes = s.minutes;
                    if (inputNumber("Min.", &minutes, 1, "%.0f", 0, 1440))
                        s.minutes = int(std::lround(minutes));
                    cell();
                    target("##danach", s.into, int(i));
                    cell();
                    if (slim)
                        ImGui::SameLine();
                    if (flow::Button("x"))
                        removeStep = int(i);
                    ImGui::SetItemTooltip("Schritt entfernen");
                    ImGui::PopID();
                }
                ImGui::EndTable();
            }
            if (removeStep >= 0)
                r.removeStep(removeStep);
            if (flow::Button("Neuer Schritt"))
                r.steps.push_back({});
            if (r.steps.size() > 1)
                hint("Schritte, die nicht aufeinander warten, laufen im Diagramm gleichzeitig.");
        }
        ImGui::EndChild();

        if (!r.parts.empty())
        {
            RecipeData shown = r;
            shown.name = name;
            drawFlowchart(flowOf(shown, foods), m_draftDone, m_fonts.bold);
        }
        if (save)
        {
            std::erase_if(r.parts, [](const RecipePart& p) { return p.name.empty(); });
            r.name = name;
            m_store.setRecipe(m_draftOld, r);
            changed();
            m_recipeDone.clear();
            m_recipe = r.name;
        }
        if (save || cancel)
            m_draft.reset();
    }

    void Ui::resetScan()
    {
        m_status = "Halte den Barcode, die Nährwerttabelle oder das Lebensmittel vor die Kamera.";
        m_barcode.clear();
        m_scanArticle.clear();
        m_scanPlu.clear();
        m_scanImage.clear();
        setPicture(m_scanPicture, {});
        m_headline.clear();
        m_guess.clear();
        m_lastLabel.reset();
        m_labelHits = m_guessHits = 0;
        m_scanDone = false;
        m_foodShot.clear();
        m_barcodeShot.clear();
        m_foodLog = {};
        m_labelRead = false;
        m_lookupTries = 0;
        m_lookupAgain = 0;
        setText(m_scanName, m_pendingReceipt);
        m_scanKcal = m_scanProtein = 0;
        m_scanGrams = m_scanPiece = 100;
        m_scanUnit = "Portion";
        m_scanCount = 1;
        m_scanByPiece = false;
    }

    void Ui::useFood(const Food& food, const std::string& status)
    {
        setText(m_scanName, food.name);
        m_scanKcal = food.kcal100;
        m_scanProtein = food.protein100;
        m_scanGrams = m_scanPiece = std::max(1.0, food.portion);
        m_scanUnit = food.portionName;
        m_scanArticle = food.article;
        m_scanPlu = food.plu;
        m_scanImage = food.image;
        m_scanCount = 1;
        m_scanByPiece = food.portionName != "Portion";
        m_scanDone = true;
        m_status = status;
    }

    void Ui::onScan(const Scan& scan, const Frame& picture)
    {
        if (m_scanDone && !m_labelRead)
            return;
        if (!scan.barcode.empty() && scan.barcode != m_barcode && !m_lookup.busy())
        {
            m_barcode = scan.barcode;
            m_lookupTries = 0;
            m_lookupAgain = 0;
            // Das Bild mit dem Barcode gleich sichern, auch wenn die Suche nichts findet.
            m_foodLog = {};
            m_foodLog.record.kind = "lebensmittel";
            m_foodLog.record.barcode = m_barcode;
            m_foodLog.record.result = "wird gesucht";
            if (auto shot = m_platform->encodeFrame(picture); !shot.empty())
                m_foodLog.images.push_back(std::move(shot));
            m_barcodeShot = m_platform->encodeSquare(picture);
            logLine("Barcode erkannt: " + m_barcode);
            saveScan(m_foodLog);
            for (const Food& f : m_store.foods())
                if (f.barcode == m_barcode)
                {
                    m_labelRead = false;
                    m_foodLog.record.result = "schon bekannt: " + f.name;
                    saveScan(m_foodLog);
                    return useFood(f, "Kenne ich schon.");
                }
            m_status = "Barcode " + m_barcode + " erkannt, suche Nährwerte ...";
            m_lookup.start(m_http, m_barcode);
            return;
        }
        if (m_lookup.busy() || m_scanDone)
            return;

        // Erst übernehmen, wenn mehrere Bilder hintereinander dasselbe ergeben.
        if (const auto label = readLabel(scan.text))
        {
            const bool same = m_lastLabel && m_lastLabel->kcal == label->kcal && m_lastLabel->protein == label->protein;
            m_labelHits = same ? m_labelHits + 1 : 1;
            m_lastLabel = label;
            if (m_labelHits >= 3)
            {
                const std::string name = m_scanName[0] ? m_scanName : m_headline;
                useFood(withUnit({name, label->kcal, label->protein, 100, "Portion"}),
                        "Nährwerttabelle gelesen. Bitte Name und Werte kurz prüfen. Mit dem Barcode kommen Name und Bild "
                        "dazu.");
                m_labelRead = m_barcode.empty();
                logLine(std::format("Nährwerttabelle gelesen: {:.0f} kcal, {:.1f} g Eiweiß", label->kcal, label->protein));
            }
            return;
        }
        if (const std::string headline = readHeadline(scan.text); !headline.empty())
            m_headline = headline;
        const std::string guess = foodForLabels(scan.labels);
        m_guessHits = !guess.empty() && guess == m_guess ? m_guessHits + 1 : 0;
        m_guess = guess;
    }

    void Ui::onLookup(ProductLookup::Result& r)
    {
        if (!r.online && ++m_lookupTries < 4) // kurze Aussetzer von Netz oder Server überbrücken
        {
            m_lookupAgain = ImGui::GetTime() + 2 * m_lookupTries;
            m_status = "Open Food Facts antwortet gerade nicht (" + r.error + "). Ich versuche es gleich nochmal ...";
            return;
        }
        const bool table = m_labelRead; // Werte von der Packung sind schon da und bleiben
        m_labelRead = false;
        if (!r.image.empty())
            setPicture(m_scanPicture, std::move(r.image));
        else if (m_scanPicture.bytes.empty() && !m_barcodeShot.empty())
            setPicture(m_scanPicture, std::move(m_barcodeShot));
        const std::string name = r.product ? r.product->name : "";
        std::string& result = m_foodLog.record.result;
        if (r.product && table)
        {
            if (!name.empty() && (!m_scanName[0] || m_headline == m_scanName))
                setText(m_scanName, name);
            m_status = "Name und Bild von Open Food Facts, Werte von der Packung. Bitte kurz prüfen.";
            result = "gefunden: " + name;
        }
        else if (r.product && r.product->per100)
        {
            useFood(withUnit({name, r.product->per100->kcal, r.product->per100->protein, r.product->portion, "Portion"}),
                    "Gefunden bei Open Food Facts. Bitte kurz mit der Packung vergleichen.");
            result = "gefunden: " + name;
        }
        else
        {
            if (!name.empty() && !m_scanName[0])
                setText(m_scanName, name);
            if (!r.online)
            {
                m_status = "Open Food Facts ist nicht erreichbar (" + r.error + ").";
                result = "nicht erreichbar: " + r.error;
            }
            else if (r.product)
            {
                m_status = "Zu " + (name.empty() ? "Barcode " + m_barcode : name) + " fehlen dort die Nährwerte.";
                result = "ohne Nährwerte: " + name;
            }
            else
            {
                m_status = "Den Barcode " + m_barcode + " kennt Open Food Facts nicht.";
                result = "nicht gefunden";
            }
            if (!table)
                m_status += " Halte die Nährwerttabelle vor die Kamera oder trage die Werte ein.";
        }
        logLine("Barcode " + m_barcode + ": " + result);
        saveScan(m_foodLog);
    }

    void Ui::pageCamera()
    {
        m_cameraDrawn = true;
        m_camera->setReceiptMode(false); // jedes Mal: die Kamera kann noch vom Kassenzettel laufen
        m_animating = true;
        if (m_camera->state() == Camera::State::Off)
        {
            m_devices = m_camera->devices();
            m_frame = {};
            resetScan();
            m_camera->start(m_device);
        }
        if (flow::Button("Zurück"))
        {
            m_cameraOpen = false;
            m_camera->stop();
            if (!m_pendingReceipt.empty())
                show(Page::Lebensmittel);
            return;
        }
        ImGui::SameLine();
        heading(m_foodOnly ? "Lebensmittel mit der Kamera anlegen" : "Mit der Kamera eintragen", 22);

        if (m_camera->takeFrame(m_frame) && m_upload)
            m_texture = m_upload(m_frame, m_texture);
        Scan scan;
        Frame picture;
        if (m_camera->takeScan(scan, &picture))
            onScan(scan, picture);
        if (auto r = m_lookup.take(); r && r->barcode == m_barcode && (!m_scanDone || m_labelRead))
            onLookup(*r);
        if (m_lookupAgain > 0 && ImGui::GetTime() >= m_lookupAgain)
        {
            m_lookupAgain = 0;
            m_lookup.start(m_http, m_barcode);
        }

        if (!flow::columns("kamera"))
            return;
        ImGui::TableNextColumn();
        const float width = ImGui::GetContentRegionAvail().x;
        const float ratio = m_frame.width > 0 ? float(m_frame.height) / float(m_frame.width) : 9.f / 16;
        const ImVec2 p = ImGui::GetCursorScreenPos(), size{width, width * ratio};
        ImDrawList* list = ImGui::GetWindowDrawList();
        if (m_texture && m_frame.width > 0)
            list->AddImageRounded(m_texture, p, {p.x + size.x, p.y + size.y}, {0, 0}, {1, 1}, IM_COL32_WHITE, 10);
        else
            list->AddRectFilled(p, {p.x + size.x, p.y + size.y}, kSurface, 10);
        ImGui::Dummy(size);
        if (m_devices.size() > 1)
        {
            std::string current = "Standard";
            for (const CameraDevice& d : m_devices)
                if (d.id == m_device)
                    current = d.name;
            ImGui::SetNextItemWidth(260);
            if (flow::BeginCombo("Kamera", current.c_str()))
            {
                for (const CameraDevice& d : m_devices)
                    if (ImGui::Selectable((d.name + "##" + d.id).c_str(), d.id == m_device))
                    {
                        m_device = d.id;
                        m_camera->start(m_device);
                    }
                ImGui::EndCombo();
            }
        }
        hint("Bilder bleiben auf dem Mac. Beim Barcode wird das Kamerabild in deinem Datenordner gesichert. An Open Food "
             "Facts geht nur die Nummer.");

        ImGui::TableNextColumn();
        switch (m_camera->state())
        {
        case Camera::State::Asking:
            ImGui::TextWrapped("Kamera startet. Falls macOS fragt, bitte den Zugriff erlauben.");
            break;
        case Camera::State::Denied:
            ImGui::TextWrapped("Kein Zugriff auf die Kamera. Erlauben unter: Systemeinstellungen, Datenschutz & "
                               "Sicherheit, Kamera. Danach die App neu starten.");
            break;
        case Camera::State::Failed:
            ImGui::TextWrapped("Die Kamera konnte nicht gestartet werden.");
            break;
        default:
            ImGui::TextWrapped("%s", m_status.c_str());
        }
        if (!m_scanDone && m_guessHits >= 2 && m_guess != m_scanName && primary(("Das ist: " + m_guess).c_str()))
        {
            const auto& own = m_store.ownFoods();
            const auto it = std::find_if(own.begin(), own.end(), [&](const Food& f) { return f.name == m_guess; });
            if (it != own.end())
                useFood(*it, "Kenne ich schon.");
            else
            {
                useFood(withUnit({m_guess, 0, 0, 100, "Portion"}), "Name übernommen. Halte jetzt den Barcode oder die "
                                                                   "Nährwerttabelle davor, oder trage die Werte ein.");
                m_scanDone = false; // weiter nach Tabelle und Barcode suchen
            }
        }
        ImGui::Separator();
        drawPicture(m_scanPicture.bytes.empty() ? savedPicture(m_scanImage) : m_scanPicture, m_scanName,
                    ImGui::GetCursorScreenPos(), 72);
        ImGui::Dummy({72, 72});
        ImGui::SameLine();
        ImGui::BeginDisabled(m_frame.width <= 0);
        if (flow::Button("Foto als Bild nehmen"))
            setPicture(m_scanPicture, m_platform->encodeSquare(m_frame));
        ImGui::EndDisabled();
        ImGui::SetNextItemWidth(260);
        if (flow::InputText("Name", m_scanName, sizeof m_scanName) && m_scanUnit == "Portion" && m_scanPiece == 100)
        {
            const Food f = withUnit({m_scanName, 0, 0, 100, "Portion"});
            if (f.portionName != "Portion")
            {
                m_scanUnit = f.portionName;
                m_scanGrams = m_scanPiece = f.portion;
                m_scanCount = 1;
                m_scanByPiece = true;
            }
        }
        inputNumber("kcal je 100 g", &m_scanKcal, 10, "%.0f", 0, 905);
        inputNumber("g Eiweiß je 100 g", &m_scanProtein, 1, "%.1f", 0, 100);
        unitCombo(m_scanUnit);
        inputNumber(("g je " + m_scanUnit + "##portion").c_str(), &m_scanPiece, 10, "%.0f", 1, 2000);
        if (!m_foodOnly)
        {
            ImGui::Separator();
            flow::TextUnformatted("Gegessen:");
            amountInput(m_scanUnit, m_scanPiece, m_scanByPiece, m_scanCount, m_scanGrams);
            eatTime();
        }
        Food food{m_scanName, m_scanKcal, m_scanProtein, m_scanPiece, m_scanUnit, m_barcode, m_scanArticle,
                  m_scanPlu, m_scanImage};
        if (!m_foodOnly)
            hint("Ergibt " + kcalText(food.forGrams(m_scanGrams)));
        ImGui::BeginDisabled(!m_scanName[0] || (!m_foodOnly && (m_scanGrams <= 0 || m_scanKcal <= 0)));
        if (m_scanDone && m_foodShot.empty())
            m_foodShot = m_platform->encodeFrame(m_frame);
        ImGui::BeginDisabled(!m_foodOnly && !eatMinute());
        const bool eat = !m_foodOnly && primary("Eintragen");
        ImGui::EndDisabled();
        if (!m_foodOnly)
            ImGui::SameLine();
        const bool keep = m_foodOnly ? primary("Lebensmittel speichern") : flow::Button("Nur merken");
        if (!m_foodOnly)
            ImGui::SetItemTooltip("Speichert das Lebensmittel, ohne es als gegessen einzutragen.");
        if (eat || keep)
        {
            {
                // Gibt es das schon, bleiben Bild und Nummern erhalten, die hier fehlen.
                for (const Food& old : m_store.foods())
                    if (old.name == food.name)
                    {
                        if (m_scanImage.empty())
                            m_scanImage = old.image;
                        for (auto field : {&Food::barcode, &Food::article, &Food::plu})
                            if ((food.*field).empty())
                                food.*field = old.*field;
                    }
                food.image = storePicture(m_scanPicture, m_scanImage, food.name);
                m_store.addFood(food);
            }
            if (eat)
                add(entryOf(food, m_scanGrams));
            changed();
            // Gehört zum Bild, das beim Barcode schon gesichert wurde
            m_foodLog.record.kind = "lebensmittel";
            m_foodLog.record.barcode = m_barcode;
            m_foodLog.record.lines = {{food.name, 0, 100, "", food.kcal100, food.protein100}};
            if (m_foodLog.images.empty())
                if (auto shot = m_foodShot.empty() ? m_platform->encodeFrame(m_frame) : m_foodShot; !shot.empty())
                    m_foodLog.images.push_back(std::move(shot));
            saveScan(m_foodLog);
            logLine("Lebensmittel gespeichert: " + food.name);
            resetScan();
            m_scanDone = true; // sonst würde dieselbe Packung sofort wieder erkannt
            m_status = food.name + (eat ? " ist eingetragen." : " ist gemerkt.") +
                       " Für das nächste Lebensmittel auf „Neu scannen“ klicken.";
            if (m_foodOnly)
            {
                m_foodStatus = food.name + " ist gespeichert.";
                m_cameraOpen = false; // zurück zur Liste
            }
            if (!m_pendingReceipt.empty())
            {
                finishPending(food.name);
                m_cameraOpen = false;
                show(Page::Lebensmittel);
            }
        }
        ImGui::EndDisabled();
        ImGui::SameLine();
        if (flow::Button("Neu scannen"))
            resetScan();
        ImGui::EndTable();
    }

    void Ui::pageToday()
    {
        if (m_cameraOpen && !m_photoOnly && !m_foodOnly)
            return pageCamera();
        if (m_mensaOpen)
            return pageMensa();
        const Nutrition sum = eaten(m_store.day(m_date));
        const bool stacked = flow::avail() < 600; // untereinander
        const float gap = 30, half = stacked ? flow::avail() : (flow::avail() - gap) / 2;
        meter("Kalorien", "kcal", sum.kcal, m_store.settings.targetKcal, true, half);
        if (!stacked)
            ImGui::SameLine(0, gap);
        meter("Eiweiß", "g", sum.protein, m_store.settings.targetProtein, false, half);
        ImGui::Spacing();

        if (flow::columns("spalten"))
        {
            ImGui::TableNextColumn();
            if (m_editEntry)
                entryForm();
            else
                addForm();
            ImGui::TableNextColumn();
            meals();
            ImGui::EndTable();
        }
    }

    void Ui::meals()
    {
        std::optional<size_t> remove, edit;
        if (beginCard("mahlzeiten"))
        {
            heading("Gegessen");
            if (m_store.day(m_date).entries.empty())
                hint("Noch nichts eingetragen.");
            const auto& entries = m_store.day(m_date).entries; // in der Reihenfolge, wie sie eingetragen wurden
            for (size_t i = 0; i < entries.size(); ++i)
            {
                const Entry& e = entries[i];
                ImGui::PushID(int(i));
                ImGui::Separator();
                if (flow::SmallButton("x"))
                    remove = i;
                ImGui::SetItemTooltip("Eintrag löschen");
                ImGui::SameLine();
                ImGui::TextWrapped("%s", e.title().c_str());
                if (flow::SmallButton("Ändern"))
                    edit = i;
                ImGui::SameLine();
                hint((e.minute >= 0 ? timeText(e.minute) + " · " : "") + kcalText(e.n));
                ImGui::PopID();
            }
        }
        ImGui::EndChild();
        if (remove)
        {
            auto& entries = m_store.edit(m_date).entries;
            if (*remove < entries.size())
                entries.erase(entries.begin() + std::ptrdiff_t(*remove));
            m_editEntry.reset();
            changed();
        }
        else if (edit)
            editEntry(*edit);
    }

    void Ui::editEntry(size_t index)
    {
        const auto& entries = m_store.day(m_date).entries;
        if (index >= entries.size())
            return;
        EntryEdit e{index, entries[index]};
        fillParts(e.entry, m_store.recipes(), m_store.foods());
        const std::string& name = e.entry.name;
        e.single = e.entry.parts.size() == 1 && name.ends_with(" " + e.entry.parts[0].food) && std::isdigit((unsigned char)name[0]);
        if (e.entry.minute >= 0)
            setText(e.time, timeText(e.entry.minute));
        m_editEntry = std::move(e);
        m_partFilter[0] = 0;
        m_partOpen = false;
    }

    void Ui::entryForm()
    {
        EntryEdit& edit = *m_editEntry;
        Entry& e = edit.entry;
        const auto foods = m_store.foods();
        bool save = false, cancel = false;
        if (beginCard("eintrag ändern"))
        {
            heading("Eintrag ändern");
            const auto minute = parseTime(edit.time);
            const bool timeOk = minute || !edit.time[0];
            const bool byParts = !e.parts.empty() || edit.single;
            if (!edit.single)
            {
                char text[160] = "";
                setText(text, e.name);
                ImGui::SetNextItemWidth(flow::rest(50));
                if (flow::InputText("Name", text, sizeof text))
                    e.name = text;
            }
            ImGui::SetNextItemWidth(90);
            flow::InputText("Uhrzeit", edit.time, sizeof edit.time, ImGuiInputTextFlags_AutoSelectAll);
            if (!timeOk)
                hint("Bitte als Uhrzeit wie 12:30 eintragen.");
            if (!byParts)
            {
                inputNumber("kcal", &e.n.kcal, 10, "%.0f", 0, 5000);
                inputNumber("g Eiweiß", &e.n.protein, 1, "%.0f", 0, 500);
            }
            else
            {
                if (!edit.single)
                {
                    ImGui::SameLine(0, 20);
                    const double before = e.portions;
                    if (inputNumber("Portionen", &e.portions, 0.5, "%.4g", 0.05, 20))
                        for (EntryPart& p : e.parts)
                            p.grams *= e.portions / before;
                }
                std::optional<size_t> remove;
                for (size_t i = 0; i < e.parts.size(); ++i)
                {
                    EntryPart& p = e.parts[i];
                    const auto food = std::find_if(foods.begin(), foods.end(), [&](const Food& f) { return f.name == p.food; });
                    const bool known = food != foods.end();
                    ImGui::PushID(int(i));
                    ImGui::Separator();
                    constexpr float size = 78;
                    drawFoodPicture(known ? *food : Food{p.food, 0, 0, 100, "Portion"}, ImGui::GetCursorScreenPos(), size);
                    ImGui::Dummy({size, size});
                    ImGui::SameLine();
                    flow::BeginGroup();
                    flow::TextUnformatted(p.food.c_str());
                    hint(kcalText({p.kcal100 * p.grams / 100, p.protein100 * p.grams / 100}));
                    flow::BeginGroup();
                    ImGui::PushID("menge");
                    gramsInput(known ? &*food : nullptr, p.grams);
                    ImGui::PopID();
                    ImGui::EndGroup();
                    ImGui::SameLine();
                    if (flow::Button("x"))
                        remove = i;
                    ImGui::SetItemTooltip("Nur aus diesem Eintrag entfernen");
                    ImGui::EndGroup();
                    ImGui::PopID();
                }
                if (remove)
                    e.parts.erase(e.parts.begin() + std::ptrdiff_t(*remove));
                ImGui::Separator();
                if (const auto added = searchPart(foods, false))
                    for (const Food& f : foods)
                        if (f.name == added->name)
                            e.parts.push_back({f.name, added->grams, f.kcal100, f.protein100});
                e.sum();
                heading(("Zusammen " + kcalText(e.n)).c_str(), 16);
            }
            ImGui::BeginDisabled(!timeOk || e.n.kcal <= 0);
            save = primary("Speichern");
            ImGui::EndDisabled();
            ImGui::SameLine();
            cancel = flow::Button("Abbrechen");
            hint("Gilt nur für diesen Eintrag, die Mahlzeit selbst bleibt gleich.");
            if (save)
            {
                e.minute = minute.value_or(-1);
                std::erase_if(e.parts, [](const EntryPart& p) { return p.grams <= 0; });
                RecipeData named;
                for (const EntryPart& p : e.parts)
                    named.parts.push_back({p.food, p.grams});
                const auto food = std::find_if(foods.begin(), foods.end(),
                                               [&](const Food& f) { return !e.parts.empty() && f.name == e.parts[0].food; });
                if (edit.single && e.parts.size() == 1)
                    e.name = (food == foods.end() ? number(e.parts[0].grams) + " g" : amountText(*food, e.parts[0].grams)) + " " +
                             e.parts[0].food;
                else if (edit.single || e.name.find_first_not_of(' ') == std::string::npos)
                    e.name = e.parts.empty() ? "Eigener Eintrag" : nameFromParts(named, foods);
            }
        }
        ImGui::EndChild();
        if (save)
        {
            auto& entries = m_store.edit(m_date).entries;
            if (edit.index < entries.size())
                entries[edit.index] = e;
            changed();
        }
        if (save || cancel)
            m_editEntry.reset();
    }

    void Ui::addForm()
    {
        if (beginCard("eintragen"))
        {
            heading("Was hast du gegessen?");
            if (m_camera->available() && primary("Mit der Kamera eintragen"))
                openCamera(false);
            if (flow::Button("Eine Mahlzeit"))
                show(Page::Mahlzeiten);
            ImGui::SameLine();
            if (flow::Button("Mensa Garching"))
                m_mensaOpen = true;
            eatTime();
            const auto foods = m_store.foods();
            ImGui::SetNextItemWidth(-FLT_MIN);
            flow::InputTextWithHint("##suche", "Suchen: Name, Artikelnummer oder PLU", m_filter, sizeof m_filter);
            const auto choose = [&](const Food& f)
            {
                ImGui::PushID(f.name.c_str());
                constexpr float size = 38;
                const ImVec2 p = ImGui::GetCursorScreenPos();
                if (ImGui::Selectable("##zeile", f.name == m_food, 0, {0, size}))
                    chooseFood(f);
                if (ImGui::IsItemVisible())
                {
                    drawFoodPicture(f, p, size);
                    ImDrawList* list = ImGui::GetWindowDrawList();
                    list->AddText({p.x + size + 10, p.y + 2}, kText, f.name.c_str());
                    const std::string info =
                        number(f.kcal100) + " kcal je 100 g" + (f.article.empty() ? "" : " · Art. " + f.article) +
                        (f.plu.empty() ? "" : " · PLU " + f.plu);
                    list->AddText({p.x + size + 10, p.y + 20}, kDim, info.c_str());
                }
                ImGui::PopID();
            };
            const bool found = std::any_of(foods.begin(), foods.end(),
                                           [&](const Food& f) { return matchesFood(f, m_filter); });
            if (ImGui::BeginChild("treffer", {0, 200}, ImGuiChildFlags_Borders))
                for (const Food& f : foods)
                    if (matchesFood(f, m_filter))
                        choose(f);
            if (!found)
                hint(foods.empty() ? "Noch keine Lebensmittel angelegt." : "Nichts gefunden.");
            ImGui::EndChild();
            if (!found && flow::Button("Neu anlegen"))
            {
                // Nur Ziffern gesucht: gehört nach der Länge ins passende Nummernfeld, nicht in den Namen.
                const std::string query = m_filter;
                const bool digits =
                    !query.empty() && query.find_first_not_of("0123456789 ") == std::string::npos;
                Food fresh{digits ? "" : query, 0, 0, 100, "Portion"};
                if (digits)
                    (query.size() >= 12 ? fresh.barcode : query.size() <= 5 ? fresh.plu : fresh.article) = query;
                editFood(withUnit(fresh));
                m_editing.clear();
                m_unitChosen = false;
                show(Page::Lebensmittel);
            }
            const auto it =
                std::find_if(foods.begin(), foods.end(), [&](const Food& f) { return f.name == m_food; });
            if (it != foods.end())
            {
                heading(it->name.c_str(), 16);
                amountInput(it->portionName, it->portion, m_byPiece, m_count, m_grams);
                const Nutrition n = it->forGrams(m_grams);
                hint(std::format("{} · 1 {} = {} g", kcalText(n), it->portionName, number(it->portion)));
                ImGui::BeginDisabled(m_grams <= 0 || !eatMinute());
                if (primary("Eintragen"))
                    add(entryOf(*it, m_grams));
                ImGui::EndDisabled();
            }

            if (ImGui::CollapsingHeader("Nur Kalorien und Eiweiß eintragen"))
            {
                ImGui::PushID("frei");
                ImGui::SetNextItemWidth(220);
                flow::InputText("Name", m_freeName, sizeof m_freeName);
                inputNumber("kcal", &m_freeKcal, 10, "%.0f", 0, 5000);
                inputNumber("g Eiweiß", &m_freeProtein, 1, "%.0f", 0, 500);
                ImGui::BeginDisabled(m_freeKcal <= 0 || !eatMinute());
                if (primary("Eintragen"))
                {
                    add({-1, m_freeName[0] ? m_freeName : "Eigener Eintrag", {m_freeKcal, m_freeProtein}});
                    m_freeName[0] = 0;
                    m_freeKcal = m_freeProtein = 0;
                }
                ImGui::EndDisabled();
                ImGui::PopID();
            }
        }
        ImGui::EndChild();
    }

    void Ui::setPicture(Picture& picture, std::vector<std::uint8_t> bytes)
    {
        picture.bytes = std::move(bytes);
        picture.width = picture.height = 0;
        if (picture.bytes.empty() || !m_upload)
            return;
        const Frame f = m_platform->decodeImage(picture.bytes, 400);
        if (f.width <= 0)
            return;
        picture.texture = m_upload(f, picture.texture);
        picture.width = float(f.width);
        picture.height = float(f.height);
    }

    const Ui::Picture& Ui::savedPicture(const std::string& image)
    {
        const auto [it, isNew] = m_pictures.try_emplace(image);
        // Der Dateiname bleibt beim Austauschen gleich, deshalb nach jeder Änderung neu lesen
        if ((isNew || it->second.version != m_store.imageVersion()) && !image.empty())
        {
            it->second.version = m_store.imageVersion();
            setPicture(it->second, m_store.loadImage(image));
            it->second.bytes.clear();
        }
        return it->second;
    }

    void Ui::drawPicture(const Picture& picture, const std::string& name, ImVec2 pos, float size)
    {
        ImDrawList* list = ImGui::GetWindowDrawList();
        const ImVec2 end{pos.x + size, pos.y + size};
        const float round = size / 7;
        if (picture.width > 0)
        {
            // Ganzes Bild zeigen, Packungen sind oft hochkant
            const float scale = size / std::max(picture.width, picture.height);
            const float w = picture.width * scale, h = picture.height * scale;
            list->AddRectFilled(pos, end, IM_COL32_WHITE, round);
            const ImVec2 a{pos.x + (size - w) / 2, pos.y + (size - h) / 2};
            list->AddImageRounded(picture.texture, a, {a.x + w, a.y + h}, {0, 0}, {1, 1}, IM_COL32_WHITE, round);
            return;
        }
        list->AddRectFilled(pos, end, kTrack, round);
        size_t n = name.empty() ? 0 : 1; // Umlaute sind länger als ein Byte
        while (n < name.size() && (static_cast<unsigned char>(name[n]) & 0xC0) == 0x80)
            ++n;
        const std::string first = name.substr(0, n);
        const ImVec2 t = m_fonts.bold->CalcTextSizeA(size / 2, FLT_MAX, 0, first.c_str());
        list->AddText(m_fonts.bold, size / 2, {pos.x + (size - t.x) / 2, pos.y + (size - t.y) / 2}, kDim,
                      first.c_str());
    }

    void Ui::drawFoodPicture(const Food& food, ImVec2 pos, float size)
    {
        if (ImGui::IsRectVisible(pos, {pos.x + size, pos.y + size}))
            drawPicture(savedPicture(food.image), food.name, pos, size);
    }

    std::string Ui::storePicture(Picture& picture, const std::string& previous, const std::string& food)
    {
        if (picture.bytes.empty())
            return previous;
        const std::string name = m_store.saveImage(picture.bytes, food, previous);
        setPicture(picture, {});
        if (name.empty())
        {
            m_message = "Das Bild konnte nicht gespeichert werden.";
            return previous;
        }
        if (!previous.empty() && previous != name)
            m_store.removeImage(previous);
        return name;
    }

    void Ui::openCamera(bool photoOnly, bool foodOnly)
    {
        resetScan(); // nichts vom letzten Mal übernehmen
        m_foodOnly = foodOnly;
        m_photoOnly = photoOnly;
        m_cameraOpen = true;
    }

    void Ui::pagePhoto()
    {
        m_cameraDrawn = true;
        m_camera->setReceiptMode(false);
        m_animating = true;
        if (m_camera->state() == Camera::State::Off)
        {
            m_frame = {};
            m_camera->start(m_device);
        }
        const auto close = [&]
        {
            m_cameraOpen = false;
            m_camera->stop();
            show(Page::Lebensmittel);
        };
        if (flow::Button("Zurück"))
            return close();
        ImGui::SameLine();
        heading("Foto vom Lebensmittel", 22);
        if (m_camera->takeFrame(m_frame) && m_upload)
            m_texture = m_upload(m_frame, m_texture);
        const auto state = m_camera->state();
        if (state == Camera::State::Denied)
            ImGui::TextWrapped("Kein Zugriff auf die Kamera. Erlauben unter: Systemeinstellungen, Datenschutz & "
                               "Sicherheit, Kamera. Danach die App neu starten.");
        else if (state == Camera::State::Failed)
            ImGui::TextWrapped("Die Kamera konnte nicht gestartet werden.");
        else
            hint("Gespeichert wird nur der helle Ausschnitt in der Mitte, und nur auf diesem Mac.");
        if (m_frame.width <= 0)
            return;
        if (primary("Foto machen"))
        {
            setPicture(m_newPicture, m_platform->encodeSquare(m_frame));
            return close();
        }
        const float w = std::min(ImGui::GetContentRegionAvail().x, 760.f);
        const float h = w * float(m_frame.height) / float(m_frame.width);
        const ImVec2 p = ImGui::GetCursorScreenPos();
        ImDrawList* list = ImGui::GetWindowDrawList();
        if (m_texture)
            list->AddImage(m_texture, p, {p.x + w, p.y + h});
        const float edge = (w - std::min(w, h)) / 2;
        list->AddRectFilled(p, {p.x + edge, p.y + h}, IM_COL32(0, 0, 0, 150));
        list->AddRectFilled({p.x + w - edge, p.y}, {p.x + w, p.y + h}, IM_COL32(0, 0, 0, 150));
        ImGui::Dummy({w, h});
    }

    void Ui::chooseFood(const Food& food)
    {
        m_food = food.name;
        m_grams = food.portion;
        m_count = 1;
        m_byPiece = food.portionName != "Portion"; // Brötchen zählt man, Kartoffeln wiegt man
    }

    void Ui::startArticle(int number, const std::string& food)
    {
        m_article = {};
        m_article.number = number;
        m_article.food = food;
        if (food.empty())
        {
            clearSearch();
            m_foodStatus = "Suche Artikelnummer " + std::to_string(number) + " ...";
        }
        logLine("Artikelnummer " + std::to_string(number) + " wird gesucht" + (food.empty() ? "" : " für " + food));
        if (!m_germanLoaded)
        {
            m_germanLoaded = true;
            m_german = readGermanIndex(m_store.loadGermanIndex());
        }
        if (number >= 10'000'000) // lange Nummern stehen in der Adresse der deutschen Seite
        {
            m_article.stage = ArticleSearch::Stage::German;
            m_articleDownload.start(m_http, "https://www.lidl.de/p/p" + std::to_string(number));
            return;
        }
        if (const GermanArticle* g = m_german.find(number))
        {
            m_article.name = g->name;
            m_article.picture = g->image;
            m_article.barcodes = g->barcodes;
        }
        if (m_lidl.empty())
            m_lidl = readLidlIndex(m_store.loadLidlIndex());
        const int age = m_store.lidlIndexAge();
        const bool known = m_lidl.contains(number) || !m_article.name.empty();
        // Neu laden, wenn es fehlt, alt ist oder die Nummer noch nicht kennt
        if (!m_lidlFresh && (m_lidl.empty() || age < 0 || age >= 7 || (!known && age >= 1)))
        {
            m_article.stage = ArticleSearch::Stage::Index;
            m_articleDownload.start(m_http, kLidlIndexUrl);
        }
        else
            askSwiss();
    }

    void Ui::askSwiss()
    {
        const auto it = m_lidl.find(m_article.number);
        if (it == m_lidl.end())
            return askBarcode();
        if (m_article.name.empty())
            m_article.name = it->second.name;
        if (m_article.picture.empty())
            m_article.picture = it->second.image;
        m_article.stage = ArticleSearch::Stage::Swiss;
        m_articleDownload.start(m_http, it->second.page);
    }

    void Ui::askBarcode()
    {
        if (m_article.per100 || m_article.barcodes.empty())
            return askImage();
        m_article.barcode = m_article.barcodes.back();
        m_article.barcodes.pop_back();
        m_article.stage = ArticleSearch::Stage::Barcode;
        m_articleDownload.start(m_http, productUrl(m_article.barcode));
    }

    void Ui::askImage()
    {
        if (m_article.picture.empty())
            return finishArticle();
        m_article.stage = ArticleSearch::Stage::Image;
        m_articleDownload.start(m_http, m_article.picture);
    }

    void Ui::startNames(const std::string& name)
    {
        m_article.stage = ArticleSearch::Stage::Names;
        m_article.name = name.substr(0, name.find(" (")); // Zusätze wie "(trocken)" finden nichts
        closePictures();
        clearSearch();
        m_foodStatus.clear();
        m_searchName = m_article.name;
        m_searchState[size_t(Provider::OpenFoodFacts)] = "sucht ...";
        addTable(Provider::Germany);
        addTable(Provider::Switzerland);
        m_articleDownload.start(m_http, productSearchUrl(m_article.name));
    }

    void Ui::clearSearch()
    {
        m_suggestions.clear();
        m_searchName.clear();
        m_taken.clear();
        m_searchState = {};
    }

    // So heißen die beiden Antworten der Schweizer Datenbank im Datenordner
    static constexpr const char* kSwissKcalFile = "schweiz-kalorien.json";
    static constexpr const char* kSwissProteinFile = "schweiz-eiweiss.json";

    void Ui::addTable(Provider from)
    {
        std::string& state = m_searchState[size_t(from)];
        if (from == Provider::Switzerland && m_swiss100.empty())
        {
            const auto read = [&](const char* file)
            {
                const std::string path = m_store.originalPath(file);
                std::ifstream in(path, std::ios::binary);
                return path.empty() ? std::string() : std::string(std::istreambuf_iterator<char>(in), {});
            };
            m_swiss100 = parseSwissTable(read(kSwissKcalFile), read(kSwissProteinFile));
            if (m_swiss100.empty()) // einmal laden, danach geht es ohne Internet
            {
                state = "wird einmalig geladen ...";
                if (!m_swissDownload.busy())
                {
                    m_swissKcal.clear();
                    m_swissDownload.start(m_http, kSwissKcalUrl);
                }
                return;
            }
        }
        if (from == Provider::Germany && m_german100.empty())
        {
            state = "wird geladen ...";
            if (m_blsReading.valid() || m_blsDownload.busy())
                return;
            if (const std::string path = m_store.originalPath("BLS_"); !path.empty())
                m_blsReading = std::async(std::launch::async, [path]
                {
                    std::ifstream in(path, std::ios::binary);
                    std::stringstream bytes;
                    bytes << in.rdbuf();
                    return Reading{parseBls(bytes.str(), inflateRaw), "", ""};
                });
            else
                loadBls();
            return;
        }
        const FoodTable& table = from == Provider::Germany ? m_german100 : m_swiss100;
        state.clear();
        for (const Food& f : searchTable(table, m_searchName))
        {
            Suggestion s;
            s.name = f.name;
            s.per100 = Nutrition{f.kcal100, f.protein100};
            s.from = from;
            m_suggestions.push_back(std::move(s));
        }
    }

    void Ui::loadBls()
    {
        m_searchState[size_t(Provider::Germany)] = "wird einmalig geladen, 14 MB ...";
        m_blsFile.clear();
        m_blsDownload.start(m_http, kBlsPageUrl);
    }

    void Ui::updateBls()
    {
        const auto finished = [&](bool ok)
        {
            if (m_searchName.empty())
                return;
            if (ok)
                addTable(Provider::Germany);
            else
                m_searchState[size_t(Provider::Germany)] = "nicht erreichbar";
        };
        if (auto done = m_blsDownload.take())
        {
            if (m_blsFile.empty()) // erst die Seite mit dem Link, dann die Datei
            {
                const std::string url = done->status == 200 ? blsFileUrl(done->text) : "";
                m_blsFile = blsFileName(url);
                if (m_blsFile.empty())
                    return finished(false);
                m_blsDownload.start(m_http, url);
                return;
            }
            if (done->status != 200)
                return finished(false);
            m_blsReading = std::async(std::launch::async, [file = m_blsFile, bytes = std::move(done->text)]() mutable
            {
                FoodTable table = parseBls(bytes, inflateRaw);
                return Reading{std::move(table), file, std::move(bytes)};
            });
        }
        if (!m_blsReading.valid() || m_blsReading.wait_for(std::chrono::seconds(0)) != std::future_status::ready)
            return;
        Reading r = m_blsReading.get();
        m_german100 = std::move(r.table);
        logLine("Bundeslebensmittelschlüssel: " + std::to_string(m_german100.size()) + " Lebensmittel");
        if (m_german100.empty() && r.file.empty())
            return loadBls(); // gespeicherte Datei ist kaputt: neu laden
        if (!m_german100.empty() && !r.file.empty())
            m_store.saveOriginal(r.file, r.original);
        finished(!m_german100.empty());
    }

    void Ui::updateTables()
    {
        updateBls();
        auto done = m_swissDownload.take();
        if (!done)
            return;
        if (done->status == 200 && m_swissKcal.empty())
        {
            m_swissKcal = std::move(done->text);
            m_swissDownload.start(m_http, kSwissProteinUrl);
            return;
        }
        if (done->status == 200)
            m_swiss100 = parseSwissTable(m_swissKcal, done->text);
        logLine("Schweizer Nährwertdatenbank: " + std::to_string(m_swiss100.size()) + " Lebensmittel");
        if (!m_swiss100.empty())
        {
            m_store.saveOriginal(kSwissKcalFile, m_swissKcal);
            m_store.saveOriginal(kSwissProteinFile, done->text);
        }
        m_swissKcal.clear();
        if (m_searchName.empty())
            return;
        if (m_swiss100.empty())
            m_searchState[size_t(Provider::Switzerland)] = "nicht erreichbar";
        else
            addTable(Provider::Switzerland);
    }

    void Ui::providerChips(const char* id, int& selected, std::span<const char* const> names, std::span<const char* const> tips,
                           const std::vector<int>& counts)
    {
        ImGui::PushID(id);
        int all = 0;
        for (const int n : counts)
            all += n;
        for (int i = -1; i < int(names.size()); ++i)
        {
            const std::string label = std::string(i < 0 ? "Alle" : names[size_t(i)]) + " (" +
                                      std::to_string(i < 0 ? all : counts[size_t(i)]) + ")";
            if (i >= 0)
            {
                const float width = ImGui::CalcTextSize(label.c_str()).x + ImGui::GetStyle().FramePadding.x * 2;
                ImGui::SameLine();
                if (ImGui::GetContentRegionAvail().x < width)
                    ImGui::NewLine();
            }
            const bool active = selected == i;
            if (active)
                ImGui::PushStyleColor(ImGuiCol_Button, ImGui::GetStyleColorVec4(ImGuiCol_ButtonActive));
            if (flow::Button((label + "###anbieter" + std::to_string(i)).c_str()))
                selected = i;
            if (active)
                ImGui::PopStyleColor();
            if (i >= 0)
                ImGui::SetItemTooltip("%s", tips[size_t(i)]);
        }
        ImGui::PopID();
    }

    void Ui::closePictures()
    {
        for (PictureChoice& c : m_choices)
            if (c.thumb.texture)
                m_freeTextures.push_back(c.thumb.texture);
        m_choices.clear();
        m_pictureState = {};
        m_pictureTaken.clear();
        m_picturesOpen = false;
    }

    void Ui::startPictures(const std::string& name)
    {
        clearSearch();
        closePictures();
        m_picturesOpen = true;
        const std::string query = name.substr(0, name.find(" (")); // "(trocken)" findet nichts
        setText(m_pictureName, query);
        logLine("Bildersuche: " + query);
        if (m_lidl.empty())
            m_lidl = readLidlIndex(m_store.loadLidlIndex());
        if (!m_germanLoaded)
        {
            m_germanLoaded = true;
            m_german = readGermanIndex(m_store.loadGermanIndex());
        }
        for (int i = 0; i < kPictureSources; ++i)
        {
            const auto source = PictureSource(i);
            auto& state = m_pictureState[size_t(i)];
            m_pictureSearch[size_t(i)].cancel(); // Antwort einer früheren Suche nicht mehr annehmen
            if (source == PictureSource::LidlGermany)
            {
                addPictures(lidlPictures(m_german, query));
                if (m_german.articles.empty())
                    state = "noch kein Verzeichnis";
            }
            else if (source == PictureSource::LidlSwiss && !m_lidl.empty())
                addPictures(lidlPictures(m_lidl, query));
            else
            {
                state = "sucht ...";
                m_pictureSearch[size_t(i)].start(m_http, source == PictureSource::LidlSwiss ? kLidlIndexUrl
                                                                                    : pictureSearchUrl(source, query));
            }
        }
    }

    void Ui::addPictures(std::vector<PictureHit> hits)
    {
        for (PictureHit& h : hits)
        {
            PictureChoice c;
            static_cast<PictureHit&>(c) = std::move(h);
            m_choices.push_back(std::move(c));
        }
    }

    void Ui::updatePictures()
    {
        if (!m_picturesOpen)
            return;
        for (int i = 0; i < kPictureSources; ++i)
            if (auto done = m_pictureSearch[size_t(i)].take())
            {
                const auto source = PictureSource(i);
                const bool ok = done->status == 200;
                m_pictureState[size_t(i)] = ok ? "" : done->status == 429 ? "gerade überlastet, bitte später nochmal" : "nicht erreichbar";
                if (ok && source == PictureSource::LidlSwiss)
                {
                    m_lidl = parseLidlIndex(done->text);
                    if (!m_lidl.empty())
                        m_store.saveLidlIndex(lidlIndexText(m_lidl));
                    addPictures(lidlPictures(m_lidl, m_pictureName));
                }
                else if (ok)
                    addPictures(parsePictures(source, done->text));
            }
        // Vorschaubilder nach und nach, höchstens vier gleichzeitig, und nur vom gewählten Anbieter
        auto loading = std::count_if(m_choices.begin(), m_choices.end(),
                                     [](const PictureChoice& c) { return c.state == PictureChoice::State::Loading; });
        for (PictureChoice& c : m_choices)
        {
            if (c.state == PictureChoice::State::Waiting && loading < 4 && (m_pictureSource < 0 || m_pictureSource == int(c.from)))
            {
                c.state = PictureChoice::State::Loading;
                c.download.start(m_http, c.url);
                ++loading;
            }
            if (c.state != PictureChoice::State::Loading)
                continue;
            auto done = c.download.take();
            if (!done)
                continue;
            c.state = PictureChoice::State::Failed;
            if (done->status != 200)
                continue;
            const std::vector<std::uint8_t> bytes(done->text.begin(), done->text.end());
            if (isPlaceholder(bytes) || std::any_of(m_choices.begin(), m_choices.end(), [&](const PictureChoice& o)
                                                    { return !bytes.empty() && o.thumb.bytes == bytes; }))
            {
                c.state = PictureChoice::State::Useless; // "Bild folgt" oder schon in der Liste
                continue;
            }
            if (!m_freeTextures.empty())
            {
                c.thumb.texture = m_freeTextures.back();
                m_freeTextures.pop_back();
            }
            setPicture(c.thumb, bytes);
            if (c.thumb.width > 0)
                c.state = PictureChoice::State::Ready;
        }
        std::erase_if(m_choices, [](const PictureChoice& c) { return c.state == PictureChoice::State::Useless; });
    }

    void Ui::pictureList()
    {
        if (!m_picturesOpen)
            return;
        static constexpr const char* names[kPictureSources]{"Lidl Schweiz", "Lidl Deutschland", "Open Food Facts", "Wikipedia", "Openverse"};
        static constexpr const char* tips[kPictureSources]{
            "Produktbilder aus dem Schweizer Sortiment, am größten.", "Bilder der wenigen Filialartikel auf lidl.de.",
            "Fotos echter Packungen, von Freiwilligen gemacht.", "Bilder aus Artikeln, gut für Loses wie Ei oder Brokkoli.",
            "Suche über viele Sammlungen freier Fotos."};
        heading("Bild aussuchen");
        ImGui::SameLine();
        if (flow::SmallButton("Schließen"))
            return closePictures();
        ImGui::SetNextItemWidth(260);
        const bool enter = flow::InputTextWithHint("##bildname", "Suchen, z. B. Brokkoli", m_pictureName, sizeof m_pictureName,
                                                    ImGuiInputTextFlags_EnterReturnsTrue);
        ImGui::SameLine();
        ImGui::BeginDisabled(!m_pictureName[0]);
        const bool again = flow::Button("Suchen");
        ImGui::EndDisabled();
        if (m_pictureName[0] && (enter || again))
            startPictures(std::string(m_pictureName));

        std::vector<int> counts(kPictureSources);
        for (const PictureChoice& c : m_choices)
            ++counts[size_t(c.from)];
        providerChips("bilder", m_pictureSource, names, tips, counts);
        for (int i = 0; i < kPictureSources; ++i)
            if (!m_pictureState[size_t(i)].empty() && (m_pictureSource < 0 || m_pictureSource == i))
                hint(std::string(names[i]) + ": " + m_pictureState[size_t(i)]);

        bool any = false;
        if (ImGui::BeginChild("bilder", {0, 420}, ImGuiChildFlags_Borders))
        {
            constexpr float size = 132;
            const float line = ImGui::GetTextLineHeight(), gap = ImGui::GetStyle().ItemSpacing.x;
            const int columns = std::max(1, int((ImGui::GetContentRegionAvail().x + gap) / (size + gap)));
            for (int from = 0; from < kPictureSources; ++from) // nach Anbieter gruppiert
            {
                if ((m_pictureSource >= 0 && m_pictureSource != from) || !counts[size_t(from)])
                    continue;
                any = true;
                if (m_pictureSource < 0)
                    ImGui::SeparatorText(names[from]);
                int column = 0;
                for (size_t i = 0; i < m_choices.size(); ++i)
                {
                    PictureChoice& c = m_choices[i];
                    if (int(c.from) != from)
                        continue;
                    if (column++ % columns)
                        ImGui::SameLine();
                    ImGui::PushID(int(i));
                    const ImVec2 at = ImGui::GetCursorScreenPos();
                    const ImVec2 end{at.x + size, at.y + size + line * 2 + 2};
                    const bool ready = c.state == PictureChoice::State::Ready;
                    if (ImGui::InvisibleButton("bild", {size, end.y - at.y}) && ready)
                    {
                        m_pictureTaken = c.url;
                        setPicture(m_newPicture, c.thumb.bytes);
                        m_foodStatus = std::string("Bild von ") + names[from] + " übernommen. Mit „Speichern“ behalten.";
                        logLine("Bild übernommen: " + c.name + ", " + c.url);
                    }
                    ImGui::SetItemTooltip("%s", c.name.c_str());
                    if (ImGui::IsItemVisible())
                    {
                        drawPicture(c.thumb, c.name, at, size);
                        ImDrawList* list = ImGui::GetWindowDrawList();
                        if (!ready)
                            list->AddText({at.x + 6, at.y + size - line - 4}, kDim,
                                          c.state == PictureChoice::State::Failed ? "nicht ladbar" : "lädt ...");
                        if (m_pictureTaken == c.url)
                            list->AddRect(at, {at.x + size, at.y + size}, ImGui::GetColorU32(ImGuiCol_ButtonActive), size / 7, 4.0f, 0);
                        list->PushClipRect(at, end, true); // lange Namen nach zwei Zeilen abschneiden
                        list->AddText(ImGui::GetFont(), ImGui::GetFontSize(), {at.x, at.y + size + 2}, kText, c.name.c_str(), nullptr, size);
                        list->PopClipRect();
                    }
                    ImGui::PopID();
                }
            }
        }
        if (!any)
            hint("Keine Bilder.");
        ImGui::EndChild();
        ImGui::Spacing();
    }

    void Ui::suggestionList()
    {
        if (m_searchName.empty())
            return;
        static constexpr const char* names[kProviders]{"Open Food Facts", "Deutschland", "Schweiz"};
        static constexpr const char* tips[kProviders]{
            "Echte Produkte mit Marke, von Freiwilligen eingetragen. Kann Fehler enthalten.",
            "Bundeslebensmittelschlüssel vom Max Rubner-Institut. Geprüfte Werte, ohne Marken.",
            "Schweizer Nährwertdatenbank vom BLV. Geprüfte Werte, ohne Marken."};
        heading(("Treffer für „" + m_searchName + "“").c_str());
        ImGui::SameLine();
        if (flow::SmallButton("Schließen"))
            return clearSearch();
        hint("Anbieter wählen, dann einen Treffer anklicken. Die Werte kommen links ins Formular.");
        std::vector<int> counts(kProviders);
        for (const Suggestion& s : m_suggestions)
            ++counts[size_t(s.from)];
        providerChips("werte", m_provider, names, tips, counts);
        for (int i = 0; i < kProviders; ++i)
            if (!m_searchState[size_t(i)].empty() && (m_provider < 0 || m_provider == i))
                hint(std::string(names[i]) + ": " + m_searchState[size_t(i)]);

        bool any = false;
        if (ImGui::BeginChild("vorschläge", {0, 360}, ImGuiChildFlags_Borders))
            for (int from = 0; from < kProviders; ++from) // nach Anbieter gruppiert
            {
                if (m_provider >= 0 && m_provider != from)
                    continue;
                bool first = true;
                for (size_t i = 0; i < m_suggestions.size(); ++i)
                {
                    const Suggestion& s = m_suggestions[i];
                    if (int(s.from) != from)
                        continue;
                    if (std::exchange(first, false) && m_provider < 0)
                        ImGui::SeparatorText(names[from]);
                    any = true;
                    ImGui::PushID(int(i));
                    const std::string id = std::to_string(from) + s.name + number(s.per100->kcal);
                    const float width = ImGui::GetContentRegionAvail().x;
                    const float text = ImGui::CalcTextSize(s.name.c_str(), nullptr, false, width).y;
                    const ImVec2 at = ImGui::GetCursorScreenPos();
                    if (ImGui::Selectable("##treffer", m_taken == id, 0, {0, text + ImGui::GetTextLineHeightWithSpacing()}))
                    {
                        m_taken = id;
                        m_newKcal = s.per100->kcal;
                        m_newProtein = s.per100->protein;
                        m_foodStatus = "Übernommen: " + s.name + " (" + names[from] + "). Wenn es passt, speichern.";
                    }
                    ImDrawList* list = ImGui::GetWindowDrawList();
                    list->AddText(ImGui::GetFont(), ImGui::GetFontSize(), at, kText, s.name.c_str(), nullptr, width);
                    list->AddText({at.x, at.y + text}, kDim, (kcalText(*s.per100) + " je 100 g").c_str());
                    ImGui::PopID();
                }
            }
        if (!any)
            hint("Keine Treffer.");
        ImGui::EndChild();
        ImGui::Spacing();
    }

    void Ui::updateArticle()
    {
        updateTables();
        updatePictures();
        using Stage = ArticleSearch::Stage;
        // Kurz warten, damit nicht jede einzelne Ziffer gesucht wird
        if (m_articleAt > 0 && ImGui::GetTime() >= m_articleAt)
        {
            m_articleAt = 0;
            if (const int number = lidlNumber(m_newArticle))
                startArticle(number, "");
        }
        if (m_article.stage == Stage::Idle)
        {
            updateGerman();
            return fillSavedFoods();
        }
        auto done = m_articleDownload.take();
        if (!done)
            return;
        const bool ok = done->status == 200;
        switch (m_article.stage)
        {
        case Stage::Index:
            m_lidlFresh = true;
            if (LidlIndex index = ok ? parseLidlIndex(done->text) : LidlIndex{}; !index.empty())
            {
                m_lidl = std::move(index);
                m_store.saveLidlIndex(lidlIndexText(m_lidl));
                logLine("Lidl-Verzeichnis geladen: " + std::to_string(m_lidl.size()) + " Artikel");
            }
            else
                logLine("Lidl-Verzeichnis konnte nicht geladen werden");
            return askSwiss();
        case Stage::Swiss:
            if (const auto a = ok ? parseLidlPage(done->text) : std::nullopt; a && a->number == m_article.number)
            {
                m_article.plu = a->plu;
                m_article.grams = a->piece() ? a->grams : 0;
                m_article.per100 = a->per100;
                m_article.source = "Lidl Schweiz";
            }
            else
                logLine("Produktseite nicht lesbar, Artikelnummer " + std::to_string(m_article.number));
            return askBarcode();
        case Stage::German:
            if (const auto a = ok ? parseGermanPage(done->text) : std::nullopt;
                a && a->id == std::to_string(m_article.number))
            {
                m_article.name = a->name;
                m_article.picture = a->image;
                m_article.barcodes = a->barcodes;
                m_article.per100 = a->per100;
                m_article.source = "Lidl Deutschland";
                if (a->per100 && a->barcodes.size() == 1)
                    m_article.barcode = a->barcodes[0];
            }
            return askBarcode();
        case Stage::Barcode:
            if (!ok && done->status != 404 && ++m_article.failed <= 2) // überlastet: gleich nochmal
            {
                m_articleDownload.start(m_http, productUrl(m_article.barcode));
                return;
            }
            if (const auto p = ok ? parseProduct(done->text) : std::nullopt; p && p->per100 && p->per100->kcal > 0)
            {
                m_article.failed = 0;
                m_article.per100 = p->per100;
                m_article.source = "Open Food Facts, Barcode " + m_article.barcode;
            }
            else
                m_article.barcode.clear();
            return askBarcode();
        case Stage::Image:
            if (ok)
                m_article.image.assign(done->text.begin(), done->text.end());
            if (isPlaceholder(m_article.image))
                m_article.image.clear();
            return finishArticle();
        case Stage::Names:
            m_article.stage = Stage::Idle;
            if (ok)
                for (Product& p : parseProductSearch(done->text, m_article.name))
                    m_suggestions.push_back({std::move(p), Provider::OpenFoodFacts});
            m_searchState[size_t(Provider::OpenFoodFacts)] = ok ? "" : "nicht erreichbar";
            logLine("Namenssuche: " + std::to_string(m_suggestions.size()) + " Treffer");
            return;
        case Stage::Idle:
            return;
        }
    }

    void Ui::finishArticle()
    {
        const ArticleSearch found = std::exchange(m_article, {});
        const ArticleSearch& a = found;
        const std::string& name = found.name;
        logLine(std::format("Artikelnummer {}: {}{}", found.number, name.empty() ? "nicht gefunden" : name,
                            a.per100 ? std::format(", {:.0f} kcal, {:.1f} g Eiweiß ({})", a.per100->kcal,
                                                   a.per100->protein, a.source)
                                     : std::string(", ohne Nährwerte")));
        if (!found.food.empty())
        {
            const auto& own = m_store.ownFoods();
            const auto it = std::find_if(own.begin(), own.end(), [&](const Food& f) { return f.name == found.food; });
            // Inzwischen geändert oder gelöscht: nichts anfassen
            if (it == own.end() || !a.per100 || it->kcal100 > 0 || lidlNumber(it->article) != found.number)
                return;
            Food food = *it;
            food.kcal100 = a.per100->kcal;
            food.protein100 = a.per100->protein;
            if (a.grams > 0 && food.portionName == "Portion" && food.portion == 100)
            {
                food.portionName = "Stück";
                food.portion = a.grams;
            }
            if (food.plu.empty())
                food.plu = a.plu;
            if (food.barcode.empty())
                food.barcode = a.barcode;
            if (food.image.empty() && m_platform->decodeImage(found.image, 64).width > 0)
                food.image = m_store.saveImage(found.image, food.name);
            m_store.addFood(food);
            if (m_editing == food.name)
                editFood(food);
            m_foodStatus = "Nährwerte zu „" + food.name + "“ über die Artikelnummer ergänzt.";
            changed();
            return;
        }

        if (lidlNumber(m_newArticle) != found.number) // Nummer wurde inzwischen geändert
        {
            m_foodStatus.clear();
            return;
        }
        // Nur Leeres ausfüllen, selbst Eingetragenes bleibt.
        if (!m_newName[0])
            setText(m_newName, name);
        if (!m_newPlu[0])
            setText(m_newPlu, a.plu);
        if (!m_newBarcode[0])
            setText(m_newBarcode, a.barcode);
        if (m_newPicture.bytes.empty() && m_newImage.empty() && m_platform->decodeImage(found.image, 64).width > 0)
            setPicture(m_newPicture, found.image);
        if (a.grams > 0 && m_newUnit == "Portion" && m_newPortion == 100)
        {
            m_newUnit = "Stück";
            m_newPortion = a.grams;
            m_unitChosen = true;
        }
        else if (!m_unitChosen && !name.empty())
        {
            const Food f = withUnit({name, 0, 0, 100, "Portion"});
            m_newUnit = f.portionName;
            m_newPortion = f.portion;
        }
        if (m_newKcal > 0)
            m_foodStatus = name.empty() ? "" : "Gefunden bei Lidl: " + name + ". Deine Werte bleiben.";
        else if (a.per100)
        {
            m_newKcal = a.per100->kcal;
            m_newProtein = a.per100->protein;
            m_foodStatus = "Gefunden bei Lidl: " + name + ". Nährwerte: " + a.source + ". Bitte kurz prüfen und speichern.";
        }
        else if (a.failed > 0)
            m_foodStatus = "Gefunden bei Lidl: " + name + ". Open Food Facts antwortet gerade nicht, deshalb fehlen die "
                           "Nährwerte. Versuch es später nochmal.";
        else if (const std::string query = name.empty() ? std::string(m_newName) : name; !query.empty())
            startNames(query);
        else
            m_foodStatus = m_lidl.empty() && m_german.articles.empty() ? "Das Lidl-Verzeichnis ist nicht erreichbar."
                                          : "Diese Artikelnummer steht nicht in den Lidl-Verzeichnissen. Trage einen Namen ein, dann "
                                            "suche ich danach.";
    }

    // Läuft nur, wenn in dieser Sitzung eine Artikelnummer gesucht wurde. Die Artikelnummer steht bei Lidl Deutschland
    // erst auf der Produktseite, deshalb werden neue Seiten einzeln und mit Pausen gelesen.
    void Ui::updateGerman()
    {
        const double now = ImGui::GetTime();
        if (!m_germanLoaded || now < m_germanAt)
            return;
        const auto today = std::chrono::sys_days(m_today);
        if (!m_germanChecked)
        {
            m_germanChecked = true;
            const auto last = parseDate(m_german.date);
            if (last && (today - std::chrono::sys_days(*last)).count() < 7)
                return;
            m_germanSitemap = true;
            m_germanDownload.start(m_http, kGermanSitemapUrl);
            return;
        }
        if (auto done = m_germanDownload.take())
        {
            const bool gone = done->status == 404 && !m_germanSitemap; // Seite gibt es nicht mehr, einfach weiter
            if (done->status != 200 && !gone)
            {
                logLine("Lidl Deutschland antwortet nicht, weiter beim nächsten Start");
                m_germanSitemap = false;
                m_germanQueue.clear();
                return;
            }
            if (m_germanSitemap)
            {
                m_germanSitemap = false;
                std::set<std::string> known;
                for (const GermanArticle& a : m_german.articles)
                    known.insert(a.id);
                const auto pages = germanPages(unpackGzip(done->text));
                for (const std::string& page : pages)
                    if (!known.contains(germanId(page)))
                        m_germanQueue.push_back(page);
                logLine(std::format("Lidl Deutschland: {} Artikel, {} neu", pages.size(), m_germanQueue.size()));
                if (pages.empty())
                    return;
            }
            else if (!m_germanQueue.empty())
            {
                GermanArticle a = parseGermanPage(done->text).value_or(GermanArticle{});
                a.id = germanId(m_germanQueue.back()); // auch Unlesbares merken, sonst wird es immer wieder geladen
                m_germanQueue.pop_back();
                for (const int number : a.numbers)
                    m_articleTried.erase(number);
                m_german.articles.push_back(std::move(a));
            }
            if (m_germanQueue.empty())
                m_german.date = isoDate(m_today);
            if (m_germanQueue.size() % 20 == 0)
                m_store.saveGermanIndex(germanIndexText(m_german));
            m_germanAt = now + 1.5;
            return;
        }
        if (!m_germanQueue.empty() && !m_germanDownload.busy())
            m_germanDownload.start(m_http, m_germanQueue.back());
    }

    void Ui::fillSavedFoods()
    {
        for (const Food& f : m_store.ownFoods())
            if (const int number = lidlNumber(f.article);
                f.kcal100 <= 0 && f.protein100 <= 0 && number && f.name != m_editing && m_articleTried.insert(number).second)
                return startArticle(number, f.name);
    }

    void Ui::editFood(const Food& food)
    {
        m_newUnit = food.portionName;
        m_unitChosen = !food.name.empty();
        setText(m_newName, food.name);
        m_editing = food.name;
        setText(m_newBarcode, food.barcode);
        m_newImage = food.image;
        setPicture(m_newPicture, {});
        setText(m_newArticle, food.article);
        setText(m_newPlu, food.plu);
        m_newKcal = food.kcal100;
        m_newProtein = food.protein100;
        m_newPortion = food.portion;
        m_foodStatus.clear();
        clearSearch();
        closePictures();
        m_articleAt = food.kcal100 <= 0 && lidlNumber(food.article) ? ImGui::GetTime() : 0;
    }

    void Ui::applyLookup(ProductLookup::Result& found)
    {
        if (!found.product)
        {
            m_foodStatus = found.online ? "Diesen Barcode kennt Open Food Facts nicht."
                                        : "Open Food Facts ist nicht erreichbar (" + found.error + ").";
            return;
        }
        // Nur Leeres ausfüllen, selbst Eingetragenes bleibt.
        const Product& p = *found.product;
        if (!m_newName[0])
            setText(m_newName, p.name);
        if (p.per100 && m_newKcal == 0 && m_newProtein == 0)
        {
            m_newKcal = p.per100->kcal;
            m_newProtein = p.per100->protein;
        }
        if (!m_unitChosen)
        {
            const Food f = withUnit({p.name, 0, 0, p.portion, "Portion"});
            m_newUnit = f.portionName;
            m_newPortion = f.portion;
        }
        const bool image = !found.image.empty();
        if (image)
            setPicture(m_newPicture, std::move(found.image));
        m_foodStatus =
            std::string(image ? "Bild gefunden." : "Gefunden, aber ohne Bild.") + " Bitte prüfen und speichern.";
    }

    void Ui::finishPending(const std::string& food)
    {
        if (m_pendingReceipt.empty())
            return;
        m_store.assignReceipt(m_pendingReceipt, food);
        m_pendingReceipt.clear();
        changed();
        storeReceipt();
    }

    void Ui::receiptRow(const ReceiptItem& item, const std::vector<Food>& foods)
    {
        const auto assign = [&](const std::string& food)
        {
            m_store.assignReceipt(item.name, food);
            changed();
            storeReceipt();
        };
        ImGui::Separator();
        const auto target = m_store.receiptFood(item.name);
        const std::string guess = target ? "" : suggestFood(item.name, foods);
        const std::string shown = target ? *target : guess;
        const auto food = std::find_if(foods.begin(), foods.end(), [&](const Food& f) { return f.name == shown; });

        constexpr float size = 44;
        const ImVec2 p = ImGui::GetCursorScreenPos();
        if (food != foods.end())
            drawFoodPicture(*food, p, size);
        else
            drawPicture({}, target ? "–" : "?", p, size);
        ImGui::Dummy({size, size});
        ImGui::SameLine();
        flow::BeginGroup();
        ImGui::TextWrapped("%s", (item.name + "  ·  " + number(item.price, 2) + " €").c_str());
        if (target)
        {
            hint(target->empty() ? "Kein Lebensmittel" : "Ist: " + *target);
            ImGui::SameLine();
            if (flow::SmallButton("Ändern"))
            {
                m_store.forgetReceipt(item.name);
                changed();
                storeReceipt();
            }
        }
        else
        {
            if (!guess.empty())
            {
                if (primary(("Das ist: " + guess).c_str()))
                    assign(guess);
            }
            else
                hint("Kenne ich noch nicht.");
            if (flow::SmallButton("Neu anlegen"))
            {
                editFood(withUnit({item.name, 0, 0, 100, "Portion"}));
                m_editing.clear();
                m_unitChosen = false;
                m_pendingReceipt = item.name;
            }
            ImGui::SameLine();
            if (flow::SmallButton("Aus Liste wählen"))
            {
                m_receiptFilter[0] = 0;
                ImGui::OpenPopup("wählen");
            }
            ImGui::SameLine();
            if (flow::SmallButton("Kein Lebensmittel"))
                assign("");
            if (const auto food = pickFood("wählen"))
                assign(food->name);
        }
        ImGui::EndGroup();
    }

    void Ui::keepFrame(ScanLog& log, size_t items)
    {
        if (items <= log.items || m_frame.width <= 0)
            return;
        log.items = items;
        const double now = ImGui::GetTime();
        auto image = m_platform->encodeFrame(m_frame);
        if (image.empty())
            return;
        // Kurz nacheinander Erkanntes ist dasselbe Stück Zettel, da reicht das letzte Bild.
        if (!log.images.empty() && (now - log.taken < 1.5 || log.images.size() >= 12))
            log.images.back() = std::move(image);
        else
            log.images.push_back(std::move(image));
        log.taken = now;
    }

    void Ui::saveScan(ScanLog& log)
    {
        if (!m_store.saveScan(log.record, log.images))
            m_message = "Der Scan konnte nicht gespeichert werden.";
        m_scans.reset();
    }

    void Ui::storeReceipt()
    {
        const auto items = m_receipt.items();
        if (items.empty())
            return;
        ScanRecord& r = m_receiptLog.record;
        r.kind = "lidl";
        r.lines.clear();
        r.total = 0;
        for (const ReceiptItem& item : items)
        {
            const auto food = m_store.receiptFood(item.name);
            r.lines.push_back({item.name, item.price, 0, !food ? "" : food->empty() ? "kein Lebensmittel" : *food});
            r.total += item.price;
        }
        saveScan(m_receiptLog);
    }

    void Ui::scanHistory()
    {
        if (!ImGui::CollapsingHeader("Gescannte Zettel und Packungen"))
            return;
        if (!m_scans)
            m_scans = m_store.scans();
        if (m_scans->empty())
            hint("Noch nichts gescannt.");
        else
            hint("Mit Bildern gespeichert in: " + m_store.path() + "/scans");
        std::optional<ScanRecord> remove;
        for (const ScanRecord& r : *m_scans)
        {
            const std::string kind = r.kind == "lidl" ? "Lidl" : r.kind == "mensa" ? "Mensa" : "Lebensmittel";
            std::string title = r.time + "  " + kind + ": ";
            if (r.kind == "lebensmittel")
                title += r.lines.empty() ? "Barcode " + r.barcode : r.lines[0].name;
            else
                title += std::format("{} Zeilen, {} €", r.lines.size(), number(r.total, 2));
            if (!ImGui::TreeNode(r.folder.c_str(), "%s", title.c_str()))
                continue;
            for (const ScanLine& l : r.lines)
            {
                std::string text = l.name;
                if (l.price > 0)
                    text += " · " + number(l.price, 2) + " €";
                if (l.grams > 0)
                    text += " · " + number(l.grams) + " g";
                if (l.kcal > 0)
                    text += " · " + kcalText({l.kcal, l.protein});
                if (!l.food.empty())
                    text += "  > " + l.food;
                ImGui::TextWrapped("%s", text.c_str());
            }
            if (!r.result.empty())
                hint("Barcode " + r.barcode + ", " + r.result);
            hint(std::format("{} {} in scans/{}", r.images.size(), r.images.size() == 1 ? "Bild" : "Bilder", r.folder));
            if (flow::SmallButton("Löschen"))
                ImGui::OpenPopup("löschen");
            if (ImGui::BeginPopup("löschen"))
            {
                flow::TextUnformatted("Scan samt Bildern endgültig löschen? Eingetragenes Essen bleibt.");
                if (flow::Button("Ja, löschen"))
                {
                    remove = r;
                    ImGui::CloseCurrentPopup();
                }
                ImGui::EndPopup();
            }
            ImGui::TreePop();
        }
        if (remove)
        {
            m_store.removeScan(*remove);
            for (ScanLog* log : {&m_receiptLog, &m_mensaLog})
                if (log->record.folder == remove->folder)
                    *log = {};
            m_scans.reset();
        }
    }

    void Ui::receiptCamera()
    {
        const float width = ImGui::GetContentRegionAvail().x;
        m_cameraDrawn = true;
        m_camera->setReceiptMode(true);
        m_animating = true;
        if (m_camera->state() == Camera::State::Off)
        {
            m_devices = m_camera->devices();
            m_frame = {};
            m_camera->start(m_device);
        }
        if (m_camera->takeFrame(m_frame) && m_upload)
            m_texture = m_upload(m_frame, m_texture);
        const float ratio = m_frame.width > 0 ? float(m_frame.height) / float(m_frame.width) : 9.f / 16;
        const ImVec2 p = ImGui::GetCursorScreenPos(), end{p.x + width, p.y + width * ratio};
        ImDrawList* list = ImGui::GetWindowDrawList();
        if (m_texture && m_frame.width > 0)
            list->AddImageRounded(m_texture, p, end, {0, 0}, {1, 1}, IM_COL32_WHITE, 10);
        else
            list->AddRectFilled(p, end, kSurface, 10);
        ImGui::Dummy({width, width * ratio});
        const auto state = m_camera->state();
        if (state == Camera::State::Denied)
            ImGui::TextWrapped("Kein Zugriff auf die Kamera. Erlauben unter: Systemeinstellungen, Datenschutz & "
                               "Sicherheit, Kamera. Danach die App neu starten.");
        else if (state == Camera::State::Failed)
            ImGui::TextWrapped("Die Kamera konnte nicht gestartet werden.");
        if (m_devices.size() > 1)
        {
            std::string current = "Standard";
            for (const CameraDevice& d : m_devices)
                if (d.id == m_device)
                    current = d.name;
            ImGui::SetNextItemWidth(260);
            if (flow::BeginCombo("Kamera", current.c_str()))
            {
                for (const CameraDevice& d : m_devices)
                    if (ImGui::Selectable((d.name + "##" + d.id).c_str(), d.id == m_device))
                    {
                        m_device = d.id;
                        m_camera->start(m_device);
                    }
                ImGui::EndCombo();
            }
        }
    }

    void Ui::loadMensa(const std::string& week)
    {
        if (auto done = m_download.take())
        {
            if (done->status == 200)
            {
                if (auto menu = parseMensa(done->text))
                {
                    m_menus[m_loadingWeek] = std::move(*menu);
                    m_store.saveMenu(m_loadingWeek, done->text);
                }
                else
                    done->status = 0;
            }
            if (done->status == 404)
                m_menus[m_loadingWeek] = {}; // für diese Woche gibt es keinen Plan
            else if (done->status != 200)
            {
                m_menuOffline.insert(m_loadingWeek);
                if (auto saved = parseMensa(m_store.loadMenu(m_loadingWeek)))
                    m_menus[m_loadingWeek] = std::move(*saved);
            }
            m_loadingWeek.clear();
        }
        if (!m_menus.contains(week) && !m_menuOffline.contains(week) && m_loadingWeek != week)
        {
            m_loadingWeek = week;
            m_download.start(m_http, mensaUrl(week));
        }
    }

    void Ui::addToPlate(const MensaDish& dish, double grams)
    {
        const MensaGuess guess = guessMensa(dish);
        const auto known = m_store.mensaValue(dish.name);
        const auto old = std::find_if(m_plate.begin(), m_plate.end(),
                                      [&](const MensaPortion& p) { return p.dish.name == dish.name; });
        if (old != m_plate.end())
        {
            if (grams > 0)
                old->grams = grams;
            return;
        }
        m_plate.push_back({dish, grams > 0 ? grams : guess.grams, known ? known->kcal : guess.kcal100,
                           known ? known->protein : guess.protein100, known.has_value()});
    }

    void Ui::pageMensa()
    {
        const auto close = [&]
        {
            m_mensaOpen = m_mensaScanning = false;
            m_plate.clear();
            m_mensaItems.clear();
            m_mensaReads.clear();
            m_mensaLog = {};
            m_mensaPaid = 0;
        };
        if (flow::Button("Zurück"))
            return close();
        ImGui::SameLine();
        heading("Mensa Garching", 22);
        ImGui::SameLine(0, 24);
        ImGui::SetNextItemWidth(170);
        int& group = m_store.settings.mensaGroup;
        if (flow::BeginCombo("Preise", kMensaGroups[size_t(group)]))
        {
            for (int i = 0; i < 3; ++i)
                if (ImGui::Selectable(kMensaGroups[size_t(i)], i == group))
                {
                    group = i;
                    changed();
                }
            ImGui::EndCombo();
        }

        const std::string week = mensaWeek(m_date);
        loadMensa(week);
        static const std::vector<MensaDish> none;
        const auto menu = m_menus.find(week);
        const auto* dishes = &none;
        if (menu != m_menus.end())
            if (const auto day = menu->second.find(m_date); day != menu->second.end())
                dishes = &day->second;

        if (!flow::columns("mensa"))
            return;
        ImGui::TableNextColumn();
        if (m_mensaScanning)
            mensaReceipt();
        else
            mensaMenu(*dishes);
        ImGui::TableNextColumn();
        mensaPlate(*dishes);
        ImGui::EndTable();
    }

    void Ui::mensaMenu(const std::vector<MensaDish>& dishes)
    {
        const std::string week = mensaWeek(m_date);
        const auto row = [&](const MensaDish& d)
        {
            ImGui::PushID((d.type + d.name).c_str());
            const auto on = std::find_if(m_plate.begin(), m_plate.end(),
                                         [&](const MensaPortion& p) { return p.dish.name == d.name; });
            bool chosen = on != m_plate.end();
            if (flow::Checkbox("##auf", &chosen))
            {
                if (chosen)
                    addToPlate(d);
                else
                    m_plate.erase(on);
            }
            ImGui::SameLine();
            flow::BeginGroup();
            ImGui::AlignTextToFramePadding();
            ImGui::TextWrapped("%s", d.name.c_str());
            if (d.type != "Beilage")
            {
                const MensaPrice& p = d.prices[size_t(m_store.settings.mensaGroup)];
                std::string price = p.base > 0 ? number(p.base, 2) + " €" : "";
                if (p.per100 > 0)
                    price += (price.empty() ? "" : " + ") + number(p.per100, 2) + " € je 100 g";
                hint(d.type + (price.empty() ? "" : " · " + price));
            }
            ImGui::EndGroup();
            ImGui::PopID();
        };
        if (beginCard("speiseplan"))
        {
            heading(longDate(m_date).c_str());
            if (m_loadingWeek == week)
                hint("Speiseplan wird geladen ...");
            else if (m_menuOffline.contains(week))
            {
                hint(m_menus.contains(week) ? "Keine Verbindung, das ist der zuletzt geladene Plan."
                                            : "Der Speiseplan konnte nicht geladen werden.");
                if (flow::Button("Nochmal versuchen"))
                {
                    m_menuOffline.erase(week);
                    m_menus.erase(week);
                }
            }
            else if (dishes.empty())
                hint("Für diesen Tag gibt es keinen Speiseplan. Vermutlich ist geschlossen. Mit den Pfeilen oben wählst du "
                     "einen anderen Tag.");
            for (const MensaDish& d : dishes)
                row(d);
        }
        ImGui::EndChild();
        if (beginCard("beilagen"))
        {
            heading("Beilagen", 18);
            hint("Stehen nicht im Speiseplan.");
            if (flow::columns("beilagen", 380, ImGuiTableFlags_SizingStretchSame))
            {
                for (const MensaDish& d : mensaSides())
                {
                    ImGui::TableNextColumn();
                    row(d);
                }
                ImGui::EndTable();
            }
        }
        ImGui::EndChild();
    }

    void Ui::mensaPlate(const std::vector<MensaDish>& dishes)
    {
        const int group = m_store.settings.mensaGroup;
        if (beginCard("teller"))
        {
            heading("Dein Teller");
            if (m_plate.empty())
                hint("Wähle links aus, was du gegessen hast.");
            std::optional<size_t> remove;
            Nutrition sum;
            double price = 0;
            for (size_t i = 0; i < m_plate.size(); ++i)
            {
                MensaPortion& p = m_plate[i];
                ImGui::PushID(int(i));
                ImGui::Separator();
                if (flow::SmallButton("x"))
                    remove = i;
                ImGui::SetItemTooltip("Vom Teller nehmen");
                ImGui::SameLine();
                ImGui::TextWrapped("%s", p.dish.name.c_str());
                inputNumber("g", &p.grams, 10, "%.0f", 0, 3000);
                const bool a = inputNumber("kcal je 100 g", &p.kcal100, 5, "%.0f", 0, 905);
                const bool b = inputNumber("g Eiweiß je 100 g", &p.protein100, 1, "%.1f", 0, 100);
                p.edited |= a || b;
                const Nutrition n{p.kcal100 * p.grams / 100, p.protein100 * p.grams / 100};
                hint(kcalText(n) + (p.edited ? "" : ", geschätzt"));
                sum += n;
                price += p.dish.priceFor(p.grams, group);
                ImGui::PopID();
            }
            if (remove)
                m_plate.erase(m_plate.begin() + std::ptrdiff_t(*remove));
            ImGui::Separator();

            heading("Wie viel war es?", 16);
            hint("Bezahlt wird nach Gewicht, deshalb verrät der Preis die Menge.");
            inputNumber("€ bezahlt", &m_mensaPaid, 0.1, "%.2f", 0, 100);
            ImGui::BeginDisabled(m_plate.empty() || m_mensaPaid <= 0);
            if (flow::Button("Gramm aus dem Preis berechnen") && !scaleToPrice(m_plate, m_mensaPaid, group))
                ImGui::OpenPopup("passt nicht");
            ImGui::EndDisabled();
            if (ImGui::BeginPopup("passt nicht"))
            {
                flow::TextUnformatted("Der Preis passt nicht zu diesen Gerichten.");
                ImGui::EndPopup();
            }
            if (!m_plate.empty())
                hint("Mit diesen Mengen kostet der Teller " + number(price, 2) + " €.");
            if (m_camera->available() && !m_mensaScanning && flow::Button("Kassenzettel scannen"))
            {
                m_mensaScanning = true;
                m_mensaLog = {};
                m_mensaReads.clear();
                m_mensaItems.clear();
            }

            if (!m_mensaItems.empty())
            {
                ImGui::Separator();
                heading("Vom Kassenzettel", 16);
                std::vector<const MensaDish*> all;
                for (const auto* list : {&dishes, &mensaSides()})
                    for (const MensaDish& d : *list)
                        all.push_back(&d);
                for (size_t i = 0; i < m_mensaItems.size(); ++i)
                {
                    auto& [item, chosen] = m_mensaItems[i];
                    ImGui::PushID(int(i));
                    ImGui::TextWrapped("%s", (item.name + " · " + number(item.price, 2) + " €" +
                                              (item.grams > 0 ? " · " + number(item.grams) + " g" : ""))
                                                 .c_str());
                    ImGui::SetNextItemWidth(-FLT_MIN);
                    if (flow::BeginCombo("##gericht", chosen.empty() ? "Nicht eintragen" : chosen.c_str()))
                    {
                        if (ImGui::Selectable("Nicht eintragen", chosen.empty()))
                            chosen.clear();
                        for (const MensaDish* d : all)
                            if (ImGui::Selectable((d->name + "##" + d->type).c_str(), d->name == chosen))
                                chosen = d->name;
                        ImGui::EndCombo();
                    }
                    ImGui::PopID();
                }
                const bool any = std::any_of(m_mensaItems.begin(), m_mensaItems.end(),
                                             [](const auto& i) { return !i.second.empty(); });
                ImGui::BeginDisabled(!any);
                if (primary("Auf den Teller"))
                {
                    for (size_t i = 0; i < std::min(m_mensaItems.size(), m_mensaLog.record.lines.size()); ++i)
                        m_mensaLog.record.lines[i].food = m_mensaItems[i].second;
                    std::map<std::string, std::pair<double, double>> found; // Gericht -> Preis, Gramm
                    for (const auto& [item, chosen] : m_mensaItems)
                        if (!chosen.empty())
                        {
                            found[chosen].first += item.price;
                            found[chosen].second += item.grams;
                        }
                    for (const MensaDish* d : all)
                        if (const auto it = found.find(d->name); it != found.end())
                        {
                            std::vector<MensaPortion> one{{*d, guessMensa(*d).grams}};
                            if (it->second.second <= 0)
                                scaleToPrice(one, it->second.first, group);
                            addToPlate(*d, it->second.second > 0 ? it->second.second : one[0].grams);
                            found.erase(it);
                        }
                    m_mensaItems.clear();
                    saveScan(m_mensaLog);
                }
                ImGui::EndDisabled();
            }

            ImGui::Separator();
            heading(kcalText(sum).c_str(), 18);
            eatTime();
            ImGui::BeginDisabled(m_plate.empty() || sum.kcal <= 0 || !eatMinute());
            if (primary("Als gegessen eintragen"))
            {
                for (const MensaPortion& p : m_plate)
                {
                    if (p.grams <= 0)
                        continue;
                    if (p.edited) // beim nächsten Mal gleich richtig
                        m_store.setMensaValue(p.dish.name, {p.kcal100, p.protein100});
                    m_store.edit(m_date).entries.push_back({eatMinute().value_or(-1), "Mensa: " + number(p.grams) + " g " + p.dish.name,
                                                            {p.kcal100 * p.grams / 100, p.protein100 * p.grams / 100}});
                    // Beim Scan festhalten, was daraus eingetragen wurde
                    for (ScanLine& l : m_mensaLog.record.lines)
                        if (l.food == p.dish.name)
                        {
                            l.grams = p.grams;
                            l.kcal = p.kcal100 * p.grams / 100;
                            l.protein = p.protein100 * p.grams / 100;
                            break; // mehrere Zeilen zum selben Gericht nur einmal zählen
                        }
                }
                changed();
                m_eatEdited = false;
                if (!m_mensaLog.record.folder.empty())
                    saveScan(m_mensaLog);
                m_mensaLog = {};
                m_plate.clear();
                m_mensaItems.clear();
                m_mensaPaid = 0;
                m_mensaOpen = m_mensaScanning = false;
            }
            ImGui::EndDisabled();
        }
        ImGui::EndChild();
    }

    void Ui::mensaReceipt()
    {
        receiptCamera();
        Scan scan;
        if (m_camera->takeScan(scan))
        {
            // Gleiche Lesarten zählen, so fallen Lesefehler einzelner Bilder heraus.
            const MensaReceipt read = readMensaReceipt(scan.text);
            std::string key = number(read.total, 2);
            for (const MensaItem& item : read.items)
                key += "|" + receiptKey(item.name) + number(item.price, 2) + "/" + number(item.grams);
            if (!read.items.empty() || read.total > 0)
            {
                auto& entry = m_mensaReads[key];
                ++entry.first;
                entry.second = read;
            }
        }
        const std::pair<int, MensaReceipt>* best = nullptr;
        for (const auto& [key, entry] : m_mensaReads)
            if (entry.first >= 3 && (!best || std::pair(entry.second.items.size(), entry.first) >
                                                  std::pair(best->second.items.size(), best->first)))
                best = &entry;
        if (best)
        {
            keepFrame(m_mensaLog, best->second.items.size() + 1);
            heading("Erkannt", 16);
            for (const MensaItem& item : best->second.items)
                ImGui::TextWrapped("%s", (item.name + " · " + number(item.price, 2) + " €" +
                                          (item.grams > 0 ? " · " + number(item.grams) + " g" : ""))
                                             .c_str());
            if (best->second.total > 0)
                flow::TextUnformatted(("Gesamt " + number(best->second.total, 2) + " €").c_str());
        }
        else
            hint("Halte den Zettel glatt und so nah, dass die Schrift scharf ist. Zettel und Bilder "
                 "bleiben in deinem Datenordner.");
        ImGui::BeginDisabled(!best);
        const bool use = primary("Übernehmen");
        ImGui::EndDisabled();
        ImGui::SameLine();
        const bool stop = flow::Button("Abbrechen");
        if (use)
        {
            std::vector<MensaDish> all;
            const std::string week = mensaWeek(m_date);
            if (const auto menu = m_menus.find(week); menu != m_menus.end())
                if (const auto day = menu->second.find(m_date); day != menu->second.end())
                    all = day->second;
            all.insert(all.end(), mensaSides().begin(), mensaSides().end());
            double sum = 0;
            for (const MensaItem& item : best->second.items)
            {
                const int at = suggestMensa(item.name, all);
                m_mensaItems.emplace_back(item, at < 0 ? "" : all[size_t(at)].name);
                sum += item.price;
            }
            m_mensaPaid = best->second.total > 0 ? best->second.total : sum;
            ScanRecord& r = m_mensaLog.record;
            r.kind = "mensa";
            r.total = m_mensaPaid;
            for (const auto& [item, chosen] : m_mensaItems)
                r.lines.push_back({item.name, item.price, item.grams, chosen});
            saveScan(m_mensaLog);
        }
        if (use || stop)
        {
            m_mensaScanning = false;
            m_mensaReads.clear();
        }
    }

    void Ui::pageReceipt()
    {
        if (flow::Button("Zurück"))
        {
            if (m_receiptScanning)
                storeReceipt();
            m_receiptOpen = m_receiptScanning = false;
            return;
        }
        ImGui::SameLine();
        heading("Kassenzettel", 22);
        if (m_receiptScanning)
        {
            Scan scan;
            if (m_camera->takeScan(scan))
                m_receipt.add(readReceipt(scan.text));
            keepFrame(m_receiptLog, m_receipt.items().size());
        }
        const auto items = m_receipt.items();
        const auto foods = m_store.foods();

        if (!flow::columns("kassenzettel"))
            return;
        ImGui::TableNextColumn();
        if (m_receiptScanning)
        {
            receiptCamera();
            if (primary("Fertig gescannt"))
            {
                m_receiptScanning = false;
                storeReceipt();
            }
            hint("Halte den Zettel glatt und so nah, dass die Schrift scharf ist. Einen langen Zettel langsam von oben "
                 "nach unten durchziehen. Zettel und Bilder bleiben in deinem Datenordner.");
        }
        else
        {
            if (primary(items.empty() ? "Zettel scannen" : "Weiter scannen"))
                m_receiptScanning = true;
            ImGui::SameLine();
            if (flow::Button("Neuer Zettel"))
            {
                m_receipt.clear();
                m_receiptLog = {};
                m_receiptScanning = true;
            }
            hint("Auf dem Zettel stehen keine Nährwerte. Neue Sachen legst du einmal an, am schnellsten mit dem "
                 "Barcode auf der Packung. Beim nächsten Einkauf erkennt die App sie wieder.");
        }

        ImGui::TableNextColumn();
        if (beginCard("artikel"))
        {
            const auto known = std::count_if(items.begin(), items.end(), [&](const ReceiptItem& i)
                                             { return m_store.receiptFood(i.name).has_value(); });
            heading("Artikel");
            hint(items.empty() ? "Noch nichts erkannt."
                               : std::format("{} gelesen, {} davon zugeordnet", items.size(), known));
            for (const ReceiptItem& item : items)
            {
                ImGui::PushID((item.name + number(item.price, 2)).c_str());
                receiptRow(item, foods);
                ImGui::PopID();
            }
        }
        ImGui::EndChild();
        ImGui::EndTable();
    }

    void Ui::pageFoods()
    {
        if (m_cameraOpen && m_photoOnly)
            return pagePhoto();
        if (m_cameraOpen && m_foodOnly)
            return pageCamera();
        if (m_receiptOpen && m_pendingReceipt.empty())
            return pageReceipt();
        if (m_pendingReceipt.empty())
        {
            if (m_camera->available() && primary("Kassenzettel scannen"))
            {
                m_receiptOpen = true;
                m_receiptScanning = m_receipt.items().empty();
            }
        }
        else
            hint("Vom Kassenzettel: " + m_pendingReceipt + ". Nach dem Speichern geht es dort weiter.");
        if (!flow::columns("lebensmittel"))
            return;
        const auto& own = m_store.ownFoods();
        ImGui::TableNextColumn();
        if (beginCard("anlegen"))
        {
            heading(m_editing.empty() ? "Neues Lebensmittel" : "Lebensmittel ändern");
            if (m_editing.empty() && m_camera->available() && flow::Button("Mit der Kamera ausfüllen"))
                openCamera(false, true);
            const ImVec2 corner = ImGui::GetCursorScreenPos();
            constexpr float size = 100;
            drawPicture(m_newPicture.bytes.empty() ? savedPicture(m_newImage) : m_newPicture, m_newName, corner, size);
            ImGui::Dummy({size, size});
            ImGui::SameLine();
            flow::BeginGroup();
            ImGui::SetNextItemWidth(170);
            flow::InputTextWithHint("Barcode", "freiwillig", m_newBarcode, sizeof m_newBarcode,
                                     ImGuiInputTextFlags_CharsDecimal);
            const size_t digits = std::strlen(m_newBarcode);
            const bool valid = digits >= 8 && digits <= 14 && std::strspn(m_newBarcode, "0123456789") == digits;
            ImGui::BeginDisabled(!valid || m_formLookup.busy());
            if (flow::Button("Bild und Werte holen"))
            {
                m_foodStatus = "Suche bei Open Food Facts ...";
                m_formLookup.start(m_http, m_newBarcode);
            }
            ImGui::EndDisabled();
            if (m_camera->available())
            {
                if (flow::Button("Eigenes Foto"))
                    openCamera(true);
                ImGui::SameLine();
            }
            ImGui::BeginDisabled(!m_newName[0]);
            if (flow::Button("Bild suchen"))
                startPictures(std::string(m_newName));
            ImGui::EndDisabled();
            if (ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled))
                ImGui::SetTooltip("Sucht nach dem Namen bei Lidl, Open Food Facts, Wikipedia und Openverse.");
            ImGui::EndGroup();
            if (m_formLookup.busy())
                m_animating = true;
            if (auto found = m_formLookup.take(); found && found->barcode == m_newBarcode)
                applyLookup(*found);
            ImGui::SetNextItemWidth(260);
            if (flow::InputText("Name", m_newName, sizeof m_newName) && !m_unitChosen)
            {
                const auto guess = guessUnit(m_newName);
                m_newUnit = guess ? guess->unit : "Portion";
                m_newPortion = guess ? guess->grams : 100;
            }
            inputNumber("kcal je 100 g", &m_newKcal, 10, "%.0f", 0, 905);
            inputNumber("g Eiweiß je 100 g", &m_newProtein, 1, "%.1f", 0, 100);
            if (unitCombo(m_newUnit))
            {
                m_unitChosen = true;
                // Übliches Gewicht dazu, solange noch die 100 g der Vorgabe dastehen
                if (const auto guess = guessUnit(m_newName); guess && guess->unit == m_newUnit && m_newPortion == 100)
                    m_newPortion = guess->grams;
                else if (m_newUnit == "EL" && m_newPortion == 100)
                    m_newPortion = 10;
            }
            m_unitChosen |= inputNumber(("g je " + m_newUnit + "##portion").c_str(), &m_newPortion, 10, "%.0f", 1, 2000);
            ImGui::SetNextItemWidth(260);
            if (flow::InputTextWithHint("Artikelnummer", "freiwillig", m_newArticle, sizeof m_newArticle))
                m_articleAt = lidlNumber(m_newArticle) ? ImGui::GetTime() + 0.8 : 0;
            ImGui::SetItemTooltip("Bei Lidl werden Name, Bild und Nährwerte dazu gesucht. Mehrere mit Leerzeichen trennen.");
            ImGui::SetNextItemWidth(260);
            flow::InputTextWithHint("PLU", "freiwillig", m_newPlu, sizeof m_newPlu);
            ImGui::SetItemTooltip("Nummer für loses Obst, Gemüse und Backwaren. Mehrere mit Leerzeichen trennen.");
            hint("Die Werte stehen auf der Packung. Stück oder Portion schlägt die App nach dem Namen vor, mit üblichem Gewicht.");
            const auto named = [&](const Food& f) { return f.name == m_newName; };
            const bool taken = m_editing != m_newName &&
                               std::any_of(own.begin(), own.end(), named);
            if (taken)
                hint("Diesen Namen gibt es schon, bitte einen anderen wählen.");
            ImGui::BeginDisabled(!m_newName[0] || taken);
            if (primary("Speichern"))
            {
                if (!m_editing.empty() && m_editing != m_newName)
                {
                    m_store.renameFood(m_editing, m_newName);
                }
                const Food food{m_newName, m_newKcal, m_newProtein, m_newPortion, m_newUnit, m_newBarcode, m_newArticle, m_newPlu,
                                storePicture(m_newPicture, m_newImage, m_newName)};
                m_store.addFood(food);
                chooseFood(food); // beim Essen gleich ausgewählt
                finishPending(food.name);
                m_filter[0] = 0;
                const std::string saved = m_newName;
                editFood({"", 0, 0, 100, "Portion"});
                m_foodStatus = saved + " ist gespeichert.";
                changed();
            }
            ImGui::EndDisabled();
            if (!m_editing.empty() || !m_pendingReceipt.empty())
            {
                ImGui::SameLine();
                if (flow::Button("Abbrechen"))
                {
                    m_pendingReceipt.clear();
                    editFood({"", 0, 0, 100, "Portion"});
                }
            }
            if (m_newName[0] && m_article.stage == ArticleSearch::Stage::Idle &&
                flow::Button("Nährwerte nach dem Namen suchen"))
            {
                m_article = {};
                m_articleAt = 0;
                startNames(m_newName);
            }
            if (!m_foodStatus.empty())
                hint(m_foodStatus);
        }
        ImGui::EndChild();

        ImGui::TableNextColumn();
        if (beginCard("liste"))
        {
            pictureList();
            suggestionList();
            heading("Meine Lebensmittel");
            ImGui::SetNextItemWidth(-FLT_MIN);
            flow::InputTextWithHint("##liste", "Suchen: Name, Artikelnummer oder PLU", m_foodFilter, sizeof m_foodFilter);
            const auto line = [&](const Food& f)
            {
                hint(std::format("je 100 g: {} kcal, {} g Eiweiß · 1 {} = {} g", number(f.kcal100), number(f.protein100, 1),
                                 f.portionName, number(f.portion)));
                if (!f.article.empty())
                    hint("Artikelnummer: " + f.article);
                if (!f.plu.empty())
                    hint("PLU: " + f.plu);
            };
            std::string remove;
            std::optional<Food> edit;
            bool any = false;
            for (const Food& f : m_store.foods())
            {
                if (!matchesFood(f, m_foodFilter))
                    continue;
                any = true;
                ImGui::PushID(f.name.c_str());
                ImGui::Separator();
                drawFoodPicture(f, ImGui::GetCursorScreenPos(), 64);
                ImGui::Dummy({64, 64});
                ImGui::SameLine();
                flow::BeginGroup();
                ImGui::TextWrapped("%s", f.name.c_str());
                line(f);
                if (flow::SmallButton("Ändern"))
                    edit = f;
                ImGui::SameLine();
                if (flow::SmallButton("Löschen"))
                    ImGui::OpenPopup("löschen");
                if (ImGui::BeginPopup("löschen"))
                {
                    flow::TextUnformatted("Wirklich löschen? Alte Einträge bleiben.");
                    if (flow::Button("Ja, löschen"))
                    {
                        remove = f.name;
                        ImGui::CloseCurrentPopup();
                    }
                    ImGui::EndPopup();
                }
                ImGui::EndGroup();
                ImGui::PopID();
            }
            if (!any && own.empty() && !m_foodFilter[0])
                hint("Noch keine Lebensmittel. Links legst du das erste an.");
            else if (!any)
                hint("Nichts gefunden.");
            if (!remove.empty())
            {
                for (const Food& f : own)
                    if (f.name == remove)
                        m_store.removeImage(f.image);
                m_store.removeFood(remove);
                if (m_editing == remove)
                    editFood({"", 0, 0, 100, "Portion"});
                changed();
            }
            if (edit)
            {
                m_pendingReceipt.clear();
                editFood(*edit);
            }
        }
        ImGui::EndChild();
        ImGui::EndTable();
    }

    void Ui::pageTraining()
    {
        if (!ImGui::BeginTabBar("kraft"))
            return;
        if (ImGui::BeginTabItem("Übungen"))
        {
            pageExercises();
            ImGui::EndTabItem();
        }
        if (ImGui::BeginTabItem("Sessions"))
        {
            if (m_planOpen)
                sessionForm();
            else if (!m_session.empty())
                pageSession();
            else
                sessionList();
            ImGui::EndTabItem();
        }
        ImGui::EndTabBar();
    }

    // Kleine Figur, die sich nur unter der Maus bewegt. Ohne Animation der Anfangsbuchstabe.
    void Ui::exerciseThumb(const Exercise& e, float width, bool moving)
    {
        const auto& known = exercises();
        const auto it = std::find_if(known.begin(), known.end(), [&](const Exercise& k) { return k.name == e.animation; });
        if (it != known.end())
        {
            m_animating |= moving;
            drawExercise(int(it - known.begin()), moving ? ImGui::GetTime() : 2.3, width, false);
            return;
        }
        const ImVec2 p = ImGui::GetCursorScreenPos(), size{width, exerciseHeight(width)};
        ImDrawList* list = ImGui::GetWindowDrawList();
        list->AddRectFilled(p, {p.x + size.x, p.y + size.y}, IM_COL32(34, 58, 97, 255), 8);
        const std::string letter = e.name.empty() ? "–" : e.name.substr(0, (e.name[0] & 0x80) ? 2 : 1);
        const ImVec2 text = ImGui::CalcTextSize(letter.c_str());
        list->AddText({p.x + (size.x - text.x) / 2, p.y + (size.y - text.y) / 2}, kText, letter.c_str());
        ImGui::Dummy(size);
    }

    bool Ui::exerciseLine(const Exercise& e)
    {
        constexpr float width = 62;
        const float height = exerciseHeight(width);
        ImGui::PushID(e.name.c_str());
        const ImVec2 p = ImGui::GetCursorScreenPos();
        const bool clicked = ImGui::Selectable("##uebung", false, ImGuiSelectableFlags_AllowOverlap, {0, height});
        const bool hovered = ImGui::IsItemHovered();
        const ImVec2 after = ImGui::GetCursorScreenPos();
        if (ImGui::IsItemVisible())
        {
            ImGui::SetCursorScreenPos(p);
            exerciseThumb(e, width, hovered);
            ImDrawList* list = ImGui::GetWindowDrawList();
            list->AddText({p.x + width + 10, p.y + 2}, kText, e.name.c_str());
            list->AddText({p.x + width + 10, p.y + 20}, kDim, exerciseText(e).c_str());
            ImGui::SetCursorScreenPos(after);
            ImGui::Dummy({0, 0});
        }
        ImGui::PopID();
        return clicked;
    }

    void Ui::exerciseSteps(const Exercise& e)
    {
        if (!e.steps.empty())
            heading("Ablauf", 16);
        for (size_t i = 0; i < e.steps.size(); ++i)
            ImGui::TextWrapped("%s", (std::to_string(i + 1) + ". " + e.steps[i].text +
                                      (e.steps[i].seconds > 0 ? " (" + number(e.steps[i].seconds) + " Sek.)" : ""))
                                         .c_str());
        if (!e.cues.empty())
            heading("Darauf achten", 16);
        for (const std::string& cue : e.cues)
        {
            ImGui::Bullet();
            ImGui::TextWrapped("%s", cue.c_str());
        }
        if (!e.note.empty())
            ImGui::TextWrapped("%s", e.note.c_str());
    }

    void Ui::showExercise(const Exercise& e)
    {
        const auto& known = exercises();
        const auto it = std::find_if(known.begin(), known.end(), [&](const Exercise& k) { return k.name == e.animation; });
        if (it != known.end())
        {
            m_animating = true;
            drawExercise(int(it - known.begin()), ImGui::GetTime(), ImGui::GetContentRegionAvail().x);
        }
        exerciseSteps(e);
    }

    void Ui::editExercise(const Exercise& e, const std::string& oldName)
    {
        m_newExercise = e;
        m_editExercise = oldName;
        m_exerciseOpen = true;
    }

    void Ui::pageExercises()
    {
        if (m_exerciseOpen)
            return exerciseForm();
        const auto& list = m_store.training();
        if (m_exercise >= 0 && size_t(m_exercise) < list.size())
            return pageExercise(Exercise(list[size_t(m_exercise)]));
        m_exercise = -1;

        if (primary("Neue Übung"))
            editExercise({}, "");
        ImGui::SameLine();
        ImGui::SetNextItemWidth(320);
        flow::InputTextWithHint("##uebungssuche", "Suchen: Übung oder Notiz", m_exerciseFilter, sizeof m_exerciseFilter);
        bool any = false;
        if (flow::columns("uebungen"))
        {
            for (size_t i = 0; i < list.size(); ++i)
            {
                const Exercise& e = list[i];
                if (!matchesSearch(e.name + " " + e.note, m_exerciseFilter))
                    continue;
                any = true;
                ImGui::TableNextColumn();
                if (beginCard(e.name.c_str()))
                {
                    exerciseThumb(e, 130, ImGui::IsWindowHovered());
                    ImGui::SameLine(0, 14);
                    flow::BeginGroup();
                    heading(e.name.c_str(), 18);
                    hint(exerciseText(e));
                    hint(sideText(e));
                    if (flow::Button("Öffnen"))
                        m_exercise = int(i);
                    ImGui::SameLine();
                    if (flow::Button("Ändern"))
                        editExercise(Exercise(e), e.name);
                    ImGui::EndGroup();
                }
                ImGui::EndChild();
            }
            ImGui::EndTable();
        }
        if (!any)
            hint(list.empty() ? "Noch keine Übungen." : "Nichts gefunden.");
    }

    void Ui::pageExercise(const Exercise& e)
    {
        if (flow::Button("Zurück"))
            m_exercise = -1;
        ImGui::SameLine();
        heading(e.name.c_str(), 22);
        ImGui::SameLine();
        if (flow::Button("Ändern"))
            editExercise(e, e.name);
        ImGui::SameLine();
        if (flow::Button("Löschen"))
            ImGui::OpenPopup("löschen");
        if (ImGui::BeginPopup("löschen"))
        {
            flow::TextUnformatted("Wirklich löschen? Sie fehlt dann auch in den Sessions.");
            if (flow::Button("Ja, löschen"))
            {
                m_store.removeExercise(e.name);
                std::erase(m_plan.exercises, e.name);
                m_exercise = -1;
                changed();
                ImGui::CloseCurrentPopup();
            }
            ImGui::EndPopup();
        }
        std::string text = exerciseText(e);
        if (const auto last = lastWorkout(m_store, e.name, m_today))
            text += std::format(" · zuletzt {}: {} {}", shortDate(last->first), last->second.count(),
                                last->second.count() == 1 ? "Satz" : "Sätze");
        hint(text);
        flow::TextUnformatted(("Ausführung: " + sideText(e)).c_str());
        if (!flow::columns("uebung"))
            return;
        ImGui::TableNextColumn();
        const auto& known = exercises();
        const auto it = std::find_if(known.begin(), known.end(), [&](const Exercise& k) { return k.name == e.animation; });
        if (it != known.end())
        {
            m_animating = true;
            drawExercise(int(it - known.begin()), ImGui::GetTime(), ImGui::GetContentRegionAvail().x);
        }
        else
            hint("Keine Animation ausgewählt. Mit „Ändern“ suchst du eine aus.");
        ImGui::TableNextColumn();
        if (beginCard("text"))
            exerciseSteps(e);
        ImGui::EndChild();
        ImGui::EndTable();
    }

    void Ui::exerciseForm()
    {
        Exercise& e = m_newExercise;
        const auto& list = m_store.training();
        const bool taken = e.name != m_editExercise &&
                           std::any_of(list.begin(), list.end(), [&](const Exercise& o) { return o.name == e.name; });
        heading(m_editExercise.empty() ? "Neue Übung" : "Übung ändern", 22);
        ImGui::SameLine(0, 20);
        ImGui::BeginDisabled(e.name.empty() || taken);
        const bool save = primary("Übung speichern");
        ImGui::EndDisabled();
        ImGui::SameLine();
        const bool cancel = flow::Button("Abbrechen");
        if (taken)
            hint("Diese Übung gibt es schon.");

        if (beginCard("angaben"))
        {
            const float wide = flow::rest(420);
            ImGui::SetNextItemWidth(wide);
            inputString("Name", e.name);
            ImGui::SameLine(wide + 140);
            double sets = e.sets;
            if (inputNumber("Sätze", &sets, 1, "%.0f", 1, 10))
                e.sets = int(std::lround(sets));
            ImGui::SetNextItemWidth(wide);
            inputString("Wiederholungen", e.reps);
            ImGui::SameLine(wide + 140);
            inputNumber("kg Gewicht", &e.kg, 1, "%.4g", 0, 500);
            ImGui::SetNextItemWidth(wide);
            inputString("Notiz", e.note);
            if (flow::RadioButton("Beidseitig", !e.oneSided))
                e.oneSided = false;
            ImGui::SetItemTooltip("Beide Seiten arbeiten gleichzeitig.");
            ImGui::SameLine();
            if (flow::RadioButton("Einseitig", e.oneSided))
                e.oneSided = true;
            ImGui::SetItemTooltip("Erst links, dann rechts. Beides zusammen ist ein Satz.");
            ImGui::SameLine(0, 20);
            ImGui::SetNextItemWidth(330);
            inputString("Ausführung", e.how);
        }
        ImGui::EndChild();

        if (beginCard("animation"))
        {
            heading("Animation");
            hint("Anklicken zum Auswählen. Der passende Ablauf kommt mit, außer du hast selbst einen geschrieben.");
            constexpr float width = 126;
            const float right = ImGui::GetCursorScreenPos().x + ImGui::GetContentRegionAvail().x;
            const auto tile = [&](const Exercise& k, const char* name)
            {
                ImGui::PushID(name);
                const ImVec2 p = ImGui::GetCursorScreenPos();
                const ImVec2 size{width, exerciseHeight(width) + 44};
                flow::BeginGroup(width);
                const bool clicked = ImGui::InvisibleButton("wahl", size);
                const bool hovered = ImGui::IsItemHovered();
                ImGui::SetCursorScreenPos(p);
                exerciseThumb(k, width, hovered);
                ImDrawList* draw = ImGui::GetWindowDrawList();
                draw->PushClipRect(p, {p.x + size.x, p.y + size.y}, true);
                draw->AddText(ImGui::GetFont(), ImGui::GetFontSize(), {p.x + 4, p.y + exerciseHeight(width) + 4}, kText, name, nullptr, width - 8);
                draw->PopClipRect();
                if (k.animation == e.animation || hovered)
                    draw->AddRect({p.x - 2, p.y - 2}, {p.x + size.x + 2, p.y + size.y + 2}, k.animation == e.animation ? kBlue : kDim, 8, 2);
                ImGui::SetCursorScreenPos({p.x, p.y + size.y});
                ImGui::Dummy({width, 0});
                ImGui::EndGroup();
                ImGui::PopID();
                if (ImGui::GetItemRectMax().x + width + 14 < right)
                    ImGui::SameLine(0, 12);
                return clicked;
            };
            for (const Exercise& k : exercises())
            {
                Exercise shown = k;
                shown.animation = k.name;
                if (tile(shown, k.name.c_str()))
                {
                    // Ein unveränderter Ablauf der vorherigen Animation wechselt mit, Selbstgeschriebenes bleibt
                    const bool untouched = std::any_of(exercises().begin(), exercises().end(), [&](const Exercise& o)
                    {
                        return o.name == e.animation && o.cues == e.cues &&
                               std::equal(o.steps.begin(), o.steps.end(), e.steps.begin(), e.steps.end(),
                                          [](const ExerciseStep& x, const ExerciseStep& y) { return x.text == y.text && x.seconds == y.seconds; });
                    });
                    // Angabe zur Seite wechselt mit, solange man sie nicht selbst geschrieben hat
                    if (e.how.empty() || std::any_of(exercises().begin(), exercises().end(), [&](const Exercise& o) { return o.how == e.how; }))
                    {
                        e.oneSided = k.oneSided;
                        e.how = k.how;
                    }
                    e.animation = k.name;
                    if (untouched || (e.steps.empty() && e.cues.empty()))
                    {
                        e.steps = k.steps;
                        e.cues = k.cues;
                    }
                }
            }
            if (tile({}, "Keine"))
                e.animation.clear();
            ImGui::NewLine();
        }
        ImGui::EndChild();

        std::optional<size_t> remove;
        if (beginCard("ablauf"))
        {
            heading("Ablauf");
            for (size_t i = 0; i < e.steps.size(); ++i)
            {
                ImGui::PushID(int(i));
                ImGui::AlignTextToFramePadding();
                ImGui::Text("%d.", int(i) + 1);
                ImGui::SameLine(40);
                ImGui::SetNextItemWidth(flow::rest(150));
                inputString("##schritt", e.steps[i].text);
                ImGui::SameLine();
                ImGui::SetNextItemWidth(50);
                if (flow::InputDouble("Sek.", &e.steps[i].seconds, 0, 0, "%.0f", ImGuiInputTextFlags_AutoSelectAll))
                    e.steps[i].seconds = std::isfinite(e.steps[i].seconds) ? std::clamp(e.steps[i].seconds, 0.0, 3600.0) : 0;
                ImGui::SameLine();
                if (flow::Button("x"))
                    remove = i;
                ImGui::PopID();
            }
            if (remove)
                e.steps.erase(e.steps.begin() + std::ptrdiff_t(*remove));
            if (flow::Button("Schritt hinzufügen"))
                e.steps.push_back({});
        }
        ImGui::EndChild();
        remove.reset();
        if (beginCard("hinweise"))
        {
            heading("Darauf achten");
            for (size_t i = 0; i < e.cues.size(); ++i)
            {
                ImGui::PushID(int(i));
                ImGui::SetNextItemWidth(flow::rest(40));
                inputString("##hinweis", e.cues[i]);
                ImGui::SameLine();
                if (flow::Button("x"))
                    remove = i;
                ImGui::PopID();
            }
            if (remove)
                e.cues.erase(e.cues.begin() + std::ptrdiff_t(*remove));
            if (flow::Button("Hinweis hinzufügen"))
                e.cues.push_back({});
        }
        ImGui::EndChild();

        if (save)
        {
            std::replace(m_plan.exercises.begin(), m_plan.exercises.end(), m_editExercise, e.name);
            std::erase_if(e.steps, [](const ExerciseStep& s) { return s.text.empty(); });
            std::erase_if(e.cues, [](const std::string& s) { return s.empty(); });
            m_store.setExercise(m_editExercise, e);
            changed();
        }
        if (save || cancel)
        {
            m_newExercise = {};
            m_editExercise.clear();
            m_exerciseOpen = false;
        }
    }

    void Ui::editSession(const Session& s, const std::string& oldName)
    {
        m_plan = s;
        m_editPlan = oldName;
        m_planOpen = true;
        m_exercisePick[0] = 0;
    }

    void Ui::sessionList()
    {
        if (primary("Neue Session"))
            editSession({}, "");
        const auto& all = m_store.sessions();
        if (all.empty())
            hint("Noch keine Sessions. Eine Session ist eine Reihe von Übungen, die du nacheinander machst.");
        std::string remove;
        if (flow::columns("sessions"))
        {
            for (const Session& s : all)
            {
                ImGui::TableNextColumn();
                if (beginCard(s.name.c_str()))
                {
                    heading(s.name.c_str(), 18);
                    hint(std::format("{} {} · {} Sek. Pause", s.exercises.size(), s.exercises.size() == 1 ? "Übung" : "Übungen", s.pause));
                    std::string names;
                    for (const std::string& name : s.exercises)
                        names += (names.empty() ? "" : ", ") + name;
                    ImGui::TextWrapped("%s", names.c_str());
                    if (primary("Öffnen"))
                        m_session = s.name;
                    ImGui::SameLine();
                    if (flow::Button("Ändern"))
                        editSession(Session(s), s.name);
                    ImGui::SameLine();
                    if (flow::Button("Löschen"))
                        ImGui::OpenPopup("löschen");
                    if (ImGui::BeginPopup("löschen"))
                    {
                        flow::TextUnformatted("Session wirklich löschen? Die Übungen bleiben.");
                        if (flow::Button("Ja, löschen"))
                        {
                            remove = s.name;
                            ImGui::CloseCurrentPopup();
                        }
                        ImGui::EndPopup();
                    }
                }
                ImGui::EndChild();
            }
            ImGui::EndTable();
        }
        if (!remove.empty())
        {
            m_store.removeSession(remove);
            changed();
        }
    }

    void Ui::sessionForm()
    {
        const auto& all = m_store.sessions();
        const auto taken = [&](const std::string& name)
        {
            return name != m_editPlan && std::any_of(all.begin(), all.end(), [&](const Session& s) { return s.name == name; });
        };
        // Ohne Namen einen aus den ersten Übungen bilden, wie bei den Mahlzeiten
        const bool unnamed = m_plan.name.find_first_not_of(' ') == std::string::npos;
        std::string name = m_plan.name;
        if (unnamed)
        {
            name.clear();
            const size_t n = std::min<size_t>(3, m_plan.exercises.size());
            for (size_t i = 0; i < n; ++i)
                name += (i == 0 ? "" : i + 1 == n ? " und " : ", ") + m_plan.exercises[i];
            const std::string base = name;
            for (int i = 2; !name.empty() && taken(name); ++i)
                name = base + " " + std::to_string(i);
        }
        heading(m_editPlan.empty() ? "Neue Session" : "Session ändern", 22);
        ImGui::SameLine(0, 20);
        ImGui::BeginDisabled(name.empty() || taken(name) || m_plan.exercises.empty());
        const bool save = primary("Session speichern");
        ImGui::EndDisabled();
        ImGui::SameLine();
        const bool cancel = flow::Button("Abbrechen");
        if (beginCard("angaben"))
        {
            char text[160] = "";
            setText(text, m_plan.name);
            ImGui::SetNextItemWidth(flow::rest(380));
            if (flow::InputTextWithHint("Name", name.empty() ? "Kommt sonst aus den Übungen" : name.c_str(), text, sizeof text))
                m_plan.name = text;
            ImGui::SameLine(0, 20);
            double pause = m_plan.pause;
            if (inputNumber("Sekunden Pause", &pause, 15, "%.0f", 0, 600))
                m_plan.pause = int(std::lround(pause));
            if (taken(name))
                hint("Diese Session gibt es schon.");
        }
        ImGui::EndChild();

        const auto chosen = [&](const Exercise& e)
        {
            return std::find(m_plan.exercises.begin(), m_plan.exercises.end(), e.name) != m_plan.exercises.end();
        };
        if (flow::columns("session"))
        {
            ImGui::TableNextColumn();
            if (beginCard("auswahl"))
            {
                heading("Übungen aussuchen");
                ImGui::SetNextItemWidth(-FLT_MIN);
                const bool enter = flow::InputTextWithHint("##uebungswahl", "Übung suchen", m_exercisePick, sizeof m_exercisePick,
                                                            ImGuiInputTextFlags_EnterReturnsTrue);
                std::string add;
                bool any = false;
                for (const Exercise& e : m_store.training())
                {
                    if (chosen(e) || !matchesSearch(e.name + " " + e.note, m_exercisePick))
                        continue;
                    if (exerciseLine(e) || (enter && !any && m_exercisePick[0]))
                        add = e.name;
                    any = true;
                }
                if (!any)
                    hint(m_exercisePick[0] ? "Nichts gefunden." : "Alle Übungen sind schon dabei.");
                if (!add.empty())
                {
                    m_plan.exercises.push_back(add);
                    m_exercisePick[0] = 0;
                }
            }
            ImGui::EndChild();
            ImGui::TableNextColumn();
            if (beginCard("reihenfolge"))
            {
                heading("Reihenfolge");
                if (m_plan.exercises.empty())
                    hint("Klick links die Übungen an.");
                std::optional<size_t> up, down, out;
                for (size_t i = 0; i < m_plan.exercises.size(); ++i)
                {
                    ImGui::PushID(int(i));
                    ImGui::BeginDisabled(i == 0);
                    if (ImGui::ArrowButton("hoch", ImGuiDir_Up))
                        up = i;
                    ImGui::EndDisabled();
                    ImGui::SameLine();
                    ImGui::BeginDisabled(i + 1 == m_plan.exercises.size());
                    if (ImGui::ArrowButton("runter", ImGuiDir_Down))
                        down = i;
                    ImGui::EndDisabled();
                    ImGui::SameLine();
                    if (flow::Button("x"))
                        out = i;
                    ImGui::SetItemTooltip("Aus der Session nehmen");
                    ImGui::SameLine();
                    ImGui::Text("%d. %s", int(i) + 1, m_plan.exercises[i].c_str());
                    ImGui::PopID();
                }
                if (up)
                    std::swap(m_plan.exercises[*up - 1], m_plan.exercises[*up]);
                else if (down)
                    std::swap(m_plan.exercises[*down + 1], m_plan.exercises[*down]);
                else if (out)
                    m_plan.exercises.erase(m_plan.exercises.begin() + std::ptrdiff_t(*out));
            }
            ImGui::EndChild();
            ImGui::EndTable();
        }
        if (save)
        {
            m_plan.name = name;
            if (m_session == m_editPlan && !m_editPlan.empty())
                m_session = name;
            m_store.setSession(m_editPlan, m_plan);
            changed();
        }
        if (save || cancel)
        {
            m_plan = {};
            m_editPlan.clear();
            m_planOpen = false;
        }
    }

    void Ui::endSession()
    {
        m_clock.reset();
        m_run = {};
        m_axisDrag = false;
        m_effort = 0;
    }

    // Eine Zeile je Übung, die Sätze liegen an ihrer Uhrzeit. Punkte, Balken, Start und Ende lassen sich ziehen.
    void Ui::timeline(const std::vector<Exercise>& list, int pause)
    {
        TrainingClock& c = *m_clock;
        const long long now = unixNow(), upTo = c.end ? c.end : now;
        auto& sets = m_store.edit(m_runDay).setsDone;
        std::vector<std::vector<long long*>> rows(list.size()); // Zeiten der Sätze aus diesem Training
        std::vector<std::vector<int>> numbers(list.size());     // und welche Sätze es sind
        long long first = upTo, last = c.start;
        for (size_t i = 0; i < list.size(); ++i)
            if (const auto it = sets.find(list[i].name); it != sets.end())
                for (auto& [set, at] : it->second.at)
                    if (m_run.done.contains({list[i].name, set}))
                    {
                        numbers[i].push_back(set);
                        rows[i].push_back(&at);
                        first = std::min(first, at);
                        last = std::max(last, at);
                    }
        const auto open = [&](size_t i) { return m_run.openCount(list[i], sets); };
        // Was noch kommt, reiht sich ab jetzt nach Plan auf
        // Bei einer Unterbrechung steht der Ablauf, der Plan rutscht mit der Uhrzeit weiter
        const long long halted = c.breakSince ? now - c.breakSince : 0;
        auto plan = c.end ? std::vector<std::pair<long long, long long>>(list.size()) : m_run.plan(list, sets, pause, now - halted);
        for (auto& [from, to] : plan)
            if (to > 0)
            {
                from += halted;
                to += halted;
            }
        long long planEnd = upTo;
        for (const auto& [from, to] : plan)
            planEnd = std::max(planEnd, to);
        if (!m_axisDrag) // links Platz, um den Start früher zu setzen
        {
            const double from = double(std::min(first, c.start)), to = double(std::max(last, planEnd));
            m_axisFrom = from - std::max(180.0, (to - from) * 0.12);
            m_axisTo = to + std::max(60.0, (to - from) * 0.03);
        }

        ImGui::Spacing();
        constexpr float rowHeight = 38, nameHeight = 17, top = 22; // Name oben, darunter der Balken
        const ImVec2 p = ImGui::GetCursorScreenPos();
        const float width = ImGui::GetContentRegionAvail().x;
        const float x0 = p.x, x1 = p.x + width, y0 = p.y + top, y1 = y0 + rowHeight * float(list.size());
        const double span = m_axisTo - m_axisFrom;
        const auto px = [&](double t) { return x0 + (x1 - x0) * float((t - m_axisFrom) / span); };
        ImDrawList* draw = ImGui::GetWindowDrawList();
        draw->AddRectFilled({x0, y0}, {x1, y1}, kSurface, 6);

        long long step = 3600;
        for (const long long s : {1800, 900, 600, 300, 120, 60})
            if (span / double(s) * 60 <= x1 - x0)
                step = s;
        for (long long t = (long long)(std::ceil(m_axisFrom / double(step))) * step; double(t) <= m_axisTo; t += step)
        {
            const std::string text = timeText(fromStamp(t).second);
            draw->AddLine({px(double(t)), y0}, {px(double(t)), y1}, kGrid, 1);
            const float w = ImGui::CalcTextSize(text.c_str()).x;
            draw->AddText({std::clamp(px(double(t)) - w / 2, x0, x1 - w), p.y + 1}, kDim, text.c_str());
        }

        bool dragging = false;
        // Verschiebt alle Zeiten gemeinsam, lo und hi begrenzen sie
        const auto handle = [&](const char* id, ImVec2 a, ImVec2 b, const std::vector<long long*>& times, long long lo, long long hi,
                                const std::string& tip)
        {
            ImGui::SetCursorScreenPos(a);
            ImGui::InvisibleButton(id, {b.x - a.x, b.y - a.y});
            if (ImGui::IsItemActivated())
            {
                m_dragFrom.clear();
                for (const long long* t : times)
                    m_dragFrom.push_back(*t);
            }
            const bool active = ImGui::IsItemActive() && m_dragFrom.size() == times.size();
            if (active)
            {
                dragging = true;
                const auto [low, high] = std::minmax_element(m_dragFrom.begin(), m_dragFrom.end());
                long long by = std::llround(ImGui::GetMouseDragDelta(0, 2).x / (x1 - x0) * span);
                by = std::max(std::min(0LL, lo - *low), std::min(std::max(0LL, hi - *high), by));
                for (size_t i = 0; i < times.size(); ++i)
                    *times[i] = m_dragFrom[i] + by;
            }
            const bool hovered = ImGui::IsItemHovered();
            if (hovered || active)
            {
                ImGui::SetMouseCursor(ImGuiMouseCursor_ResizeEW);
                ImGui::SetTooltip("%s: %s\nZum Verschieben ziehen", tip.c_str(),
                                  (timeText(fromStamp(*times.front()).second) +
                                   (times.size() > 1 ? "–" + timeText(fromStamp(*times.back()).second) : "")).c_str());
            }
            if (ImGui::IsItemDeactivated())
                changed();
            return hovered || active;
        };

        std::optional<size_t> toNow;
        std::optional<SessionRun::Key> gone;
        for (size_t i = 0; i < list.size(); ++i)
        {
            const Exercise& e = list[i];
            const float rowTop = y0 + rowHeight * float(i), y = rowTop + nameHeight, mid = y + 10;
            ImGui::PushID(int(i));
            ImGui::SetCursorScreenPos({x0, rowTop + 1});
            ImGui::BeginDisabled(c.end || open(i) == 0);
            if (ImGui::Selectable("##zeile", !c.end && i == m_run.at, ImGuiSelectableFlags_AllowOverlap, {width, rowHeight - 2}))
                toNow = i;
            ImGui::EndDisabled();
            // Geplante Übung: auf "jetzt" ziehen oder anklicken, dann ist sie dran
            if (plan[i].second > 0)
            {
                const float a = px(double(plan[i].first)), b = std::min(px(double(plan[i].second)) - 2, x1);
                const bool current = i == m_run.at;
                ImGui::SetCursorScreenPos({a, y + 3});
                ImGui::InvisibleButton("plan", {std::max(12.f, b - a), 16});
                const bool hot = ImGui::IsItemHovered() || ImGui::IsItemActive();
                const float by = ImGui::IsItemActive() ? std::max(px(double(now)) - a, ImGui::GetMouseDragDelta(0, 0).x) : 0;
                if (ImGui::IsItemActive())
                {
                    dragging = true;
                    m_planBy = by;
                }
                if (ImGui::IsItemDeactivated() && (std::abs(m_planBy) < 3 || a + m_planBy < px(double(now)) + 24))
                    toNow = i;
                if (hot && !current)
                {
                    ImGui::SetMouseCursor(ImGuiMouseCursor_Hand);
                    ImGui::SetTooltip("%s\nAuf „jetzt“ ziehen, dann ist sie dran", e.name.c_str());
                }
                draw->AddRectFilled({a + by, y + 2}, {std::max(a + 12, b) + by, y + 18},
                                    current ? IM_COL32(37, 99, 184, 255) : hot ? IM_COL32(70, 90, 130, 255) : IM_COL32(44, 58, 88, 255), 5);
                const std::string text = std::format("{} {}", open(i), open(i) == 1 ? "Satz" : "Sätze");
                if (b - a > ImGui::CalcTextSize(text.c_str()).x + 10)
                    draw->AddText({a + by + 6, mid - ImGui::GetFontSize() / 2}, kText, text.c_str());
            }
            auto& times = rows[i];
            if (times.size() > 1)
            {
                const float a = px(double(*times.front())), b = px(double(*times.back()));
                ImGui::SetNextItemAllowOverlap();
                const bool hot = handle("balken", {a - 5, y + 3}, {std::max(a, b) + 5, y + 18}, times, c.start, upTo, e.name);
                draw->AddRectFilled({px(double(*times.front())), mid - 4}, {px(double(*times.back())), mid + 4},
                                    hot ? IM_COL32(70, 130, 220, 255) : IM_COL32(37, 78, 140, 255), 4);
            }
            for (size_t k = 0; k < times.size(); ++k)
            {
                const float x = px(double(*times[k]));
                const std::string id = "satz" + std::to_string(k);
                const auto& changedReps = sets.at(e.name).reps;
                const bool less = changedReps.contains(numbers[i][k]);
                // Ein Satz bleibt zwischen seinen Nachbarn
                const bool hot = handle(id.c_str(), {x - 7, y + 2}, {x + 7, y + 19}, {times[k]},
                                        k > 0 ? *times[k - 1] : c.start, k + 1 < times.size() ? *times[k + 1] : upTo,
                                        std::format("{}, Satz {}{}\nAnklicken, wenn es anders war", e.name, numbers[i][k] + 1,
                                                    less ? std::format(", geschafft: {}", changedReps.at(numbers[i][k])) : ""));
                if (ImGui::IsItemDeactivated() && std::abs(ImGui::GetMouseDragDelta(0, 0).x) < 3)
                {
                    m_editSet = {e.name, numbers[i][k]};
                    ImGui::OpenPopup("satz");
                }
                draw->AddCircleFilled({px(double(*times[k])), mid}, hot ? 7.f : 5.f, hot ? kText : less ? IM_COL32(230, 160, 60, 255) : kBlue);
            }
            if (ImGui::BeginPopup("satz"))
            {
                heading(std::format("{}, Satz {}", m_editSet.first, m_editSet.second + 1).c_str(), 16);
                if (setFields(m_editSet))
                {
                    gone = m_editSet; // erst nach dem Zeichnen, die Zeiten werden hier noch gebraucht
                    ImGui::CloseCurrentPopup();
                }
                ImGui::EndPopup();
            }
            ImGui::PopID();
        }
        const auto border = [&](const char* id, long long& t, long long lo, long long hi, const char* tip)
        {
            const float x = px(double(t));
            const bool hot = handle(id, {x - 6, y0}, {x + 6, y1}, {&t}, lo, hi, tip);
            draw->AddLine({px(double(t)), y0 - 2}, {px(double(t)), y1 + 2}, hot ? kText : IM_COL32(69, 158, 153, 255), 3);
        };
        border("start", c.start, (long long)(m_axisFrom), first, "Angefangen");
        if (c.end)
            border("ende", c.end, last, now, "Fertig");
        else
        {
            const float x = px(double(now));
            draw->AddLine({x, y0 - 2}, {x, y1 + 2}, kText, 2);
            draw->AddTriangleFilled({x - 5, y0 - 5}, {x + 5, y0 - 5}, {x, y0 + 2}, kText);
        }
        if (toNow)
            m_run.choose(*toNow, now - halted);
        if (gone)
        {
            m_run.remove(*gone, sets);
            changed();
        }
        // Namen zuletzt, direkt über dem Anfang ihres Balkens
        for (size_t i = 0; i < list.size(); ++i)
        {
            const auto it = sets.find(list[i].name);
            const int done = it == sets.end() ? 0 : std::popcount(unsigned(it->second.mask & ((1 << list[i].sets) - 1)));
            const std::string text = std::format("{}. {}: {}/{}", i + 1, list[i].name, done, list[i].sets);
            const float w = ImGui::CalcTextSize(text.c_str()).x;
            float x = !rows[i].empty() ? px(double(*rows[i].front())) - 5 : plan[i].second > 0 ? px(double(plan[i].first)) : px(double(c.start)) + 8;
            const float line = c.end ? px(double(c.end)) : px(double(now));
            if (x < line && x + w > line - 6) // nicht über die Linie für jetzt oder das Ende schreiben
                x = line - w - 8;
            x = std::clamp(x, x0 + 6, x1 - w - 6);
            draw->AddText({x, y0 + rowHeight * float(i) + 1}, open(i) == 0 ? kDim : kText, text.c_str());
        }
        m_axisDrag = dragging;
        ImGui::SetCursorScreenPos({p.x, y1 + 4});
        ImGui::Dummy({width, 0});
        hint(c.end ? "Etwas war anders? Punkt anklicken. Punkte, Balken, Start und Ende kannst du auch verschieben."
                   : "Läuft von allein nach Plan. Andere Reihenfolge: Übung auf die weiße Linie ziehen. Satz war anders: Punkt anklicken.");
    }

    // Laufende Uhr, dazu Start, Ende und Unterbrechung zum Korrigieren
    void Ui::clockFields()
    {
        TrainingClock& c = *m_clock;
        const long long now = unixNow();
        heading((c.breakSince ? "Unterbrochen, Training bisher " + clockText(c.seconds(now))
                              : "Trainingszeit " + clockText(c.seconds(now))).c_str(), 22);
        const auto field = [&](const char* label, long long stamp) -> std::optional<int>
        {
            char text[6] = "";
            setText(text, timeText(fromStamp(stamp).second));
            ImGui::SetNextItemWidth(70);
            if (!flow::InputText(label, text, sizeof text, ImGuiInputTextFlags_AutoSelectAll) || std::strlen(text) < 5)
                return std::nullopt;
            return parseTime(text);
        };
        if (const auto minute = field("Angefangen", c.start))
            c.setStart(*minute, now);
        ImGui::SetItemTooltip("Zu spät auf Start gedrückt? Hier die richtige Uhrzeit eintragen.");
        ImGui::SameLine(0, 20);
        if (c.end)
        {
            if (const auto minute = field("Fertig", c.end))
                c.setEnd(*minute, now);
            ImGui::SetItemTooltip("Zu spät beendet? Hier die richtige Uhrzeit eintragen.");
            ImGui::SameLine(0, 20);
        }
        double minutes = double(c.breakSeconds(now)) / 60;
        ImGui::BeginDisabled(c.breakSince != 0);
        ImGui::SetNextItemWidth(120);
        if (flow::InputDouble("Min. unterbrochen", &minutes, 1, 5, "%.0f", ImGuiInputTextFlags_AutoSelectAll) && std::isfinite(minutes))
            c.breaks = std::llround(std::clamp(minutes, 0.0, std::max(0.0, double((c.end ? c.end : now) - c.start) / 60)) * 60);
        ImGui::EndDisabled();
        ImGui::SetItemTooltip("Wird von der Trainingszeit abgezogen, zum Beispiel ein Telefonat.");
    }

    const Session* Ui::openSession() const
    {
        for (const Session& s : m_store.sessions())
            if (s.name == m_session)
                return &s;
        return nullptr;
    }

    std::vector<Exercise> Ui::sessionExercises(const Session& session) const
    {
        std::vector<Exercise> list;
        for (const std::string& name : session.exercises)
            for (const Exercise& e : m_store.training())
                if (e.name == name)
                    list.push_back(e);
        return list;
    }

    // Läuft in jedem Bild, auch wenn gerade ein anderer Tab offen ist
    void Ui::runSession()
    {
        const Session* session = openSession();
        if (!m_clock || m_clock->end || m_clock->breakSince || !session)
            return;
        const long long now = unixNow();
        if (now >= m_run.until && m_run.advance(sessionExercises(*session), m_store.edit(m_runDay).setsDone, session->pause, now))
            changed();
        if (m_run.finished)
        {
            m_clock->finish(m_run.finished); // die Uhr bleibt stehen
            return play(Sound::Done);
        }
        using Phase = SessionRun::Phase;
        // Ein Ton je Wechsel, auch wenn mehrere nachgeholt wurden
        if (const std::tuple state{m_run.phase, m_run.right, m_run.history.size()}; state != m_heard)
        {
            m_heard = state;
            if (m_run.phase == Phase::Work)
                play(Sound::Go);
            else if (m_run.phase == Phase::Pause)
                play(Sound::Pause);
            else if (m_run.right)
                play(Sound::Switch);
        }
        // Die letzten drei Sekunden vor dem Satz anzählen
        if (const long long left = m_run.until - now; m_run.phase != Phase::Work && left >= 1 && left <= 3 && m_counted != now)
        {
            m_counted = now;
            play(Sound::Count);
        }
    }

    void Ui::play(Sound sound)
    {
        if (m_play && m_store.settings.sound)
            m_play(sound);
    }

    void Ui::soundBox()
    {
        if (flow::Checkbox("Ton", &m_store.settings.sound))
        {
            changed();
            play(Sound::Go); // zum Anhören
        }
        ImGui::SetItemTooltip("Töne für Satz, Pause und Seitenwechsel, dazu drei Sekunden Anzählen");
    }

    // Abweichung bei einem abgehakten Satz, true: doch nicht gemacht
    bool Ui::setFields(const SessionRun::Key& key)
    {
        auto& sets = m_store.edit(m_runDay).setsDone;
        const auto it = sets.find(key.first);
        if (it == sets.end() || !(it->second.mask & 1 << key.second))
            return false;
        const auto& all = m_store.training();
        const auto e = std::find_if(all.begin(), all.end(), [&](const Exercise& x) { return x.name == key.first; });
        ImGui::PushID("abweichung");
        int reps = it->second.reps.contains(key.second) ? it->second.reps[key.second] : 0;
        ImGui::SetNextItemWidth(110);
        if (flow::InputInt(e != all.end() && timed(*e) ? "Sek. geschafft" : "Wdh. geschafft", &reps, 1, 5,
                            ImGuiInputTextFlags_AutoSelectAll | ImGuiInputTextFlags_DisplayEmptyRefVal | ImGuiInputTextFlags_ParseEmptyRefVal))
        {
            if (reps > 0)
                it->second.reps[key.second] = std::min(reps, 3600);
            else
                it->second.reps.erase(key.second);
            changed();
        }
        ImGui::SetItemTooltip("Leer lassen, wenn es wie geplant war%s", e != all.end() && !e->reps.empty() ? (": " + e->reps).c_str() : "");
        ImGui::SameLine();
        const bool gone = flow::Button("Nicht gemacht");
        ImGui::PopID();
        return gone;
    }

    void Ui::pageSession()
    {
        const auto& all = m_store.sessions();
        auto session = std::find_if(all.begin(), all.end(), [&](const Session& s) { return s.name == m_session; });
        if (session == all.end())
        {
            endSession();
            m_session.clear();
            return;
        }
        if (!m_clock)
        {
            if (flow::Button("Zurück"))
            {
                m_session.clear();
                return;
            }
            ImGui::SameLine();
            heading(session->name.c_str(), 22);
            ImGui::SameLine();
            if (flow::Button("Ändern"))
                editSession(Session(*session), session->name);
        }
        if (!m_clock)
        {
            const SportEntry* last = nullptr;
            Date lastDate{};
            for (const auto& [date, d] : m_store.allDays())
                for (const SportEntry& e : d.sports)
                    if (e.session == session->name)
                        last = &e, lastDate = date;
            if (last)
                hint(std::format("Zuletzt am {}: {} Min.{}", shortDate(lastDate), number(last->minutes),
                                 last->effort > 0 ? " · " + effortText(last->effort) : ""));
        }
        if (session->exercises.empty())
            return hint("In dieser Session sind keine Übungen. Mit „Ändern“ fügst du welche hinzu.");
        const std::vector<Exercise> list = sessionExercises(*session);
        const Date day = m_clock ? m_runDay : m_today;
        const SessionRun::Sets setsNow = m_store.day(day).setsDone;
        const auto mask = [&](const Exercise& e)
        {
            const auto it = setsNow.find(e.name);
            return it == setsNow.end() ? 0 : it->second.mask & ((1 << e.sets) - 1);
        };
        const auto open = m_run.next(list, setsNow, m_run.at);

        if (!m_clock)
        {
            for (size_t i = 0; i < list.size(); ++i)
            {
                const Exercise& e = list[i];
                ImGui::Separator();
                exerciseThumb(e, 76, false);
                ImGui::SameLine(0, 12);
                flow::BeginGroup();
                heading(std::format("{}. {}", i + 1, e.name).c_str(), 16);
                std::string text = exerciseText(e);
                if (const auto last = lastWorkout(m_store, e.name, m_today))
                    text += std::format(" · zuletzt {}: {} {}{}", shortDate(last->first), last->second.count(),
                                        last->second.count() == 1 ? "Satz" : "Sätze",
                                        last->second.kg > 0 ? " mit " + kgText(last->second.kg) : "");
                hint(text);
                hint(sideText(e));
                ImGui::EndGroup();
            }
            if (list.empty())
                return;
            const bool begun = std::any_of(list.begin(), list.end(), [&](const Exercise& e) { return mask(e) != 0; });
            const bool finished = !open;
            ImGui::Spacing();
            if (begun)
                hint(finished ? "Heute schon komplett geschafft." : "Heute schon angefangen, es geht beim nächsten Satz weiter.");
            if (!finished && primary(begun ? "Weitermachen" : "Session starten"))
            {
                m_clock = TrainingClock{unixNow()};
                m_runDay = m_today;
                m_run.start(list, setsNow, m_clock->start);
                m_heard = {m_run.phase, false, 0};
            }
            if (!finished)
            {
                ImGui::SameLine(0, 20);
                soundBox();
            }
            if (begun)
            {
                if (!finished)
                    ImGui::SameLine();
                if (flow::Button("Von vorn beginnen"))
                    ImGui::OpenPopup("von vorn");
                if (ImGui::BeginPopup("von vorn"))
                {
                    flow::TextUnformatted("Die heute abgehakten Sätze dieser Session werden gelöscht.");
                    if (flow::Button("Ja, von vorn"))
                    {
                        for (const Exercise& e : list)
                            m_store.edit(m_today).setsDone.erase(e.name);
                        changed();
                        ImGui::CloseCurrentPopup();
                    }
                    ImGui::EndPopup();
                }
            }
            return;
        }

        m_animating = true; // Uhr läuft
        const long long now = unixNow();
        int doneSets = 0, allSets = 0;
        for (const Exercise& e : list)
        {
            doneSets += std::popcount(unsigned(mask(e)));
            allSets += e.sets;
        }
        heading(session->name.c_str(), 22);
        ImGui::PushStyleColor(ImGuiCol_PlotHistogram, kBlue);
        ImGui::ProgressBar(allSets ? float(doneSets) / float(allSets) : 0, {-FLT_MIN, 22},
                           std::format("{} von {} Sätzen", doneSets, allSets).c_str());
        ImGui::PopStyleColor();

        if (m_clock->end)
        {
            heading(open ? "Session beendet" : "Geschafft!");
            clockFields();
            timeline(list, session->pause);
            const double length = std::max(1.0, std::round(double(m_clock->seconds(now)) / 60));
            flow::TextUnformatted("Wie schwer war es?");
            effortSlider(m_effort);
            ImGui::Spacing();
            ImGui::BeginDisabled(m_effort == 0);
            if (primary(("Training speichern: " + number(length) + " Min.").c_str()))
            {
                const auto [date, start] = fromStamp(m_clock->start);
                m_store.edit(date).addSport({"Krafttraining", length, start, m_effort, session->name,
                                             std::round(double(m_clock->breakSeconds(now)) / 60)});
                changed();
                endSession();
            }
            ImGui::EndDisabled();
            ImGui::SameLine();
            if (open)
            {
                if (flow::Button("Doch weitermachen"))
                {
                    // Die Zeit seit dem Beenden zählt als Unterbrechung
                    m_clock->breaks += now - m_clock->end;
                    m_run.until += now - m_clock->end;
                    m_run.finished = 0;
                    m_clock->end = 0;
                    m_effort = 0;
                }
                ImGui::SameLine();
            }
            if (flow::Button("Nicht speichern"))
                endSession();
            hint("Die abgehakten Sätze bleiben auf jeden Fall gespeichert.");
            return;
        }
        const long long halted = m_clock->breakSince ? now - m_clock->breakSince : 0;
        long long planned = 0;
        for (const auto& [from, to] : m_run.plan(list, setsNow, session->pause, now - halted))
            planned = std::max(planned, to + halted);
        hint("Nach Plan fertig um " + timeText(fromStamp(planned).second));
        clockFields();
        ImGui::SameLine(0, 20);
        if (m_clock->breakSince)
        {
            if (primary("Weiter trainieren"))
            {
                m_run.until += now - m_clock->breakSince;
                m_clock->resume(now);
            }
            hint("Alles steht, bis du weitermachst.");
            timeline(list, session->pause);
            return;
        }
        if (flow::Button("Unterbrechen"))
            m_clock->pause(now);
        ImGui::SetItemTooltip("Hält Uhr und Ablauf an.");
        ImGui::SameLine(0, 20);
        soundBox();
        const bool narrow = flow::avail() < flow::kTwoColumns; // dann kommt der Countdown vor dem Zeitstrahl
        if (!narrow)
            timeline(list, session->pause);
        SessionRun::Sets& sets = m_store.edit(m_runDay).setsDone;
        const auto current = m_run.next(list, sets, m_run.at);
        if (!current) // gerade den letzten Satz gestrichen
        {
            m_run.finished = now;
            return;
        }
        m_run.at = *current;
        Exercise e = list[m_run.at];
        const int set = m_run.openSet(e, sets);
        const long long left = std::max(0LL, m_run.until - now);
        using Phase = SessionRun::Phase;

        if (!flow::columns("ablauf"))
            return;
        ImGui::TableNextColumn();
        if (beginCard("jetzt"))
        {
            const bool work = m_run.phase == Phase::Work;
            const std::string side = e.oneSided ? sideName(e, m_run.right) : "";
            heading((work ? "Los! Noch " + clockText(left)
                          : m_run.phase == Phase::Pause ? "Pause, noch " + clockText(left)
                                                        : (m_run.right ? "Seite wechseln, noch " : "Bereit machen, noch ") + clockText(left)).c_str(), 26);
            const int whole = work ? setSeconds(e) : m_run.phase == Phase::Pause ? session->pause : m_run.right ? SessionRun::kSwitch : SessionRun::kReady;
            ImGui::PushStyleColor(ImGuiCol_PlotHistogram, work ? kBlue : IM_COL32(69, 158, 153, 255));
            ImGui::ProgressBar(whole > 0 ? std::clamp(1 - float(left) / float(whole), 0.f, 1.f) : 1, {-FLT_MIN, 8}, "");
            ImGui::PopStyleColor();
            if (!work)
                hint("Gleich kommt:");
            heading(e.name.c_str(), 22);
            heading(std::format("Satz {} von {}{}{}", set + 1, e.sets, e.reps.empty() ? "" : ": " + e.reps, side.empty() ? "" : " · " + side).c_str(), 18);
            hint(sideText(e));

            if (primary(work ? "Schon fertig" : m_run.phase == Phase::Pause ? "Pause überspringen" : "Sofort los"))
                if (m_run.complete(list, sets, session->pause, now))
                    changed();
            ImGui::SameLine();
            if (flow::Button("+ 30 Sek."))
                m_run.until += 30;
            ImGui::SetItemTooltip("Du brauchst länger");
            ImGui::SameLine();
            if (flow::Button("Satz auslassen"))
                m_run.skip(list, sets, now);
            // Gilt ab jetzt für die Übung, das Gewicht wird bei jedem Training mitgespeichert.
            if (inputNumber("kg Gewicht", &e.kg, 1, "%.4g", 0, 500))
            {
                m_store.setExercise(e.name, e);
                changed();
            }
            if (m_run.right || !m_run.history.empty())
            {
                ImGui::Separator();
                if (!m_run.history.empty())
                {
                    const SessionRun::Key last = m_run.history.back();
                    const bool skipped = m_run.skipped.contains(last);
                    flow::TextUnformatted(std::format("Zuletzt: {}, Satz {}{}", last.first, last.second + 1, skipped ? ", ausgelassen" : "").c_str());
                    if (!skipped && setFields(last))
                    {
                        m_run.remove(last, sets);
                        changed();
                    }
                }
                if (flow::Button(m_run.right ? (sideName(e, false) + " nochmal").c_str() : "Letzten Satz nochmal"))
                {
                    m_run.back(list, sets, now);
                    changed();
                }
                ImGui::SameLine();
            }
            if (flow::Button("Session beenden"))
                m_clock->finish(now);
        }
        ImGui::EndChild();
        ImGui::TableNextColumn();
        showExercise(e);
        ImGui::EndTable();
        if (narrow)
            timeline(list, session->pause);
    }

    // Speichern, bei einer ausgewählten Messung dazu Löschen und Abbrechen
    Ui::FormAction Ui::measurementButtons(const char* save, bool editing, bool valid)
    {
        FormAction action = FormAction::None;
        ImGui::BeginDisabled(!valid);
        if (primary(editing ? "Änderung speichern" : save))
            action = FormAction::Save;
        ImGui::EndDisabled();
        if (!editing)
            return action;
        ImGui::SameLine();
        if (flow::Button("Löschen"))
            ImGui::OpenPopup("löschen");
        ImGui::SameLine();
        if (flow::Button("Abbrechen"))
            action = FormAction::Cancel;
        if (ImGui::BeginPopup("löschen"))
        {
            flow::TextUnformatted("Diese Messung wirklich löschen?");
            if (flow::Button("Ja, löschen"))
            {
                action = FormAction::Remove;
                ImGui::CloseCurrentPopup();
            }
            ImGui::EndPopup();
        }
        return action;
    }

    // Datum und Uhrzeit für beide Felder. Leer: Eingabe ist noch nicht gültig.
    std::optional<Ui::Moment> Ui::momentForm(bool editing, bool noTime, bool allowFuture, const char* scope)
    {
        ImGui::SetNextItemWidth(130);
        const bool typed = flow::InputText("Datum", m_dateText, sizeof m_dateText, ImGuiInputTextFlags_AutoSelectAll);
        const auto date = parseShortDate(m_dateText);
        const bool future = date && *date > m_today && !allowFuture;
        if (typed && date && !future && !editing)
            m_date = *date; // oben mitblättern
        ImGui::SameLine(0, 24);
        if (!m_timeEdited)
            setText(m_time, timeText(minuteNow()));
        ImGui::SetNextItemWidth(90);
        if (flow::InputText("Uhrzeit", m_time, sizeof m_time, ImGuiInputTextFlags_AutoSelectAll))
            m_timeEdited = true;
        if (!editing)
        {
            ImGui::SameLine(0, 24);
            if (flow::Button("Jetzt"))
            {
                m_date = m_today;
                setText(m_dateText, shortDate(m_date));
                m_timeEdited = false;
                m_weight = m_belly = 0;
            }
        }

        auto minute = parseTime(m_time);
        if (editing && noTime && !m_time[0])
            minute = -1;
        ImGui::SameLine(0, 24);
        ImGui::AlignTextToFramePadding();
        hint(!date     ? "Datum bitte wie 29.12.2026 eingeben."
             : future  ? "Das Datum liegt in der Zukunft."
             : !minute ? "Uhrzeit bitte wie 07:30 eingeben."
             : editing ? "Gilt für die ausgewählte Messung."
                       : scope);
        if (!date || future || !minute)
            return std::nullopt;
        return Moment{*date, *minute};
    }

    void Ui::weightForm(const std::optional<Moment>& when)
    {
        heading(m_editWeighing ? "Gewicht ändern" : "Gewicht");
        double last = 0;
        Date lastDate{};
        for (const auto& [date, d] : m_store.allDays())
            if (date <= m_date && !d.weighings.empty())
                last = d.weighings.back().scale, lastDate = date;
        inputMeasure("kg auf der Waage", &m_weight, 0.1, 300, last);
        ImGui::AlignTextToFramePadding();
        flow::TextUnformatted("Ich trage:");
        double clothes = 0;
        std::string worn;
        for (size_t i = 0; i < kClothes.size(); ++i)
        {
            ImGui::SameLine();
            flow::Checkbox(kClothes[i], &m_worn[i]);
            if (m_worn[i])
            {
                clothes += m_store.settings.clothes[i];
                worn += (worn.empty() ? "" : ", ") + std::string(kClothes[i]);
            }
        }
        if (m_weight == 0)
            hint(last > 0 ? "Zuletzt auf der Waage: " + number(last, 1) + " kg am " + shortDate(lastDate) : "Noch nichts gemessen.");
        else
            hint(std::format("Ohne Kleidung: {} kg ({} kg abgezogen)", number(m_weight - clothes, 1), number(clothes, 1)));

        const bool editing = m_editWeighing.has_value();
        const FormAction action = measurementButtons("Gewicht speichern", editing, m_weight >= 40 && when);
        if (action == FormAction::None)
            return;
        if (action != FormAction::Cancel)
        {
            if (editing)
            {
                auto& list = m_store.edit(m_editWeighing->first).weighings;
                list.erase(list.begin() + std::ptrdiff_t(m_editWeighing->second));
            }
            if (action == FormAction::Save)
                m_store.edit(when->date).addWeighing({when->minute, m_weight, clothes, worn});
            changed();
        }
        // Nach einer neuen Messung bleiben Datum und Uhrzeit für das andere Feld stehen.
        if (editing)
            loadMeasurements();
        else
            loadWeight();
    }

    void Ui::bellyForm(const std::optional<Moment>& when)
    {
        heading(m_editBelly ? "Bauchumfang ändern" : "Bauchumfang");
        double last = 0;
        Date lastDate{};
        for (const auto& [date, d] : m_store.allDays())
            if (date <= m_date && !d.bellies.empty())
                last = d.bellies.back().cm, lastDate = date;
        inputMeasure("cm", &m_belly, 0.5, 250, last);
        hint(last > 0 && m_belly == 0 ? "Zuletzt: " + number(last, 1) + " cm am " + shortDate(lastDate)
                                      : "Ohne Kleidung messen, einmal pro Woche reicht.");

        const bool editing = m_editBelly.has_value();
        const FormAction action = measurementButtons("Bauch speichern", editing, m_belly >= 40 && when);
        if (action == FormAction::None)
            return;
        if (action != FormAction::Cancel)
        {
            if (editing)
            {
                auto& list = m_store.edit(m_editBelly->first).bellies;
                list.erase(list.begin() + std::ptrdiff_t(m_editBelly->second));
            }
            if (action == FormAction::Save)
                m_store.edit(when->date).addBelly({when->minute, m_belly});
            changed();
        }
        if (editing)
            loadMeasurements();
        else
            loadBelly();
    }

    // Eine Messung aus dem Graphen: ihr Datum und ihre Uhrzeit nach oben übernehmen
    void Ui::editMoment(Date date, int minute)
    {
        setText(m_dateText, shortDate(date));
        setText(m_time, minute >= 0 ? timeText(minute) : "");
        m_timeEdited = true;
    }

    void Ui::leavePage()
    {
        // Angefangene Änderungen verwerfen, neu Eingetipptes stehen lassen
        if (m_editSport)
        {
            m_sport.clear();
            m_sportEffort = 0;
        }
        if (m_editWeighing || m_editBelly || m_editSport)
            loadMeasurements();
        m_timeEdited = false;
    }

    void Ui::sportForm()
    {
        const auto& kinds = m_store.sports();
        const auto choose = [&](const Sport& s)
        {
            m_sport = s.name;
            m_sportMinutes = s.minutes;
        };
        if (m_sport.empty() && !kinds.empty())
            choose(kinds.front());

        const bool editing = m_editSport.has_value();
        heading(editing ? "Sport ändern" : "Sport eintragen");
        ImGui::SetNextItemWidth(260);
        if (flow::BeginCombo("Sportart", m_sport.empty() ? "Erst rechts anlegen" : m_sport.c_str()))
        {
            for (const Sport& s : kinds)
                if (ImGui::Selectable(s.name.c_str(), s.name == m_sport))
                    choose(s);
            ImGui::EndCombo();
        }
        inputNumber("Minuten", &m_sportMinutes, 5, "%.0f", 0, 1440);
        flow::TextUnformatted("Wie schwer war es? (freiwillig)");
        effortSlider(m_sportEffort);
    }

    void Ui::pageSport()
    {
        const bool editing = m_editSport.has_value();
        const bool noTime = editing && m_store.day(m_editSport->first).sports[m_editSport->second].start < 0;
        const auto when = momentForm(editing, noTime, true, "Geht auch vorher, zum Planen.");
        if (!flow::columns("sport"))
            return;
        ImGui::TableNextColumn();
        if (beginCard("eintragen"))
        {
            sportForm();
            const FormAction action =
                measurementButtons("Eintragen", editing, when && !m_sport.empty() && m_sportMinutes > 0);
            if (action != FormAction::None)
            {
                if (action != FormAction::Cancel)
                {
                    std::string session; // bleibt beim Ändern erhalten
                    double breaks = 0;
                    if (editing)
                    {
                        auto& list = m_store.edit(m_editSport->first).sports;
                        session = list[m_editSport->second].session;
                        breaks = list[m_editSport->second].breaks;
                        list.erase(list.begin() + std::ptrdiff_t(m_editSport->second));
                    }
                    if (action == FormAction::Save)
                        m_store.edit(when->date).addSport({m_sport, m_sportMinutes, when->minute, m_sportEffort, session, breaks});
                    changed();
                }
                if (editing)
                    loadMeasurements();
                m_sport.clear();
                m_sportEffort = 0;
            }

            ImGui::Separator();
            heading(longDate(m_date).c_str(), 16);
            const Day& day = m_store.day(m_date);
            for (size_t i = 0; i < day.sports.size(); ++i)
            {
                const SportEntry& e = day.sports[i];
                ImGui::PushID(int(i));
                ImGui::TextWrapped("%s%s, %s Min.", e.start >= 0 ? (timeText(e.start) + "  ").c_str() : "",
                                   e.name.c_str(), number(e.minutes).c_str());
                if (e.breaks > 0)
                    hint(number(e.breaks) + " Min. unterbrochen, nicht mitgezählt");
                if (e.effort > 0 || !e.session.empty())
                    hint(e.session + (e.effort > 0 && !e.session.empty() ? " · " : "") + effortText(e.effort));
                if (flow::SmallButton("Ändern"))
                {
                    m_editSport = {m_date, i};
                    m_sport = e.name;
                    m_sportMinutes = e.minutes;
                    m_sportEffort = e.effort;
                    editMoment(m_date, e.start);
                }
                ImGui::PopID();
            }
            int sets = 0;
            for (const auto& [name, w] : day.setsDone)
                sets += w.count();
            if (sets)
                hint(std::format("Kraftübungen: {} {} abgehakt", sets, sets == 1 ? "Satz" : "Sätze"));
            if (day.sports.empty() && !sets)
                hint("Noch nichts eingetragen.");

            int count = 0;
            double minutes = 0;
            const Date monday = m_date - days(weekday(m_date) - 1);
            for (Date d = monday; d < monday + days(7); d += days(1))
                for (const SportEntry& e : m_store.day(d).sports)
                {
                    ++count;
                    minutes += e.minutes;
                }
            ImGui::Separator();
            hint(std::format("Diese Woche: {}-mal Sport, zusammen {} Minuten", count, number(minutes)));
        }
        ImGui::EndChild();
        ImGui::TableNextColumn();
        if (beginCard("sportarten"))
            sportKinds();
        ImGui::EndChild();
        ImGui::EndTable();
    }

    void Ui::sportKinds()
    {
        const auto fill = [&](const Sport& s, const std::string& editing)
        {
            setText(m_kindName, s.name);
            setText(m_kindNote, s.note);
            m_kindMinutes = s.minutes;
            m_editKind = editing;
        };
        heading(m_editKind.empty() ? "Neue Sportart" : "Sportart ändern");
        ImGui::SetNextItemWidth(260);
        flow::InputText("Name", m_kindName, sizeof m_kindName);
        inputNumber("Minuten, übliche Dauer", &m_kindMinutes, 5, "%.0f", 0, 1440);
        ImGui::SetNextItemWidth(260);
        flow::InputTextWithHint("Notiz", "freiwillig, z. B. Halle", m_kindNote, sizeof m_kindNote);
        const auto& kinds = m_store.sports();
        const bool taken = m_editKind != m_kindName && std::any_of(kinds.begin(), kinds.end(), [&](const Sport& s)
                                                                   { return s.name == m_kindName; });
        if (taken)
            hint("Diese Sportart gibt es schon.");
        ImGui::BeginDisabled(!m_kindName[0] || taken || m_kindMinutes <= 0);
        if (primary("Speichern"))
        {
            m_store.setSport(m_editKind, {m_kindName, m_kindMinutes, m_kindNote});
            changed();
            if (!m_editSport) // gleich zum Eintragen ausgewählt
            {
                m_sport = m_kindName;
                m_sportMinutes = m_kindMinutes;
            }
            else if (m_sport == m_editKind)
                m_sport = m_kindName;
            fill({}, "");
        }
        ImGui::EndDisabled();
        if (!m_editKind.empty())
        {
            ImGui::SameLine();
            if (flow::Button("Abbrechen"))
                fill({}, "");
        }

        ImGui::Spacing();
        heading("Meine Sportarten");
        std::optional<Sport> edit;
        std::string remove;
        for (const Sport& s : kinds)
        {
            ImGui::PushID(s.name.c_str());
            ImGui::Separator();
            ImGui::TextWrapped("%s", s.name.c_str());
            hint(number(s.minutes) + " Min." + (s.note.empty() ? "" : " · " + s.note));
            if (flow::SmallButton("Ändern"))
                edit = s;
            ImGui::SameLine();
            if (flow::SmallButton("Löschen"))
                ImGui::OpenPopup("löschen");
            if (ImGui::BeginPopup("löschen"))
            {
                flow::TextUnformatted("Wirklich löschen? Alte Einträge bleiben.");
                if (flow::Button("Ja, löschen"))
                {
                    remove = s.name;
                    ImGui::CloseCurrentPopup();
                }
                ImGui::EndPopup();
            }
            ImGui::PopID();
        }
        if (kinds.empty())
            hint("Noch keine. Oben kannst du die erste anlegen.");
        if (edit)
            fill(*edit, edit->name);
        if (!remove.empty())
        {
            m_store.removeSport(remove);
            changed();
            if (m_editKind == remove)
                fill({}, "");
            if (!m_editSport && m_sport == remove)
                m_sport.clear();
        }
    }

    void Ui::pageMeasure()
    {
        const bool noTime = m_editWeighing
                                ? m_store.day(m_editWeighing->first).weighings[m_editWeighing->second].minute < 0
                                : m_editBelly && m_store.day(m_editBelly->first).bellies[m_editBelly->second].minute < 0;
        const auto when = momentForm(m_editWeighing || m_editBelly, noTime, false, "Gilt für Gewicht und Bauchumfang.");
        const bool single = flow::avail() < flow::kTwoColumns;
        if (flow::columns("messen"))
        {
            // Nebeneinander gleich hoch, damit die Graphen nicht springen
            const auto form = [&](const char* id) { return single ? beginCard(id) : ImGui::BeginChild(id, {0, 200}, ImGuiChildFlags_Borders); };
            ImGui::TableNextColumn();
            if (form("gewicht"))
            {
                ImGui::BeginDisabled(m_editBelly.has_value()); // immer nur eine Messung ändern
                weightForm(when);
                ImGui::EndDisabled();
            }
            ImGui::EndChild();
            ImGui::TableNextColumn();
            if (form("bauch"))
            {
                ImGui::BeginDisabled(m_editWeighing.has_value());
                bellyForm(when);
                ImGui::EndDisabled();
            }
            ImGui::EndChild();

            std::vector<ChartPoint> weights, bellies;
            for (const auto& [date, d] : m_store.allDays())
            {
                for (size_t i = 0; i < d.weighings.size(); ++i)
                {
                    const Weighing& w = d.weighings[i];
                    weights.push_back({date, i, w.minute, w.net(), w.worn.empty() ? "" : "ohne " + w.worn});
                }
                for (size_t i = 0; i < d.bellies.size(); ++i)
                    bellies.push_back({date, i, d.bellies[i].minute, d.bellies[i].cm, ""});
            }
            ImGui::TableNextColumn();
            if (const auto hit = chart("Gewicht", "kg", weights, 80, m_editWeighing))
            {
                const Weighing& w = m_store.day(hit->date).weighings[hit->index];
                loadBelly();
                m_editWeighing = {hit->date, hit->index};
                m_weight = w.scale;
                editMoment(hit->date, w.minute);
                for (size_t c = 0; c < kClothes.size(); ++c)
                    m_worn[c] = w.worn.find(kClothes[c]) != std::string::npos;
            }
            ImGui::TableNextColumn();
            if (const auto hit = chart("Bauchumfang", "cm", bellies, 92, m_editBelly))
            {
                loadWeight();
                m_editBelly = {hit->date, hit->index};
                m_belly = hit->value;
                editMoment(hit->date, hit->minute);
            }
            ImGui::EndTable();
        }
        hint("Zum Ändern oder Löschen einen Punkt anklicken.");
    }

    void Ui::pageReview()
    {
        heading("Kalorienziel");
        hint("Schaut, wie schnell sich dein Gewicht ändert, und ob dein Kalorienziel dazu passt.");
        const Advice a = advise(m_store, m_today);
        ImGui::TextWrapped("%s", a.text.c_str());
        if (a.kcalChange != 0)
        {
            const double target = m_store.settings.targetKcal + a.kcalChange;
            if (primary(("Ziel von " + number(m_store.settings.targetKcal) + " auf " + number(target) + " kcal ändern")
                            .c_str()))
            {
                m_store.settings.targetKcal = m_targetKcal = target;
                m_store.settings.targetChanged = m_today;
                changed();
            }
        }

        ImGui::Spacing();
        scanHistory();
        ImGui::Spacing();
        heading("Alle Werte");
        if (ImGui::BeginTable("werte", 6, ImGuiTableFlags_RowBg))
        {
            const bool slim = flow::avail() < 640; // Einheiten stehen dann nur oben
            static constexpr std::array wide{"Datum", "Gewicht", "Bauch", "Kalorien", "Eiweiß", "Sport"};
            static constexpr std::array narrow{"Datum", "kg", "cm", "kcal", "g Eiw.", "Sport"};
            for (size_t i = 0; i < wide.size(); ++i)
                ImGui::TableSetupColumn(slim ? narrow[i] : wide[i], ImGuiTableColumnFlags_WidthStretch, i == 0 ? (slim ? 1.7f : 2.2f) : i == 5 ? 2.f : 1.f);
            ImGui::TableHeadersRow();
            const auto& all = m_store.allDays();
            for (auto it = all.rbegin(); it != all.rend(); ++it)
            {
                const Day& d = it->second;
                const std::string sport = sportText(d);
                if (!d.weight() && !d.belly() && d.entries.empty() && sport.empty())
                    continue;
                const Nutrition n = eaten(d);
                const auto cell = [](const std::string& s)
                {
                    ImGui::TableNextColumn();
                    flow::TextUnformatted(s.c_str());
                };
                cell(slim ? shortDate(it->first) : longDate(it->first));
                std::string weights, bellies; // alle Messungen des Tages
                for (const Weighing& w : d.weighings)
                    weights += number(w.net(), 1) + (slim ? "\n" : " kg\n");
                for (const BellyMeasure& b : d.bellies)
                    bellies += number(b.cm, 1) + (slim ? "\n" : " cm\n");
                for (std::string* text : {&weights, &bellies})
                {
                    if (!text->empty())
                        text->pop_back();
                    cell(text->empty() ? "–" : *text);
                }
                cell(d.entries.empty() ? "–" : number(n.kcal) + (slim ? "" : " kcal"));
                cell(d.entries.empty() ? "–" : number(n.protein) + (slim ? "" : " g"));
                ImGui::TableNextColumn();
                ImGui::TextWrapped("%s", sport.empty() ? "–" : sport.c_str());
            }
            ImGui::EndTable();
        }
    }

    std::optional<Ui::ChartPoint> Ui::chart(const char* title, const char* unit, std::vector<ChartPoint> pts, double goal,
                                            const std::optional<std::pair<Date, size_t>>& selected)
    {
        ImGui::Spacing();
        heading((std::string(title) + " in " + unit + ", letzte 90 Tage").c_str(), 16);
        std::erase_if(pts, [&](const ChartPoint& c) { return c.date <= m_today - days(90) || c.date > m_today; });

        double lo = goal, hi = goal;
        for (const ChartPoint& c : pts)
        {
            lo = std::min(lo, c.value);
            hi = std::max(hi, c.value);
        }
        const double step = hi - lo > 12 ? 5 : hi - lo > 5 ? 2 : 1;
        lo = std::floor(lo / step - .5) * step;
        hi = std::ceil(hi / step + .5) * step;
        // Zeitstrahl in Tagen: von der ersten Messung bis jetzt, am Anfang sieht man so auch die Uhrzeiten.
        const auto when = [](const ChartPoint& c)
        {
            return double(c.date.time_since_epoch().count()) + (c.minute >= 0 ? c.minute / 1440.0 : 0.3); // unbekannt: morgens
        };
        const double today = double(m_today.time_since_epoch().count());
        double until = today + minuteNow() / 1440.0, from = pts.empty() ? until - 14 : when(pts.front());
        for (const ChartPoint& c : pts)
        {
            from = std::min(from, when(c));
            until = std::max(until, when(c));
        }
        from = std::min(from, until - 0.5);
        const double margin = (until - from) * 0.04;
        from -= margin;
        until += margin;

        const float height = 270;
        const ImVec2 size{ImGui::GetContentRegionAvail().x, height};
        const ImVec2 p = ImGui::GetCursorScreenPos();
        const bool clicked = ImGui::InvisibleButton(title, size);
        const bool hovered = ImGui::IsItemHovered();
        ImDrawList* list = ImGui::GetWindowDrawList();
        list->AddRectFilled(p, {p.x + size.x, p.y + size.y}, kSurface, 8);
        const float x0 = p.x + 50, x1 = p.x + size.x - 64, y0 = p.y + 16, y1 = p.y + size.y - 32;
        const auto px = [&](double t) { return x0 + (x1 - x0) * float((t - from) / (until - from)); };
        const auto py = [&](double v) { return y1 - (y1 - y0) * float((v - lo) / (hi - lo)); };
        const auto dayMonth = [](Date d)
        {
            const std::chrono::year_month_day ymd(d);
            return std::format("{}.{}.", unsigned(ymd.day()), unsigned(ymd.month()));
        };
        const float fs = ImGui::GetFontSize();
        for (double v = lo; v <= hi + 1e-6; v += step)
        {
            list->AddLine({x0, py(v)}, {x1, py(v)}, kGrid, 1);
            const std::string s = number(v);
            list->AddText({x0 - 10 - ImGui::CalcTextSize(s.c_str()).x, py(v) - fs / 2}, kDim, s.c_str());
        }
        double tick = 30; // Abstand der Striche in Tagen
        for (const double t : {14.0, 7.0, 2.0, 1.0, 0.5, 0.25, 0.125})
            if ((until - from) / t <= 7)
                tick = t;
        for (double t = today + std::ceil((from - today) / tick) * tick; t <= until; t += tick)
        {
            const double day = std::floor(t + 1e-6);
            const int minute = int(std::lround((t - day) * 1440));
            const std::string s = minute > 0 ? timeText(minute) : dayMonth(Date(days(int(day))));
            list->AddLine({px(t), y0}, {px(t), y1}, kGrid, 1);
            list->AddText({px(t) - ImGui::CalcTextSize(s.c_str()).x / 2, y1 + 8}, minute > 0 ? kDim : kText, s.c_str());
        }
        for (float x = x0; x < x1; x += 10)
            list->AddLine({x, py(goal)}, {std::min(x + 6, x1), py(goal)}, kDim, 1.5f);
        const std::string goalText = "Ziel " + number(goal);
        list->AddText({x1 + 8, py(goal) - fs / 2}, kDim, goalText.c_str());

        if (pts.empty())
        {
            const char* text = "Noch keine Werte.";
            list->AddText({(x0 + x1 - ImGui::CalcTextSize(text).x) / 2, (y0 + y1) / 2 - fs / 2}, kDim, text);
            return std::nullopt;
        }

        const auto pos = [&](const ChartPoint& c)
        {
            return ImVec2{px(when(c)), py(c.value)};
        };
        // Die Linie geht durch alle Messungen, der Reihe nach
        const ChartPoint* before = nullptr;
        for (const ChartPoint& c : pts)
        {
            if (before)
                list->AddLine(pos(*before), pos(c), kBlue, 2);
            before = &c;
        }
        for (const ChartPoint& c : pts)
        {
            list->AddCircleFilled(pos(c), 6, kSurface);
            list->AddCircleFilled(pos(c), 4, kBlue);
            if (selected && selected->first == c.date && selected->second == c.index)
                list->AddCircle(pos(c), 9, kText, 0, 2);
        }
        // Letzter Wert rechts neben seinem Punkt, frei von der Linie und der Beschriftung vom Ziel
        const std::string last = number(before->value, 1);
        float labelY = pos(*before).y - fs / 2;
        if (std::abs(pos(*before).y - py(goal)) < fs + 2)
            labelY = py(goal) + (pos(*before).y > py(goal) ? fs / 2 + 2 : -fs * 1.5f - 2);
        list->AddText({pos(*before).x + 12, labelY}, kText, last.c_str());

        if (!hovered)
            return std::nullopt;
        const ImVec2 mouse = ImGui::GetIO().MousePos;
        const auto distance = [&](const ChartPoint& c) { return std::hypot(pos(c).x - mouse.x, pos(c).y - mouse.y); };
        const ChartPoint near = *std::min_element(pts.begin(), pts.end(), [&](const auto& a, const auto& b)
                                                  { return distance(a) < distance(b); });
        if (distance(near) > 40)
            return std::nullopt;
        list->AddCircleFilled(pos(near), 6, kBlue);
        ImGui::SetMouseCursor(ImGuiMouseCursor_Hand);
        ImGui::SetTooltip("%s%s\n%s %s%s\nZum Ändern klicken", longDate(near.date).c_str(),
                          near.minute >= 0 ? (", " + timeText(near.minute)).c_str() : "", number(near.value, 1).c_str(),
                          unit, near.note.empty() ? "" : (" (" + near.note + ")").c_str());
        return clicked ? std::optional(near) : std::nullopt;
    }

    void Ui::cloudSettings()
    {
        if (!m_cloud)
            return;
        CloudSync& c = *m_cloud;
        heading("Abgleich mit deinem Server");
        const auto secret = [](const char* label, auto& buffer) { flow::InputText(label, buffer.data(), buffer.size(), ImGuiInputTextFlags_Password); };
        if (c.loggingIn())
        {
            flow::TextUnformatted("Verbinde …");
            if (flow::Button("Abbrechen##abgleich"))
                c.cancelLogin();
        }
        else if (c.connected())
        {
            flow::TextUnformatted(("Verbunden als " + c.account().login + " mit " + c.account().server.substr(c.account().server.find("://") + 3)).c_str());
            hint(c.busy() ? "Gleicht gerade ab …"
                 : c.waiting() ? "Neue Daten sind da und kommen dazu, sobald kein Formular mehr offen ist und kein Training läuft."
                 : c.last() ? "Zuletzt abgeglichen um " + timeText(fromStamp(c.last()).second)
                            : "Noch nicht abgeglichen");
            ImGui::BeginDisabled(c.busy() || c.waiting());
            if (primary("Jetzt abgleichen"))
                c.syncNow();
            ImGui::EndDisabled();
            ImGui::SameLine();
            if (flow::Button("Trennen"))
                ImGui::OpenPopup("trennen");
            if (ImGui::BeginPopup("trennen"))
            {
                flow::TextUnformatted("Die Daten bleiben hier und auf dem Server, werden aber nicht mehr abgeglichen.");
                if (flow::Button("Ja, trennen"))
                {
                    c.disconnect();
                    ImGui::CloseCurrentPopup();
                }
                ImGui::EndPopup();
            }
            ImGui::SameLine();
            if (flow::Button("Passwort ändern"))
                ImGui::OpenPopup("passwort");
            if (ImGui::BeginPopup("passwort"))
            {
                ImGui::SetNextItemWidth(220);
                secret("Altes Passwort", m_cloudPassword);
                ImGui::SetNextItemWidth(220);
                secret("Neues Passwort", m_cloudFresh);
                hint("Danach müssen sich alle anderen Geräte neu anmelden.");
                ImGui::BeginDisabled(!m_cloudPassword[0] || !m_cloudFresh[0]);
                if (primary("Ändern"))
                {
                    c.changePassword(m_cloudPassword.data(), m_cloudFresh.data());
                    m_cloudPassword.fill(0);
                    m_cloudFresh.fill(0);
                    ImGui::CloseCurrentPopup();
                }
                ImGui::EndDisabled();
                ImGui::EndPopup();
            }
            if (!c.error().empty())
                hint(c.error());
            hint("Läuft nach jeder Änderung und jede Minute von allein. Ist gerade kein Netz da, wird es später nachgeholt.");
        }
        else
        {
            if (flow::RadioButton("Anmelden", !m_cloudCreate))
                m_cloudCreate = false;
            ImGui::SameLine();
            if (flow::RadioButton("Neues Konto", m_cloudCreate))
                m_cloudCreate = true;
            ImGui::SetNextItemWidth(320);
            inputString("Adresse", m_cloudAddress);
            ImGui::SetNextItemWidth(320);
            inputString("E-Mail", m_cloudName);
            ImGui::SetNextItemWidth(320);
            secret("Passwort", m_cloudPassword);
            if (m_cloudCreate)
            {
                ImGui::SetNextItemWidth(320);
                inputString("Einladungscode", m_cloudCode);
            }
            ImGui::BeginDisabled(m_cloudAddress.empty() || m_cloudName.empty() || !m_cloudPassword[0]);
            if (primary(m_cloudCreate ? "Konto anlegen" : "Anmelden##los"))
            {
                if (m_cloudCreate)
                    c.create(m_cloudAddress, m_cloudName, m_cloudPassword.data(), m_cloudCode);
                else
                    c.connect(m_cloudAddress, m_cloudName, m_cloudPassword.data());
                m_cloudPassword.fill(0);
            }
            ImGui::EndDisabled();
            if (!c.error().empty())
                hint(c.error());
            hint(m_cloudCreate ? "Mindestens 10 Zeichen für das Passwort. Den Einladungscode bekommst du von dem, der den Server betreibt."
                               : "Auf jedem Gerät mit demselben Konto anmelden, dann haben alle dieselben Daten.");
        }
        ImGui::Spacing();
    }

    void Ui::pageSettings()
    {
        heading("Tagesziele");
        inputNumber("kcal pro Tag", &m_targetKcal, 50, "%.0f", 1800, 4000);
        inputNumber("g Eiweiß pro Tag", &m_targetProtein, 5, "%.0f", 50, 300);
        hint("Schätzwerte aus deinem Plan: Mann 2.300–2.400 kcal, Frau 150–200 kcal weniger.");
        Settings& s = m_store.settings;
        ImGui::BeginDisabled(m_targetKcal == s.targetKcal && m_targetProtein == s.targetProtein);
        if (primary("Übernehmen"))
        {
            if (m_targetKcal != s.targetKcal)
                s.targetChanged = m_today;
            s.targetKcal = m_targetKcal;
            s.targetProtein = m_targetProtein;
            changed();
        }
        ImGui::EndDisabled();

        ImGui::Spacing();
        heading("Gewicht der Kleidung");
        for (size_t i = 0; i < kClothes.size(); ++i)
            if (inputNumber((std::string("kg ") + kClothes[i]).c_str(), &s.clothes[i], 0.1, "%.2f", 0, 5))
            {
                m_store.updateClothes();
                changed();
            }
        hint("Geschätzt. Genauer: einmal mit und einmal ohne wiegen. Gilt auch für alte Messungen.");

        ImGui::Spacing();
        cloudSettings();
        heading("Daten");
        hint((m_cloud && m_cloud->connected() ? "Liegt auf diesem Gerät und auf deinem Server:\n" : "Alles bleibt auf diesem Gerät:\n") + m_store.path());
        hint("Mahlzeiten rechnen nur mit deinen Lebensmitteln.");
        hint("Produktdaten und Produktbilder: Open Food Facts, openfoodfacts.org (Daten ODbL, Bilder CC BY-SA).");
        hint("Schweizer Nährwertdatenbank: Bundesamt für Lebensmittelsicherheit und Veterinärwesen BLV, naehrwertdaten.ch.");
        hint("Max Rubner-Institut (2025): Bundeslebensmittelschlüssel (BLS), Version 4.0. DOI 10.25826/Data20251217-134202-0, "
             "CC BY 4.0.");
        hint("Artikelnummern: Lidl Deutschland, lidl.de, und Lidl Schweiz, sortiment.lidl.ch. Verschickt wird nur, welche Produktseite "
             "gelesen wird, bei der Namenssuche der Name des Lebensmittels.");
        if (ImGui::CollapsingHeader("Log für die Fehlersuche"))
        {
            hint(m_store.path() + "/log/log.txt");
            hint("Steht drin: Barcodes, Antworten aus dem Internet, Kamera, Fehler und Abstürze. Bleibt auf diesem Gerät.");
            const double now = ImGui::GetTime();
            if (m_logLines.empty() || now - m_logRead > 2)
            {
                m_logLines = lastLogLines(40);
                m_logRead = now;
            }
            for (const std::string& line : m_logLines)
                ImGui::TextWrapped("%s", line.c_str());
        }
    }
}
