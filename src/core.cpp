#include "core.h"
#include "uuid.h"
#include "versions.h"
#include "log.h"

#include <bit>
#include <nlohmann/json.hpp>

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <ctime>
#include <filesystem>
#include <format>
#include <fstream>
#include <sstream>
#include <stdexcept>

using nlohmann::json;

namespace tagwerk
{
    namespace
    {
        constexpr double kGoalWeight = 80;
        constexpr double kMinTarget = 2000;
        constexpr int kStep = 150;

        // Umlaute für die Sortierung wie ihre Grundbuchstaben behandeln.
        std::string sortKey(const std::string& s)
        {
            static const std::pair<std::string, std::string> map[]{
                {"Ä", "A"}, {"Ö", "O"}, {"Ü", "U"}, {"ä", "a"}, {"ö", "o"}, {"ü", "u"}, {"ß", "ss"}};
            std::string out = s;
            for (const auto& [from, to] : map)
                for (size_t p = 0; (p = out.find(from, p)) != std::string::npos; p += to.size())
                    out.replace(p, from.size(), to);
            for (char& ch : out)
                if (ch >= 'A' && ch <= 'Z')
                    ch = char(ch - 'A' + 'a');
            return out;
        }
    }

    // ---------------------------------------------------------------- Datum und Zahlen

    Date todayLocal()
    {
        const std::time_t now = std::time(nullptr);
        const std::tm t = *std::localtime(&now);
        return std::chrono::year{t.tm_year + 1900} / (t.tm_mon + 1) / t.tm_mday;
    }

    std::string entryKey(const std::string& kind, const std::string& name) { return kind + "|" + name; }

    long long unixNow() { return std::time(nullptr); }

    long long stampOf(Date date, int minute)
    {
        const std::chrono::year_month_day ymd(date);
        std::tm t{};
        t.tm_year = int(ymd.year()) - 1900;
        t.tm_mon = int(unsigned(ymd.month())) - 1;
        t.tm_mday = int(unsigned(ymd.day()));
        t.tm_hour = minute / 60;
        t.tm_min = minute % 60;
        t.tm_isdst = -1; // Sommerzeit selbst bestimmen
        return std::mktime(&t);
    }

    std::pair<Date, int> fromStamp(long long stamp)
    {
        const std::time_t seconds = std::time_t(stamp);
        const std::tm t = *std::localtime(&seconds);
        const std::chrono::year_month_day ymd{std::chrono::year(t.tm_year + 1900), std::chrono::month(unsigned(t.tm_mon) + 1),
                                              std::chrono::day(unsigned(t.tm_mday))};
        return {Date(ymd), t.tm_hour * 60 + t.tm_min};
    }

    int minuteNow()
    {
        const std::time_t now = std::time(nullptr);
        const std::tm t = *std::localtime(&now);
        return t.tm_hour * 60 + t.tm_min;
    }

    std::string timeText(int minute) { return std::format("{:02}:{:02}", minute / 60, minute % 60); }

    std::optional<int> parseTime(const std::string& text)
    {
        int h = 0, m = 0, used = 0;
        if (std::sscanf(text.c_str(), "%2d:%2d%n", &h, &m, &used) != 2 || used != int(text.size()) || h < 0 ||
            h > 23 || m < 0 || m > 59)
            return std::nullopt;
        return h * 60 + m;
    }

    void Day::addWeighing(const Weighing& w)
    {
        const auto at = std::upper_bound(weighings.begin(), weighings.end(), w.minute,
                                         [](int minute, const Weighing& o) { return minute < o.minute; });
        weighings.insert(at, w);
    }

    std::optional<double> Day::weight() const
    {
        if (weighings.empty())
            return std::nullopt;
        double sum = 0;
        for (const Weighing& w : weighings)
            sum += w.net();
        return sum / double(weighings.size());
    }

    void Day::addBelly(const BellyMeasure& b)
    {
        const auto at = std::upper_bound(bellies.begin(), bellies.end(), b.minute,
                                         [](int minute, const BellyMeasure& o) { return minute < o.minute; });
        bellies.insert(at, b);
    }

    std::optional<double> Day::belly() const
    {
        if (bellies.empty())
            return std::nullopt;
        double sum = 0;
        for (const BellyMeasure& b : bellies)
            sum += b.cm;
        return sum / double(bellies.size());
    }

    int weekday(Date date) { return int(std::chrono::weekday(date).iso_encoding()); }

    std::string isoDate(Date date)
    {
        const std::chrono::year_month_day d(date);
        return std::format("{:04}-{:02}-{:02}", int(d.year()), unsigned(d.month()), unsigned(d.day()));
    }

    std::optional<Date> parseDate(const std::string& text)
    {
        int y = 0, m = 0, d = 0, used = 0;
        if (std::sscanf(text.c_str(), "%4d-%2d-%2d%n", &y, &m, &d, &used) != 3 || used != int(text.size()) || m < 1 ||
            d < 1)
            return std::nullopt;
        const std::chrono::year_month_day ymd{std::chrono::year{y}, std::chrono::month(unsigned(m)),
                                              std::chrono::day(unsigned(d))};
        if (!ymd.ok())
            return std::nullopt;
        return Date(ymd);
    }

    std::string longDate(Date date)
    {
        static const char* dayNames[]{"Montag",  "Dienstag", "Mittwoch", "Donnerstag",
                                      "Freitag", "Samstag",  "Sonntag"};
        static const char* months[]{"Januar", "Februar", "März",      "April",   "Mai",      "Juni",
                                    "Juli",   "August",  "September", "Oktober", "November", "Dezember"};
        const std::chrono::year_month_day d(date);
        return std::format("{}, {}. {} {}", dayNames[weekday(date) - 1], unsigned(d.day()),
                           months[unsigned(d.month()) - 1], int(d.year()));
    }

    std::string number(double value, int decimals)
    {
        std::string s = std::format("{:.{}f}", std::abs(value), decimals);
        const bool zero = s.find_first_not_of("0.") == std::string::npos;
        size_t point = s.find('.');
        if (point != std::string::npos)
            s[point] = ',';
        else
            point = s.size();
        for (size_t p = point; p > 3; p -= 3)
            s.insert(p - 3, ".");
        return value < 0 && !zero ? "-" + s : s;
    }


    std::optional<UnitGuess> guessUnit(const std::string& name)
    {
        std::string clean = sortKey(name);
        for (char& c : clean)
            if (std::string_view(",.;:()/-+&").find(c) != std::string_view::npos)
                c = ' ';
        std::vector<std::string> words;
        std::istringstream in(clean);
        for (std::string w; in >> w;)
            words.push_back(w);
        const auto any = [&](const std::string& ending, bool whole)
        {
            return std::any_of(words.begin(), words.end(),
                               [&](const std::string& w) { return whole ? w == ending : w.ends_with(ending); });
        };
        // "Skyr Apfel" oder "Bananenchips" wiegt man, auch wenn Obst im Namen steht.
        for (const char* w : {"skyr",  "joghurt", "jogurt", "quark", "pudding", "musli", "flocken", "saft",
                              "schorle", "salat", "aufstrich", "chips", "mus", "mark", "milch", "drink",
                              "ol", "mehl", "brosel", "sauce", "suppe", "nudeln", "reis", "pulver", "granulat", "passierte",
                              "gehackte", "geschalte", "getrocknete", "eingelegte", "stuckige", "rostzwiebeln", "silberzwiebeln",
                              "fruhlingszwiebeln", "ringe"})
            if (any(w, std::string(w) == "ol"))
                return std::nullopt;

        // Im Deutschen steht das Wichtige hinten: Weizen-brötchen, Vollkorn-brot.
        struct Rule
        {
            const char* ending;
            const char* unit;
            double grams;
            bool whole = false;
        };
        static const Rule rules[]{
            {"brotchen", "Stück", 60},  {"semmel", "Stück", 60},     {"semmeln", "Stück", 60},
            {"weckle", "Stück", 60},    {"schrippe", "Stück", 60},   {"schrippen", "Stück", 60},
            {"laugenstange", "Stück", 85}, {"laugenstangen", "Stück", 85}, {"brezel", "Stück", 85},
            {"brezeln", "Stück", 85},   {"breze", "Stück", 85},      {"croissant", "Stück", 60},
            {"croissants", "Stück", 60}, {"bagel", "Stück", 85},     {"bagels", "Stück", 85},
            {"wrap", "Stück", 60},      {"wraps", "Stück", 60},      {"tortilla", "Stück", 60},
            {"tortillas", "Stück", 60}, {"riegel", "Stück", 40},     {"ei", "Stück", 55, true},
            {"eier", "Stück", 55, true}, {"freilandeier", "Stück", 55}, {"bioeier", "Stück", 55},
            {"apfel", "Stück", 170},    {"banane", "Stück", 120},    {"bananen", "Stück", 120},
            {"birne", "Stück", 170},    {"birnen", "Stück", 170},    {"orange", "Stück", 180},
            {"orangen", "Stück", 180},  {"mandarine", "Stück", 70},  {"mandarinen", "Stück", 70},
            {"kiwi", "Stück", 75},      {"kiwis", "Stück", 75},      {"reiswaffel", "Stück", 8},
            {"reiswaffeln", "Stück", 8}, {"knackebrot", "Scheibe", 10}, {"toast", "Scheibe", 25},
            {"toastbrot", "Scheibe", 25}, {"brot", "Scheibe", 50},
            {"maultasche", "Stück", 60}, {"maultaschen", "Stück", 60},
            {"zwiebel", "Stück", 80},   {"zwiebeln", "Stück", 80},   {"knoblauch", "Zehe", 3},
            {"knoblauchzehe", "Zehe", 3}, {"knoblauchzehen", "Zehe", 3}, {"zitrone", "Stück", 100},
            {"zitronen", "Stück", 100}, {"limette", "Stück", 60},    {"limetten", "Stück", 60},
            {"paprika", "Stück", 150, true}, {"tomate", "Stück", 80}, {"tomaten", "Stück", 80},
            {"karotte", "Stück", 80},   {"karotten", "Stück", 80},   {"mohre", "Stück", 80},
            {"mohren", "Stück", 80},    {"avocado", "Stück", 150},   {"avocados", "Stück", 150},
            {"zucchini", "Stück", 200}, {"gurke", "Stück", 400},     {"gurken", "Stück", 400},
        };
        for (const Rule& r : rules)
            if (any(r.ending, r.whole))
                return UnitGuess{r.unit, r.grams};
        return std::nullopt;
    }

    std::string unitName(const std::string& unit, double count)
    {
        static const std::pair<const char*, const char*> plurals[]{{"Scheibe", "Scheiben"},
                                                                   {"Portion", "Portionen"},
                                                                   {"Dose", "Dosen"},
                                                                   {"Zehe", "Zehen"},
                                                                   {"Glas", "Gläser"},
                                                                   {"Schüssel", "Schüsseln"}};
        if (count > 1)
            for (const auto& [one, many] : plurals)
                if (unit == one)
                    return many;
        return unit;
    }

    std::string Entry::title() const
    {
        return portions == 1 ? name : number(portions, portions == std::round(portions) ? 0 : 2) + " × " + name;
    }

    void Entry::sum()
    {
        n = {};
        for (const EntryPart& p : parts)
        {
            n.kcal += p.kcal100 * p.grams / 100;
            n.protein += p.protein100 * p.grams / 100;
        }
    }

    std::string piecesText(const Food& food, double count)
    {
        const bool whole = std::abs(count - std::round(count)) < 0.005;
        std::string n = number(count, whole ? 0 : 2);
        if (!whole && n.back() == '0')
            n.pop_back();
        return n + " " + unitName(food.portionName, count) + " " + food.name;
    }

    std::string foldText(const std::string& text) { return sortKey(text); }

    bool matchesSearch(const std::string& name, const std::string& query)
    {
        const std::string in = sortKey(name);
        std::istringstream words(sortKey(query));
        for (std::string word; words >> word;)
            if (in.find(word) == std::string::npos)
                return false;
        return true;
    }

    namespace
    {
        std::vector<std::string> splitNumbers(std::string s)
        {
            std::replace_if(s.begin(), s.end(), [](char c) { return c == ',' || c == ';' || c == '/'; }, ' ');
            std::istringstream in(s);
            std::vector<std::string> out;
            for (std::string n; in >> n;)
                out.push_back(n);
            return out;
        }

        bool anyStartsWith(const std::string& numbers, const std::string& start)
        {
            const auto all = splitNumbers(numbers);
            return std::any_of(all.begin(), all.end(), [&](const std::string& n) { return n.starts_with(start); });
        }

        // Bis zur Trennung gab es ein gemeinsames Feld. 4 bis 5 Ziffern sind PLU, der Rest Artikelnummern.
        void sortOldNumbers(Food& food, const std::string& numbers)
        {
            for (const std::string& n : splitNumbers(numbers))
            {
                std::string& field = n.size() == 4 || n.size() == 5 ? food.plu : food.article;
                field += (field.empty() ? "" : " ") + n;
            }
        }
    }

    bool matchesFood(const Food& food, const std::string& query)
    {
        std::istringstream words(sortKey(query));
        bool onlyPlu = false;
        for (std::string word; words >> word;)
        {
            if (word == "plu" || word == "plu:")
            {
                onlyPlu = true;
                continue;
            }
            if (matchesSearch(food.name, word))
                continue;
            if (word.find_first_not_of("0123456789") != std::string::npos)
                return false;
            if (!anyStartsWith(food.plu, word) &&
                (onlyPlu || (!anyStartsWith(food.article, word) && !food.barcode.starts_with(word))))
                return false;
        }
        return true;
    }

    Nutrition nutritionOf(const RecipeData& recipe, const std::vector<Food>& foods, std::vector<std::string>* missing)
    {
        Nutrition sum;
        for (const RecipePart& p : recipe.parts)
        {
            if (!p.food)
                continue;
            const auto it = std::find_if(foods.begin(), foods.end(), [&](const Food& f) { return f.name == p.name; });
            if (it != foods.end())
                sum += it->forGrams(p.grams);
            else if (missing)
                missing->push_back(p.name);
        }
        return sum;
    }

    std::string amountText(const Food& food, double grams)
    {
        const double count = grams / food.portion;
        const bool countable = food.portionName != "Portion" && std::abs(count * 4 - std::round(count * 4)) < 0.02;
        if (!countable || count < 0.2)
            return number(grams) + " g";
        const double whole = std::round(count);
        return number(count, std::abs(count - whole) < 0.01 ? 0 : std::abs(count * 2 - std::round(count * 2)) < 0.02 ? 1 : 2) +
               " " + unitName(food.portionName, count);
    }

    void RecipeData::removeStep(int index)
    {
        if (index < 0 || size_t(index) >= steps.size())
            return;
        const int next = steps[size_t(index)].into;
        const auto fix = [&](int& into)
        {
            if (into == index)
                into = next;
            if (into > index)
                --into;
        };
        steps.erase(steps.begin() + index);
        for (RecipeStep& s : steps)
            fix(s.into);
        for (RecipePart& p : parts)
        {
            fix(p.into);
            fix(p.also);
            if (p.also == p.into)
                p.also = -1;
        }
    }

    int Workout::count() const { return std::popcount(unsigned(mask)); }

    std::string sideText(const Exercise& e)
    {
        std::string text = e.oneSided ? "einseitig" : "beidseitig";
        if (!e.how.empty())
            text += ", " + e.how;
        if (e.oneSided)
            text += std::format(" · {} Sätze je Seite, zusammen {} Durchgänge", e.sets, 2 * e.sets);
        return text;
    }

    bool timed(const Exercise& e)
    {
        return e.reps.find("Sek") != std::string::npos || e.reps.find("Min") != std::string::npos;
    }

    int setSeconds(const Exercise& e)
    {
        int most = 0; // größte Zahl, bei "8–12" also 12
        for (size_t i = 0; i < e.reps.size();)
        {
            int n = 0;
            const size_t from = i;
            while (i < e.reps.size() && e.reps[i] >= '0' && e.reps[i] <= '9')
                n = std::min(n * 10 + (e.reps[i++] - '0'), 10000);
            most = std::max(most, n);
            if (i == from)
                ++i;
        }
        if (most == 0)
            return 40;
        if (timed(e))
            return std::clamp(e.reps.find("Sek") != std::string::npos ? most : most * 60, 5, 3600);
        double each = 0; // eine Wiederholung nach dem Ablauf, sonst 4 Sekunden
        for (const ExerciseStep& s : e.steps)
            each += s.seconds;
        return std::clamp(int(std::lround(most * (each > 0 ? std::clamp(each, 2.0, 10.0) : 4.0))), 5, 3600);
    }

    int SessionRun::openSet(const Exercise& e, const Sets& sets) const
    {
        const auto it = sets.find(e.name);
        for (int s = 0; s < e.sets; ++s)
            if ((it == sets.end() || !(it->second.mask & 1 << s)) && !skipped.contains({e.name, s}))
                return s;
        return -1;
    }

    int SessionRun::openCount(const Exercise& e, const Sets& sets) const
    {
        const auto it = sets.find(e.name);
        int n = 0;
        for (int s = 0; s < e.sets; ++s)
            n += (it == sets.end() || !(it->second.mask & 1 << s)) && !skipped.contains({e.name, s});
        return n;
    }

    std::optional<size_t> SessionRun::next(const std::vector<Exercise>& list, const Sets& sets, size_t from) const
    {
        for (size_t k = 0; k < list.size(); ++k)
            if (const size_t i = (from + k) % list.size(); openSet(list[i], sets) >= 0)
                return i;
        return std::nullopt;
    }

    void SessionRun::start(const std::vector<Exercise>& list, const Sets& sets, long long now)
    {
        *this = {};
        at = next(list, sets, 0).value_or(0);
        until = now + kReady;
    }

    bool SessionRun::advance(const std::vector<Exercise>& list, Sets& sets, int pause, long long now)
    {
        bool marked = false;
        while (!finished && now >= until)
            marked |= complete(list, sets, pause, until);
        return marked;
    }

    bool SessionRun::complete(const std::vector<Exercise>& list, Sets& sets, int pause, long long now)
    {
        const auto open = next(list, sets, at);
        if (!open)
        {
            finished = now;
            return false;
        }
        if (*open != at) // Übung ist inzwischen fertig oder gelöscht
        {
            at = *open;
            right = false;
        }
        const Exercise& e = list[at];
        if (phase != Phase::Work)
        {
            phase = Phase::Work;
            until = now + setSeconds(e);
            return false;
        }
        if (e.oneSided && !right)
        {
            right = true;
            phase = Phase::Ready;
            until = now + kSwitch;
            return false;
        }
        const int set = openSet(e, sets);
        Workout& w = sets[e.name];
        w.mask |= 1 << set;
        w.kg = e.kg;
        w.at[set] = now;
        w.reps.erase(set);
        done.insert({e.name, set});
        history.push_back({e.name, set});
        right = false;
        phase = Phase::Pause;
        until = now + std::max(0, pause);
        if (const auto following = next(list, sets, at))
            at = *following;
        else
            finished = now;
        return true;
    }

    void SessionRun::choose(size_t exercise, long long now)
    {
        if (exercise == at)
            return;
        at = exercise;
        right = false;
        if (phase != Phase::Pause)
        {
            phase = Phase::Ready;
            until = now + kReady;
        }
    }

    void SessionRun::skip(const std::vector<Exercise>& list, const Sets& sets, long long now)
    {
        const auto open = next(list, sets, at);
        if (!open)
            return;
        const Key key{list[*open].name, openSet(list[*open], sets)};
        skipped.insert(key);
        history.push_back(key);
        right = false;
        if (const auto following = next(list, sets, *open))
            at = *following;
        else
            finished = now;
        if (phase != Phase::Pause)
        {
            phase = Phase::Ready;
            until = now + kReady;
        }
    }

    void SessionRun::back(const std::vector<Exercise>& list, Sets& sets, long long now)
    {
        if (right)
            right = false;
        else if (!history.empty())
        {
            const Key key = history.back();
            history.pop_back();
            remove(key, sets);
            skipped.erase(key);
            for (size_t i = 0; i < list.size(); ++i)
                if (list[i].name == key.first)
                    at = i;
        }
        finished = 0;
        phase = Phase::Ready;
        until = now + kReady;
    }

    void SessionRun::remove(const Key& key, Sets& sets)
    {
        if (const auto it = sets.find(key.first); it != sets.end())
        {
            it->second.mask &= ~(1 << key.second);
            it->second.at.erase(key.second);
            it->second.reps.erase(key.second);
        }
        done.erase(key);
        skipped.insert(key);
    }

    std::vector<std::pair<long long, long long>> SessionRun::plan(const std::vector<Exercise>& list, const Sets& sets, int pause,
                                                                  long long now) const
    {
        std::vector<std::pair<long long, long long>> result(list.size());
        const auto first = next(list, sets, at);
        long long t = std::max(now, until);
        for (size_t k = 0; first && k < list.size(); ++k)
        {
            const size_t i = (*first + k) % list.size();
            const Exercise& e = list[i];
            const long long n = openCount(e, sets), side = setSeconds(e), whole = e.oneSided ? 2 * side + kSwitch : side;
            if (n == 0)
                continue;
            long long from = t, to = t + n * whole + (n - 1) * pause;
            if (i == at && phase != Phase::Pause) // läuft schon
            {
                from = now;
                to = t + (n - 1) * (whole + pause);
                if (phase == Phase::Ready)
                    to += right ? side : whole;
                else if (e.oneSided && !right)
                    to += kSwitch + side;
            }
            result[i] = {from, to};
            t = to + pause;
        }
        return result;
    }

    std::string sideName(const Exercise& e, bool right)
    {
        const std::string text = e.reps + " " + e.how;
        if (text.find("Bein") != std::string::npos)
            return right ? "Rechtes Bein" : "Linkes Bein";
        if (text.find("Arm") != std::string::npos)
            return right ? "Rechter Arm" : "Linker Arm";
        return right ? "Rechte Seite" : "Linke Seite";
    }

    const std::vector<Exercise>& exercises()
    {
        static const std::vector<Exercise> list{
            {"Bulgarische Kniebeuge",
             3,
             "8–12 pro Bein",
             {"Hinterer Fuß liegt auf dem Stuhl", "Knie zeigt in Richtung Fußspitze",
              "Über die vordere Ferse hochdrücken"}, "", 0, "Bulgarische Kniebeuge",
             {{"Hinteren Fuß auf den Stuhl legen, vorderen Fuß fest auf den Boden", 0}, {"Langsam runter, bis der vordere Oberschenkel fast waagerecht ist", 2}, {"Kurz halten", 1}, {"Über die vordere Ferse hochdrücken", 1}, {"Nach allen Wiederholungen das Bein wechseln", 0}}, true, "ein Bein nach dem anderen"},
            {"Liegestütze",
             3,
             "8–15",
             {"Körper bleibt eine gerade Linie", "Ellbogen schräg nach hinten", "Zu schwer? Hände erhöht abstützen"}, "", 0, "Liegestütze",
             {{"Hände etwas breiter als die Schultern aufsetzen, Körper anspannen", 0}, {"Langsam runter, bis die Brust fast den Boden berührt", 2}, {"Kurz halten", 1}, {"Hochdrücken, bis die Arme fast gestreckt sind", 1}}, false, "beide Hände gleichzeitig"},
            {"Rudern mit Rucksack",
             3,
             "10–15",
             {"Rücken gerade, Knie leicht gebeugt", "Rucksack zum Bauch ziehen", "Langsam wieder ablassen"},
             "Rucksack: anfangs 8–10 kg", 8, "Rudern mit Rucksack",
             {{"Mit geradem Rücken vorbeugen, Rucksack mit gestreckten Armen halten", 0}, {"Rucksack zum Bauch ziehen, Schulterblätter zusammen", 1}, {"Kurz halten", 1}, {"Langsam wieder ablassen", 2}}, false, "beide Hände gleichzeitig"},
            {"Rumänisches Kreuzheben",
             3,
             "10–15",
             {"Po weit nach hinten schieben", "Rücken bleibt gerade", "Rucksack nah an den Beinen führen"},
             "Rucksack: anfangs 10–15 kg", 10, "Rumänisches Kreuzheben",
             {{"Aufrecht stehen, Rucksack vor den Oberschenkeln halten", 0}, {"Po nach hinten schieben und den Rucksack bis unter die Knie senken", 2}, {"Kurz halten, Dehnung hinten im Bein spüren", 1}, {"Hüfte nach vorn bringen und aufrichten", 1}}, false, "beide Hände am Rucksack, beide Beine am Boden"},
            {"Pike-Liegestütze",
             2,
             "6–12",
             {"Hüfte bleibt hoch", "Kopf senkt sich Richtung Boden", "Kontrolliert ablassen, nicht fallen"}, "", 0, "Pike-Liegestütze",
             {{"Hände und Füße am Boden, Hüfte weit nach oben", 0}, {"Kopf langsam zwischen die Hände senken", 2}, {"Kurz halten", 1}, {"Wieder hochdrücken", 1}}, false, "beide Hände gleichzeitig"},
            {"Plank",
             3,
             "30–60 Sek.",
             {"Ellbogen unter den Schultern", "Bauch und Po fest anspannen", "Ruhig weiteratmen"}, "", 0, "Plank",
             {{"Auf die Unterarme und Zehenspitzen gehen", 0}, {"Bauch und Po anspannen, Körper gerade halten", 30}, {"Kontrolliert ablegen", 0}}, false, "beide Unterarme gleichzeitig"},
        };
        return list;
    }

    // ---------------------------------------------------------------- Speicher

    Store::Store(std::string folder, Date today) : m_path(std::move(folder))
    {
        m_files = (std::filesystem::path(m_path) / versionName(dataVersion())).string();
        settings.targetChanged = today;
        // Zum Anfangen, alles änderbar
        m_sports = {{"Hockey", 60}, {"Krafttraining", 45}, {"Schwimmen", 40}, {"Völkerball", 60}};
        m_recipes = starterRecipes();
        m_exercises = exercises();
        m_sessions = {{"Ganzkörper"}};
        for (const Exercise& e : m_exercises)
            m_sessions[0].exercises.push_back(e.name);
        giveIds();
    }

    std::optional<Nutrition> Store::mensaValue(const std::string& dish) const
    {
        const auto it = m_mensa.find(dish);
        return it == m_mensa.end() ? std::nullopt : std::optional(it->second);
    }

    namespace
    {
        std::filesystem::path menuPath(const std::string& folder, std::string week)
        {
            std::replace(week.begin(), week.end(), '/', '-');
            return std::filesystem::path(folder) / "mensa" / (week + ".json");
        }
    }

    void Store::saveMenu(const std::string& week, const std::string& text) const
    {
        const auto path = menuPath(m_path, week);
        std::error_code ec;
        std::filesystem::create_directories(path.parent_path(), ec);
        std::ofstream(path) << text; // nur ein Zwischenspeicher, Fehler schaden nicht
    }

    namespace
    {
        bool writeFile(const std::filesystem::path& path, const std::string& text); // weiter unten
    }

    static std::filesystem::path lidlPath(const std::string& folder, const char* file = "schweiz.json")
    {
        return std::filesystem::path(folder) / "lidl" / file;
    }

    void Store::saveLidlIndex(const std::string& text) const
    {
        const auto path = lidlPath(m_path);
        std::error_code ec;
        std::filesystem::create_directories(path.parent_path(), ec);
        std::ofstream(path) << text; // nur ein Zwischenspeicher, Fehler schaden nicht
    }

    std::string Store::loadLidlIndex() const
    {
        std::ifstream file(lidlPath(m_path));
        return {std::istreambuf_iterator<char>(file), std::istreambuf_iterator<char>()};
    }

    void Store::saveGermanIndex(const std::string& text) const
    {
        const auto path = lidlPath(m_path, "deutschland.json");
        std::error_code ec;
        std::filesystem::create_directories(path.parent_path(), ec);
        if (!writeFile(path, text))
            logLine("Das deutsche Lidl-Verzeichnis konnte nicht gespeichert werden");
    }

    std::string Store::loadGermanIndex() const
    {
        std::ifstream file(lidlPath(m_path, "deutschland.json"));
        return {std::istreambuf_iterator<char>(file), std::istreambuf_iterator<char>()};
    }

    void Store::saveOriginal(const std::string& file, const std::string& bytes) const
    {
        const auto path = std::filesystem::path(m_path) / "naehrwerte" / file;
        std::error_code ec;
        std::filesystem::create_directories(path.parent_path(), ec);
        if (!writeFile(path, bytes))
            logLine("Die Nährwerttabelle konnte nicht gespeichert werden: " + file);
    }

    std::string Store::originalPath(const std::string& start) const
    {
        std::error_code ec;
        std::string best;
        for (const auto& entry : std::filesystem::directory_iterator(std::filesystem::path(m_path) / "naehrwerte", ec))
        {
            const std::string name = entry.path().filename().string();
            if (name.starts_with(start) && !name.ends_with(".neu") && entry.path().string() > best)
                best = entry.path().string(); // bei mehreren die neueste Version
        }
        return best;
    }

    int Store::lidlIndexAge() const
    {
        std::error_code ec;
        const auto time = std::filesystem::last_write_time(lidlPath(m_path), ec);
        if (ec)
            return -1;
        return int(std::chrono::duration_cast<std::chrono::hours>(std::filesystem::file_time_type::clock::now() - time).count() / 24);
    }

    std::string Store::loadMenu(const std::string& week) const
    {
        std::ifstream file(menuPath(m_path, week));
        return {std::istreambuf_iterator<char>(file), std::istreambuf_iterator<char>()};
    }

    namespace
    {
        using ordered = nlohmann::ordered_json; // Felder bleiben in lesbarer Reihenfolge

        // Erst daneben schreiben, dann ersetzen: So bleibt bei einem Absturz die alte Datei heil.
        bool writeFile(const std::filesystem::path& path, const std::string& text)
        {
            const std::string tmp = path.string() + ".neu";
            std::ofstream file(tmp, std::ios::trunc);
            file << text;
            file.close();
            if (!file)
                return false;
            std::error_code ec;
            std::filesystem::rename(tmp, path, ec);
            return !ec;
        }
    }

    bool Store::saveScan(ScanRecord& record, const std::vector<std::vector<unsigned char>>& images) const
    {
        namespace fs = std::filesystem;
        std::error_code ec;
        const fs::path root = fs::path(m_path) / "scans";
        if (record.folder.empty())
        {
            const std::time_t now = std::time(nullptr);
            const std::tm t = *std::localtime(&now);
            const std::string day =
                std::format("{:04}-{:02}-{:02}", t.tm_year + 1900, t.tm_mon + 1, t.tm_mday);
            record.time = std::format("{} {:02}:{:02}", day, t.tm_hour, t.tm_min);
            const std::string base = std::format("{}/{}_{:02}-{:02}-{:02}", record.kind, day, t.tm_hour, t.tm_min, t.tm_sec);
            fs::create_directories(root / record.kind, ec);
            std::string folder = base;
            for (int i = 2; !fs::create_directory(root / folder, ec); ++i) // zwei Scans in derselben Sekunde
            {
                if (ec || i > 100)
                    return false;
                folder = base + "-" + std::to_string(i);
            }
            record.folder = folder;
        }
        const fs::path folder = root / record.folder;
        bool ok = true;
        record.images.clear();
        for (size_t i = 0; i < images.size(); ++i)
        {
            const std::string name = std::format("bild-{}.jpg", i + 1);
            std::ofstream file(folder / name, std::ios::binary);
            file.write(reinterpret_cast<const char*>(images[i].data()), std::streamsize(images[i].size()));
            file.close();
            ok &= bool(file);
            record.images.push_back(name);
        }
        ordered lines = ordered::array();
        for (const ScanLine& l : record.lines)
        {
            ordered o{{"name", l.name}};
            if (l.price > 0)
                o["preis_euro"] = l.price;
            if (l.grams > 0)
                o["gramm"] = l.grams;
            if (!l.food.empty())
                o["zugeordnet"] = l.food;
            if (l.kcal > 0)
            {
                o["kcal"] = l.kcal;
                o["eiweiss_g"] = l.protein;
            }
            lines.push_back(o);
        }
        ordered o{{"art", record.kind}, {"gescannt", record.time}};
        if (!record.barcode.empty())
            o["barcode"] = record.barcode;
        if (!record.result.empty())
            o["ergebnis"] = record.result;
        if (record.total > 0)
            o["summe_euro"] = record.total;
        o["zeilen"] = lines;
        o["bilder"] = record.images;
        return writeFile(folder / "scan.json", o.dump(2, ' ', false, ordered::error_handler_t::replace) + "\n") && ok;
    }

    std::vector<ScanRecord> Store::scans() const
    {
        namespace fs = std::filesystem;
        std::error_code ec;
        std::vector<ScanRecord> out;
        const fs::path root = fs::path(m_path) / "scans";
        for (const auto& kind : fs::directory_iterator(root, ec))
        {
            std::error_code inner;
            for (const auto& entry : fs::directory_iterator(kind.path(), inner))
                try
                {
                    std::ifstream file(entry.path() / "scan.json");
                    if (!file)
                        continue;
                    const json o = json::parse(file);
                    ScanRecord r{o.at("art"), kind.path().filename().string() + "/" + entry.path().filename().string(),
                                 o.value("gescannt", ""), o.value("summe_euro", 0.0), o.value("barcode", "")};
                    for (const json& l : o.at("zeilen"))
                        r.lines.push_back({l.at("name"), l.value("preis_euro", 0.0), l.value("gramm", 0.0),
                                           l.value("zugeordnet", ""), l.value("kcal", 0.0), l.value("eiweiss_g", 0.0)});
                    r.images = o.value("bilder", r.images);
                    r.result = o.value("ergebnis", "");
                    out.push_back(std::move(r));
                }
                catch (const std::exception&)
                {
                    // Von Hand kaputt bearbeitet: der Ordner bleibt, er wird nur nicht angezeigt.
                }
        }
        std::sort(out.begin(), out.end(), [](const ScanRecord& a, const ScanRecord& b)
                  { return a.folder.substr(a.folder.find('/')) > b.folder.substr(b.folder.find('/')); });
        return out;
    }

    void Store::removeScan(const ScanRecord& record) const
    {
        namespace fs = std::filesystem;
        const fs::path folder(record.folder);
        // Nur genau "art/ordner" unterhalb von scans, nie etwas anderes
        if (std::distance(folder.begin(), folder.end()) != 2 || folder.is_absolute() ||
            record.folder.find("..") != std::string::npos)
            return;
        std::error_code ec;
        fs::remove_all(fs::path(m_path) / "scans" / folder, ec);
    }

    namespace
    {
        void addTo(std::vector<std::string>& list, const std::string& uuid)
        {
            if (!uuid.empty() && std::find(list.begin(), list.end(), uuid) == list.end())
                list.push_back(uuid);
        }

        // to übernimmt die UUIDs von from
        void absorb(Ids& to, const Ids& from)
        {
            if (to.uuid == from.uuid)
                return;
            addTo(to.former, from.uuid);
            for (const std::string& u : from.former)
                addTo(to.former, u);
            std::erase(to.maybe, from.uuid);
        }

        // Was unter dem alten oder dem neuen Namen schon da ist, gibt seine UUID weiter. Sonst ist der Eintrag neu.
        template <class T>
        Ids idsFor(const std::vector<T>& list, const std::string& oldName, const std::string& newName)
        {
            Ids ids;
            for (const std::string& name : {oldName, newName})
                for (const T& x : list)
                    if (!name.empty() && x.name == name)
                    {
                        if (ids.uuid.empty())
                            ids = x.ids;
                        else
                            absorb(ids, x.ids);
                    }
            if (ids.uuid.empty())
                ids.uuid = newUuid();
            return ids;
        }

        template <class T>
        std::string uuidOf(const std::vector<T>& list, const std::string& name)
        {
            const auto it = std::find_if(list.begin(), list.end(), [&](const T& x) { return x.name == name; });
            return it == list.end() ? "" : it->ids.uuid;
        }
    }

    void Store::setRecipe(const std::string& oldName, const RecipeData& changed)
    {
        RecipeData recipe = changed;
        recipe.ids = idsFor(m_recipes, oldName, recipe.name);
        std::erase_if(m_recipes, [&](const RecipeData& r) { return r.name == oldName || r.name == recipe.name; });
        m_recipes.push_back(recipe);
        std::sort(m_recipes.begin(), m_recipes.end(),
                  [](const RecipeData& a, const RecipeData& b) { return sortKey(a.name) < sortKey(b.name); });
    }

    void Store::removeRecipe(const std::string& name)
    {
        std::erase_if(m_recipes, [&](const RecipeData& r) { return r.name == name; });
    }

    void Store::setExercise(const std::string& oldName, const Exercise& changed)
    {
        Exercise exercise = changed;
        exercise.ids = idsFor(m_exercises, oldName, exercise.name);
        const auto it = std::find_if(m_exercises.begin(), m_exercises.end(),
                                     [&](const Exercise& e) { return e.name == oldName; });
        if (it == m_exercises.end())
            m_exercises.push_back(exercise);
        else
            *it = exercise;
        bool first = true; // unter dem neuen Namen gab es schon eine: nur eine bleibt
        std::erase_if(m_exercises, [&](const Exercise& e) { return e.name == exercise.name && !std::exchange(first, false); });
        if (oldName.empty() || oldName == exercise.name)
            return;
        for (auto& [date, d] : m_days)
            if (auto old = d.setsDone.extract(oldName))
            {
                Workout& w = d.setsDone[exercise.name];
                w.kg = w.mask == 0 ? old.mapped().kg : w.kg;
                w.mask |= old.mapped().mask;
                w.at.merge(old.mapped().at);
                w.reps.merge(old.mapped().reps);
            }
        for (Session& s : m_sessions)
        {
            std::replace(s.exercises.begin(), s.exercises.end(), oldName, exercise.name);
            bool once = true;
            std::erase_if(s.exercises, [&](const std::string& name) { return name == exercise.name && !std::exchange(once, false); });
        }
    }

    void Store::removeExercise(const std::string& name)
    {
        std::erase_if(m_exercises, [&](const Exercise& e) { return e.name == name; });
        for (Session& s : m_sessions)
            std::erase(s.exercises, name);
    }

    void Store::setSession(const std::string& oldName, const Session& changed)
    {
        Session session = changed;
        session.ids = idsFor(m_sessions, oldName, session.name);
        const auto it = std::find_if(m_sessions.begin(), m_sessions.end(),
                                     [&](const Session& s) { return s.name == oldName; });
        if (it == m_sessions.end())
            m_sessions.push_back(session);
        else
            *it = session;
        bool first = true;
        std::erase_if(m_sessions, [&](const Session& s) { return s.name == session.name && !std::exchange(first, false); });
        if (oldName.empty() || oldName == session.name)
            return;
        for (auto& [date, d] : m_days)
            for (SportEntry& e : d.sports)
                if (e.session == oldName)
                    e.session = session.name;
    }

    void Store::removeSession(const std::string& name)
    {
        std::erase_if(m_sessions, [&](const Session& s) { return s.name == name; });
    }

    void Store::moveExerciseUp(size_t index)
    {
        if (index > 0 && index < m_exercises.size())
            std::swap(m_exercises[index - 1], m_exercises[index]);
    }

    void Store::setSport(const std::string& oldName, const Sport& changed)
    {
        Sport sport = changed;
        sport.ids = idsFor(m_sports, oldName, sport.name);
        std::erase_if(m_sports, [&](const Sport& s) { return s.name == oldName || s.name == sport.name; });
        m_sports.push_back(sport);
        std::sort(m_sports.begin(), m_sports.end(),
                  [](const Sport& a, const Sport& b) { return sortKey(a.name) < sortKey(b.name); });
        if (oldName.empty() || oldName == sport.name)
            return;
        for (auto& [date, d] : m_days)
            for (SportEntry& e : d.sports)
                if (e.name == oldName)
                    e.name = sport.name;
    }

    void Store::removeSport(const std::string& name)
    {
        std::erase_if(m_sports, [&](const Sport& s) { return s.name == name; });
    }

    long long TrainingClock::breakSeconds(long long now) const
    {
        return breaks + (breakSince ? std::max(0LL, (end ? end : now) - breakSince) : 0);
    }

    long long TrainingClock::seconds(long long now) const
    {
        return std::max(0LL, (end ? end : now) - start - breakSeconds(now));
    }

    void TrainingClock::pause(long long now)
    {
        if (!breakSince && !end)
            breakSince = now;
    }

    void TrainingClock::resume(long long now)
    {
        breaks = breakSeconds(now);
        breakSince = 0;
    }

    void TrainingClock::finish(long long now)
    {
        resume(now);
        end = now;
    }

    void TrainingClock::setStart(int minute, long long now)
    {
        const long long latest = end ? end : now;
        const Date date = fromStamp(latest).first;
        start = stampOf(date, minute);
        if (start > latest)
            start = stampOf(date - days(1), minute);
    }

    void TrainingClock::setEnd(int minute, long long now)
    {
        const Date date = fromStamp(start).first;
        end = stampOf(date, minute);
        if (end < start - start % 60)
            end = stampOf(date + days(1), minute);
        end = std::max(start, std::min(end, now));
    }

    std::string clockText(long long seconds)
    {
        return seconds >= 3600 ? std::format("{}:{:02}:{:02}", seconds / 3600, seconds / 60 % 60, seconds % 60)
                               : std::format("{}:{:02}", seconds / 60, seconds % 60);
    }

    std::string effortText(int effort)
    {
        static constexpr const char* words[]{"sehr leicht", "sehr leicht", "leicht", "leicht", "mittel",
                                             "mittel", "schwer", "schwer", "sehr schwer", "alles gegeben"};
        return effort < 1 || effort > 10 ? "" : std::format("{} von 10, {}", effort, words[effort - 1]);
    }

    void Day::addSport(const SportEntry& s)
    {
        sports.insert(std::upper_bound(sports.begin(), sports.end(), s,
                                       [](const SportEntry& a, const SportEntry& b) { return a.start < b.start; }),
                      s);
    }

    const Day& Store::day(Date date) const
    {
        static const Day empty;
        const auto it = m_days.find(date);
        return it == m_days.end() ? empty : it->second;
    }

    // Daten aus früheren Versionen an ihren heutigen Platz bringen. Vorhandenes wird nie überschrieben.
    void Store::moveOldFiles() const
    {
        namespace fs = std::filesystem;
        const fs::path folder(m_path);
        const auto move = [](const fs::path& from, const fs::path& to)
        {
            std::error_code ec;
            if (fs::exists(to, ec) || !fs::is_regular_file(from, ec))
                return;
            fs::create_directories(to.parent_path(), ec);
            fs::rename(from, to, ec);
            if (ec)
                logLine("Verschieben fehlgeschlagen: " + from.string() + ", " + ec.message());
        };
        move(folder / "rezepte.json", folder / "mahlzeiten.json");
        move(folder / "lidl" / "artikel.json", folder / "lidl" / "schweiz.json");
        std::error_code ec;
        std::vector<fs::path> pictures; // erst sammeln, denn das Verschieben ändert den Ordner
        for (const auto& entry : fs::directory_iterator(folder / "bilder", ec))
            if (entry.path().extension() == ".jpg")
                pictures.push_back(entry.path());
        for (const fs::path& p : pictures)
            move(p, folder / "bilder" / "lebensmittel" / p.filename());
    }

    std::vector<Food> Store::foods() const
    {
        std::vector<Food> all = m_ownFoods;
        std::sort(all.begin(), all.end(),
                  [](const Food& a, const Food& b) { return sortKey(a.name) < sortKey(b.name); });
        return all;
    }

    void Store::removeFood(const std::string& name)
    {
        std::erase_if(m_ownFoods, [&](const Food& f) { return f.name == name; });
    }

    void Store::assignReceipt(const std::string& receiptName, const std::string& food)
    {
        m_receiptNames[receiptKey(receiptName)] = food;
    }

    std::optional<std::string> Store::receiptFood(const std::string& receiptName) const
    {
        const std::string key = receiptKey(receiptName);
        auto it = m_receiptNames.find(key);
        if (it == m_receiptNames.end())
            it = std::find_if(m_receiptNames.begin(), m_receiptNames.end(),
                              [&](const auto& entry) { return similarKeys(entry.first, key); });
        if (it == m_receiptNames.end())
            return std::nullopt;
        if (it->second.empty())
            return "";
        const auto all = foods(); // inzwischen gelöscht: wieder als unbekannt behandeln
        if (std::none_of(all.begin(), all.end(), [&](const Food& f) { return f.name == it->second; }))
            return std::nullopt;
        return it->second;
    }

    void Store::forgetReceipt(const std::string& receiptName)
    {
        const std::string key = receiptKey(receiptName);
        std::erase_if(m_receiptNames, [&](const auto& entry) { return similarKeys(entry.first, key); });
    }

    void Store::renameFood(const std::string& from, const std::string& to)
    {
        if (from == to)
            return;
        const auto it = std::find_if(m_ownFoods.begin(), m_ownFoods.end(), [&](const Food& f) { return f.name == from; });
        if (it != m_ownFoods.end())
        {
            Food food = *it;
            food.ids = idsFor(m_ownFoods, from, to);
            food.name = to;
            std::erase_if(m_ownFoods, [&](const Food& f) { return f.name == from || f.name == to; });
            m_ownFoods.push_back(std::move(food));
        }
        for (RecipeData& r : m_recipes)
            for (RecipePart& p : r.parts)
                if (p.food && p.name == from)
                    p.name = to;
        for (auto& [day, d] : m_days)
            for (Entry& e : d.entries)
                for (EntryPart& p : e.parts)
                    if (p.food == from)
                        p.food = to;
        for (auto& [key, food] : m_receiptNames)
            if (food == from)
                food = to;
    }

    std::string Store::imagePath(const std::string& name) const
    {
        const std::filesystem::path file(name);
        if (name.empty() || file.filename() != file || name[0] == '.') // nichts außerhalb des Bilderordners
            return {};
        return (std::filesystem::path(m_path) / "bilder" / "lebensmittel" / file).string();
    }

    // "Skyr Natur 3,5 %" -> "skyr-natur-3-5"
    static std::string fileName(const std::string& food)
    {
        std::string text = food;
        for (const auto& [from, to] : {std::pair{"ä", "ae"}, {"ö", "oe"}, {"ü", "ue"}, {"Ä", "ae"}, {"Ö", "oe"}, {"Ü", "ue"}, {"ß", "ss"}})
            for (size_t at; (at = text.find(from)) != std::string::npos;)
                text.replace(at, std::strlen(from), to);
        std::string out;
        for (const char c : foldText(text))
            if (std::isalnum(static_cast<unsigned char>(c)) && static_cast<unsigned char>(c) < 128)
                out += c;
            else if (!out.empty() && out.back() != '-')
                out += '-';
        out = out.substr(0, 60);
        while (!out.empty() && out.back() == '-')
            out.pop_back();
        return out.empty() ? "lebensmittel" : out;
    }

    std::string Store::freeImageName(const std::string& food, const std::string& current) const
    {
        const std::string base = fileName(food);
        std::error_code ec;
        for (int i = 1;; ++i) // gleicher Name bei zwei Lebensmitteln: "skyr-2.jpg"
        {
            const std::string name = base + (i > 1 ? "-" + std::to_string(i) : "") + ".jpg";
            if (name == current || !std::filesystem::exists(imagePath(name), ec))
                return name;
        }
    }

    std::string Store::saveImage(const std::vector<unsigned char>& bytes, const std::string& food, const std::string& previous)
    {
        const std::string name = freeImageName(food, previous);
        const std::string path = imagePath(name);
        std::error_code ec;
        std::filesystem::create_directories(std::filesystem::path(path).parent_path(), ec);
        std::ofstream file(path, std::ios::binary);
        file.write(reinterpret_cast<const char*>(bytes.data()), std::streamsize(bytes.size()));
        file.close();
        ++m_imageVersion;
        return file ? name : std::string();
    }

    bool Store::nameImages()
    {
        bool any = false;
        for (Food& f : m_ownFoods)
        {
            std::error_code ec;
            if (f.image.empty() || !std::filesystem::exists(imagePath(f.image), ec))
                continue;
            const std::string name = freeImageName(f.name, f.image);
            if (name == f.image)
                continue;
            std::filesystem::rename(imagePath(f.image), imagePath(name), ec);
            if (ec)
                continue;
            f.image = name;
            ++m_imageVersion;
            any = true;
        }
        return any;
    }

    std::vector<unsigned char> Store::loadImage(const std::string& name) const
    {
        std::ifstream file(imagePath(name), std::ios::binary);
        return {std::istreambuf_iterator<char>(file), std::istreambuf_iterator<char>()};
    }

    void Store::removeImage(const std::string& name)
    {
        ++m_imageVersion;
        const std::string path = imagePath(name);
        std::error_code ec;
        if (!path.empty())
            std::filesystem::remove(path, ec);
    }

    void Store::addFood(const Food& changed)
    {
        Food food = changed;
        food.ids = idsFor(m_ownFoods, "", food.name);
        removeFood(food.name);
        m_ownFoods.push_back(food);
        nameImages();
    }

    namespace
    {

        constexpr std::array kFiles{"gewicht.json",      "bauchumfang.json",  "essen.json",         "training.json",
                                    "sport.json",        "sportarten.json",
                                    "uebungen.json",     "uebungsablauf.json", "sessions.json",     "mahlzeiten.json",      "mensa.json",      "lebensmittel.json", "kassenzettel.json", "einstellungen.json"};

        // Nie eine beschädigte Datei überschreiben, sondern zur Seite legen. Leer, wenn das nicht geht.
        std::string setAside(const std::filesystem::path& file)
        {
            std::error_code ec;
            const std::string backup = std::format("{}.defekt-{}", file.string(), std::time(nullptr));
            logLine("Datei beschädigt: " + file.string() + ", beiseitegelegt als " + backup);
            std::filesystem::rename(file, backup, ec);
            return ec ? "" : backup;
        }

        constexpr std::array<const char*, 3> kClothesKeys{"hose", "tshirt", "hoodie"}; // Reihenfolge wie kClothes

        Date dateOf(const json& o)
        {
            const auto date = parseDate(o.at("datum").get<std::string>());
            if (!date)
                throw std::runtime_error("Datum");
            return *date;
        }

        // Tag und Uhrzeit, -1 wenn nur der Tag bekannt ist. Früher standen "datum" und "uhrzeit" als Text in der Datei.
        std::pair<Date, int> momentOf(const json& o)
        {
            if (o.contains("zeitstempel"))
                return fromStamp(o["zeitstempel"].get<long long>());
            const std::string text = o.value("uhrzeit", "");
            const auto minute = parseTime(text.c_str());
            if (!minute && !text.empty())
                throw std::runtime_error("Uhrzeit");
            return {dateOf(o), minute.value_or(-1)};
        }
    }

    namespace
    {
        // Welche Datei welche Einträge enthält, und wie ein Verweis darauf in anderen Dateien heißt
        constexpr std::array<std::pair<const char*, const char*>, 5> kEntries{{{"lebensmittel.json", "lebensmittel"},
                                                                               {"mahlzeiten.json", "mahlzeit"},
                                                                               {"uebungen.json", "uebung"},
                                                                               {"sessions.json", "session"},
                                                                               {"sportarten.json", "sportart"}}};
        using Names = std::map<std::string, std::string>; // "uebung" + UUID -> heutiger Name

        // In Verweisen steht der Name nur zum Lesen, es gilt die UUID.
        void useNames(json& j, const Names& names)
        {
            if (j.is_object())
                for (const auto& [file, field] : kEntries)
                {
                    const auto id = j.find(std::string(field) + "_uuid");
                    if (id == j.end() || !id->is_string())
                        continue;
                    if (const auto it = names.find(field + id->get<std::string>()); it != names.end())
                        j[field] = it->second;
                }
            if (j.is_structured())
                for (json& x : j)
                    useNames(x, names);
        }

        Ids idsFrom(const json& o)
        {
            using List = std::vector<std::string>;
            return {o.value("uuid", ""), o.value("alte_uuids", List()), o.value("vielleicht_gleich", List())};
        }
    }

    std::string Store::load()
    {
        const std::string message = read();
        giveIds();
        return message;
    }

    void Store::giveIds()
    {
        const auto give = [](const char* kind, auto& list)
        {
            std::set<std::string> used;
            for (auto& x : list)
                for (int i = 1; x.ids.uuid.empty() || !used.insert(x.ids.uuid).second; ++i)
                    x.ids.uuid = uuidFor(entryKey(kind, x.name) + (i > 1 ? "#" + std::to_string(i) : ""));
        };
        give("lebensmittel", m_ownFoods);
        give("mahlzeit", m_recipes);
        give("uebung", m_exercises);
        give("session", m_sessions);
        give("sportart", m_sports);
    }

    std::optional<Store::Question> Store::question() const
    {
        const auto ask = [](Kind kind, const auto& list) -> std::optional<Question>
        {
            for (const auto& x : list)
                for (const std::string& uuid : x.ids.maybe)
                    for (const auto& y : list)
                        if (y.ids.uuid == uuid && y.name != x.name)
                            return Question{kind, x.name, y.name};
            return std::nullopt;
        };
        std::optional<Question> q = ask(Kind::Food, m_ownFoods);
        if (!q)
            q = ask(Kind::Recipe, m_recipes);
        if (!q)
            q = ask(Kind::Exercise, m_exercises);
        if (!q)
            q = ask(Kind::Session, m_sessions);
        if (!q)
            q = ask(Kind::Sport, m_sports);
        return q;
    }

    void Store::keepBoth(const Question& q)
    {
        const auto forget = [&](auto& list)
        {
            for (auto& x : list)
                if (x.name == q.first || x.name == q.second)
                {
                    std::erase(x.ids.maybe, uuidOf(list, q.first));
                    std::erase(x.ids.maybe, uuidOf(list, q.second));
                }
        };
        switch (q.kind)
        {
        case Kind::Food: return forget(m_ownFoods);
        case Kind::Recipe: return forget(m_recipes);
        case Kind::Exercise: return forget(m_exercises);
        case Kind::Session: return forget(m_sessions);
        case Kind::Sport: return forget(m_sports);
        }
    }

    void Store::combine(Kind kind, const std::string& keep, const std::string& drop)
    {
        if (keep == drop)
            return;
        // Den einen auf den Namen des anderen umbenennen: Verweise ziehen dabei mit um, der Inhalt von keep bleibt.
        const auto into = [&](auto& list, const auto& rename)
        {
            const auto kept = std::find_if(list.begin(), list.end(), [&](const auto& x) { return x.name == keep; });
            const auto gone = std::find_if(list.begin(), list.end(), [&](const auto& x) { return x.name == drop; });
            if (kept == list.end() || gone == list.end())
                return;
            const auto entry = *kept;
            Ids ids = kept->ids;
            absorb(ids, gone->ids);
            rename(entry);
            for (auto& x : list)
                if (x.name == keep)
                    x.ids = ids;
        };
        switch (kind)
        {
        case Kind::Food:
            return into(m_ownFoods, [&](Food food)
            {
                const auto gone = std::find_if(m_ownFoods.begin(), m_ownFoods.end(), [&](const Food& f) { return f.name == drop; });
                for (std::string Food::*field : {&Food::barcode, &Food::article, &Food::plu, &Food::image})
                    if ((food.*field).empty())
                        food.*field = (*gone).*field;
                renameFood(drop, keep);
                addFood(food);
            });
        case Kind::Recipe: return into(m_recipes, [&](const RecipeData& r) { setRecipe(drop, r); });
        case Kind::Exercise: return into(m_exercises, [&](const Exercise& e) { setExercise(drop, e); });
        case Kind::Session: return into(m_sessions, [&](const Session& s) { setSession(drop, s); });
        case Kind::Sport: return into(m_sports, [&](const Sport& s) { setSport(drop, s); });
        }
    }

    std::string Store::read()
    {
        moveOldFiles();
        const std::string outdated = prepareData(m_path); // ältere Daten in die neueste Version umwandeln
        if (!outdated.empty())
        {
            m_locked.insert(kFiles.begin(), kFiles.end());
            return outdated;
        }
        namespace fs = std::filesystem;
        std::error_code ec;
        const fs::path folder(m_files);
        const bool split =
            std::any_of(kFiles.begin(), kFiles.end(), [&](const char* f) { return fs::exists(folder / f, ec); });
        if (!split)
            return loadOld();

        Names names; // zuerst: So heißen die Einträge heute
        for (const auto& [name, field] : kEntries)
        {
            std::ifstream in(folder / name);
            const json root = json::parse(in, nullptr, false);
            if (root.is_array())
                for (const json& o : root)
                    if (o.is_object() && o.contains("name") && o["name"].is_string())
                        try
                        {
                            const std::string today = o["name"];
                            const Ids ids = idsFrom(o);
                            for (const std::string& former : ids.former)
                                names.try_emplace(field + former, today);
                            names[field + (ids.uuid.empty() ? uuidFor(entryKey(field, today)) : ids.uuid)] = today;
                        }
                        catch (const json::exception&) // meldet unten das eigentliche Laden
                        {
                        }
        }

        std::string message;
        // read bekommt den Inhalt und übernimmt ihn erst, wenn die ganze Datei in Ordnung ist.
        const auto file = [&](const std::string& name, const auto& read)
        {
            const fs::path path = folder / name;
            if (!fs::exists(path, ec))
                return;
            std::ifstream in(path);
            const std::string text{std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>()};
            if (!in)
            {
                m_locked.insert(name);
                message += name + " konnte nicht gelesen werden und wird nicht verändert. ";
                return;
            }
            in.close();
            try
            {
                json root = json::parse(text);
                useNames(root, names);
                read(root);
                m_written[name] = text;
            }
            catch (const std::exception&)
            {
                const std::string backup = setAside(path);
                if (backup.empty())
                    m_locked.insert(name);
                message += name + " ist beschädigt. " +
                           (backup.empty() ? "Die Datei wird nicht verändert. " : "Sie liegt jetzt hier: " + backup + " ");
            }
        };

        file("gewicht.json", [&](const json& root)
        {
            auto days = m_days;
            for (const json& o : root)
            {
                const auto [date, minute] = momentOf(o);
                std::string worn = o.value("kleidung", ""); // so stand es kurz in einer früheren Version
                for (size_t i = 0; i < kClothes.size(); ++i)
                    if (o.value(kClothesKeys[i], false))
                        worn += (worn.empty() ? "" : ", ") + std::string(kClothes[i]);
                days[date].addWeighing({minute, o.at("waage_kg"), 0, worn});
            }
            m_days = std::move(days);
        });
        file("bauchumfang.json", [&](const json& root)
        {
            auto days = m_days;
            for (const json& o : root)
            {
                const auto [date, minute] = momentOf(o);
                days[date].addBelly({minute, o.at("umfang_cm")});
            }
            m_days = std::move(days);
        });
        file("essen.json", [&](const json& root)
        {
            auto days = m_days;
            for (const json& o : root)
            {
                const auto [date, minute] = momentOf(o);
                Entry e{minute, o.at("name"), {o.at("kcal"), o.at("eiweiss_g")}, o.value("portionen", 1.0)};
                if (o.contains("zutaten"))
                    for (const json& z : o["zutaten"])
                        e.parts.push_back({z.at("lebensmittel"), z.at("gramm"), z.at("kcal_je_100g"), z.at("eiweiss_g_je_100g")});
                days[date].entries.push_back(std::move(e));
            }
            m_days = std::move(days);
        });
        file("training.json", [&](const json& root)
        {
            auto days = m_days;
            for (const json& o : root)
            {
                Workout w{0, o.value("gewicht_kg", 0.0)};
                const json times = o.value("zeitstempel", json::array()); // passend zu den Sätzen, 0: unbekannt
                const json reps = o.value("geschafft", json::array()); // Wiederholungen, 0: wie geplant
                size_t i = 0;
                for (const int set : o.at("erledigte_saetze"))
                {
                    const long long time = i < times.size() ? times[i].get<long long>() : 0;
                    ++i;
                    if (set < 1 || set > 30)
                        continue;
                    w.mask |= 1 << (set - 1);
                    if (time > 0)
                        w.at[set - 1] = time;
                    if (const int n = i <= reps.size() ? reps[i - 1].get<int>() : 0; n > 0)
                        w.reps[set - 1] = n;
                }
                Workout& day = days[dateOf(o)].setsDone[o.at("uebung")];
                if (day.mask != 0) // zwei Übungen wurden zusammengelegt
                {
                    w.mask |= day.mask;
                    w.at.merge(day.at);
                    w.reps.merge(day.reps);
                }
                day = std::move(w);
            }
            m_days = std::move(days);
        });
        file("sport.json", [&](const json& root)
        {
            auto days = m_days;
            for (const json& o : root)
            {
                const auto [date, minute] = momentOf(o);
                days[date].addSport({o.at("sportart"), o.at("dauer_min"), minute, std::clamp(o.value("anstrengung", 0), 0, 10), o.value("session", ""), o.value("pause_min", 0.0)});
            }
            m_days = std::move(days);
        });
        file("sportarten.json", [&](const json& root)
        {
            std::vector<Sport> sports;
            for (const json& o : root)
                sports.push_back({o.at("name"), o.at("dauer_min"), o.value("notiz", ""), idsFrom(o)});
            m_sports = std::move(sports);
        });
        file("uebungen.json", [&](const json& root)
        {
            std::vector<Exercise> list;
            for (const json& o : root)
            {
                list.push_back({o.at("name"), std::clamp(o.at("saetze").get<int>(), 1, 10), o.value("wiederholungen", ""),
                                {}, o.value("notiz", ""), o.value("gewicht_kg", 0.0), o.value("animation", "")});
                Exercise& e = list.back();
                e.ids = idsFrom(o);
                // Ältere Dateien ohne die Angabe: von der eingebauten Übung mit derselben Animation
                const auto known = std::find_if(exercises().begin(), exercises().end(), [&](const Exercise& k) { return k.name == e.animation; });
                const bool found = known != exercises().end();
                e.oneSided = o.value("einseitig", found ? known->oneSided : e.reps.find(" pro ") != std::string::npos);
                e.how = o.value("ausfuehrung", found && !o.contains("einseitig") ? known->how : "");
            }
            m_exercises = std::move(list);
        });
        // Gehört zu uebungen.json, deshalb danach. Ohne Datei gelten die eingebauten Abläufe.
        for (Exercise& e : m_exercises)
            for (const Exercise& known : exercises())
                if (known.name == e.animation && !fs::exists(folder / "uebungsablauf.json", ec))
                {
                    e.steps = known.steps;
                    e.cues = known.cues;
                }
        file("uebungsablauf.json", [&](const json& root)
        {
            auto list = m_exercises;
            for (Exercise& e : list)
            {
                e.steps.clear();
                e.cues.clear();
            }
            for (const json& o : root)
                for (Exercise& e : list)
                    if (e.name == o.at("uebung").get<std::string>())
                    {
                        for (const json& s : o.at("ablauf"))
                            e.steps.push_back({s.at("text"), std::max(0.0, s.value("sekunden", 0.0))});
                        e.cues = o.value("hinweise", std::vector<std::string>());
                    }
            m_exercises = std::move(list);
        });
        file("sessions.json", [&](const json& root)
        {
            std::vector<Session> list;
            for (const json& o : root)
            {
                list.push_back({o.at("name"), std::clamp(o.value("pause_sek", 75), 0, 600), {}, idsFrom(o)});
                for (const json& e : o.at("uebungen"))
                    list.back().exercises.push_back(e.at("uebung"));
            }
            m_sessions = std::move(list);
        });
        file("mensa.json", [&](const json& root)
        {
            std::map<std::string, Nutrition> values;
            for (const json& o : root)
                values[o.at("gericht")] = {o.at("kcal_je_100g"), o.at("eiweiss_g_je_100g")};
            m_mensa = std::move(values);
        });
        file("mahlzeiten.json", [&](const json& root)
        {
            std::vector<RecipeData> list;
            for (const json& o : root)
            {
                RecipeData r{o.at("name"), std::max(0.25, o.value("portionen", 1.0)), o.value("notiz", "")};
                r.ids = idsFrom(o);
                const json steps = o.value("schritte", json::array()); // ohne Ablauf kommt alles direkt zusammen
                const int count = int(steps.size());
                // In der Datei zählen Schritte ab 1, ohne Angabe geht es auf den Teller.
                const auto step = [&](const json& from, const char* key, int after)
                {
                    if (!from.contains(key) || from[key].is_null())
                        return -1;
                    const int index = from[key].get<int>() - 1;
                    if (index <= after || index >= count)
                        throw std::runtime_error("Schritt");
                    return index;
                };
                for (const json& s : steps)
                    r.steps.push_back({s.at("text"), std::max(0, s.value("minuten", 1)),
                                       step(s, "danach_schritt", int(r.steps.size()))});
                for (const json& p : o.at("zutaten"))
                {
                    const bool food = p.contains("lebensmittel");
                    r.parts.push_back({p.at(food ? "lebensmittel" : "zutat"), p.value("gramm", 0.0), p.value("menge", ""),
                                       food, step(p, "in_schritt", -1), step(p, "auch_in_schritt", -1)});
                }
                list.push_back(std::move(r));
            }
            m_recipes = std::move(list);
        });
        file("lebensmittel.json", [&](const json& root)
        {
            std::vector<Food> foods;
            for (const json& o : root)
                foods.push_back({o.at("name"), o.at("kcal_je_100g"), o.at("eiweiss_g_je_100g"),
                                 o.at("gramm_je_einheit"), o.value("einheit", "Portion"), o.value("barcode", ""),
                                 o.value("artikelnummer", ""), o.value("plu", ""), o.value("bild", ""), idsFrom(o)});
            m_ownFoods = std::move(foods);
        });
        file("kassenzettel.json", [&](const json& root)
        {
            std::map<std::string, std::string> names;
            for (const json& o : root)
                names[o.at("zettel")] = o.at("lebensmittel").is_null() ? "" : o["lebensmittel"].get<std::string>();
            m_receiptNames = std::move(names);
        });
        file("einstellungen.json", [&](const json& root)
        {
            Settings s = settings;
            s.targetKcal = root.value("ziel_kcal", s.targetKcal);
            s.targetProtein = root.value("ziel_eiweiss_g", s.targetProtein);
            s.sound = root.value("ton", s.sound);
            s.mensaGroup = std::clamp(root.value("mensa_preisgruppe", 1) - 1, 0, 2);
            if (root.contains("kleidung_kg"))
                for (size_t i = 0; i < kClothes.size(); ++i)
                    s.clothes[i] = root["kleidung_kg"].value(kClothes[i], s.clothes[i]);
            s.targetChanged = parseDate(root.value("ziel_geaendert_am", "")).value_or(s.targetChanged);
            settings = s;
        });
        updateClothes();
        if (fs::exists(fs::path(m_path) / "daten.json", ec))
            message += "Im Datenordner liegt noch eine alte daten.json, sie wird nicht benutzt. ";
        if (nameImages())
            save(); // die neuen Dateinamen gleich festhalten
        return message;
    }

    std::string Store::loadOld()
    {
        namespace fs = std::filesystem;
        std::error_code ec;
        const fs::path path = fs::path(m_path) / "daten.json";
        if (!fs::exists(path, ec))
            return {};
        const auto lockAll = [&] { m_locked.insert(kFiles.begin(), kFiles.end()); };
        std::ifstream file(path);
        if (!file)
        {
            lockAll();
            return "Die Daten konnten nicht gelesen werden, es wird nichts gespeichert: " + path.string();
        }

        Settings s = settings;
        std::vector<Food> foods;
        std::map<Date, Day> days;
        std::map<std::string, std::string> receiptNames;
        try
        {
            const json root = json::parse(file);
            const json& js = root.at("settings");
            s.targetKcal = js.value("targetKcal", s.targetKcal);
            s.targetProtein = js.value("targetProtein", s.targetProtein);
            s.clothes = js.value("clothes", s.clothes);
            s.targetChanged = parseDate(js.value("targetChanged", "")).value_or(s.targetChanged);
            for (const json& f : root.at("foods"))
            {
                    foods.push_back({f.at("name"), f.at("kcal100"), f.at("protein100"), f.at("portion"),
                                 f.value("unit", "Portion"),
                                 f.value("barcode", ""),
                                 f.value("article", ""), f.value("plu", ""), f.value("image", "")});
                sortOldNumbers(foods.back(), f.value("number", ""));
            }
            receiptNames = root.value("receiptNames", receiptNames);
            for (const auto& [key, o] : root.at("days").items())
            {
                Day d;
                if (o.contains("weight"))
                    d.addWeighing({-1, o["weight"].get<double>()}); // altes Format
                if (o.contains("weighings"))
                    for (const json& w : o["weighings"])
                        d.addWeighing({w.at("minute"), w.at("scale"), w.at("clothes"), w.at("worn")});
                if (o.contains("belly"))
                    d.addBelly({-1, o["belly"].get<double>()});
                if (o.contains("entries"))
                    for (const json& e : o["entries"])
                        d.entries.push_back({-1, e.at("name"),
                                             {e.at("kcal"), e.at("protein")}});
                if (o.contains("sets"))
                    for (const auto& [index, mask] : o["sets"].items())
                        d.setsDone[exercises().at(size_t(std::stoi(index))).name] = {mask.get<int>()};
                const auto date = parseDate(key);
                if (!date)
                    throw std::runtime_error("Datum: " + key);
                days[*date] = std::move(d);
            }
        }
        catch (const std::exception&)
        {
            file.close();
            const std::string backup = setAside(path);
            if (backup.empty())
            {
                lockAll();
                return "Die Datendatei ist beschädigt, es wird nichts gespeichert: " + path.string();
            }
            return "Die Datendatei war beschädigt. Sie liegt jetzt hier: " + backup;
        }
        file.close();
        settings = s;
        m_ownFoods = std::move(foods);
        m_days = std::move(days);
        m_receiptNames = std::move(receiptNames);
        updateClothes();
        if (!save())
        {
            // Halb aufgeteilt würde beim nächsten Start der Rest fehlen.
            for (const char* f : kFiles)
                fs::remove(fs::path(m_files) / f, ec);
            m_written.clear();
            lockAll();
            return "Die Daten konnten nicht auf einzelne Dateien aufgeteilt werden, es wird nichts gespeichert.";
        }
        fs::rename(path, path.string() + ".alt", ec); // als Sicherung behalten
        return {};
    }

    void Store::updateClothes()
    {
        for (auto& [date, d] : m_days)
            for (Weighing& w : d.weighings)
            {
                w.clothes = 0;
                for (size_t i = 0; i < kClothes.size(); ++i)
                    if (w.worn.find(kClothes[i]) != std::string::npos)
                        w.clothes += settings.clothes[i];
            }
    }

    std::vector<std::string> Store::fileNames() { return {kFiles.begin(), kFiles.end()}; }

    std::map<std::string, std::string> Store::texts() const
    {
        save();
        std::map<std::string, std::string> out;
        for (const char* name : kFiles)
            if (const auto it = m_written.find(name); it != m_written.end() && !m_locked.contains(name) && !it->second.empty())
                out[name] = it->second;
        return out;
    }

    bool Store::readable(const std::string& folder, const std::string& name, const std::string& text)
    {
        namespace fs = std::filesystem;
        std::error_code ec;
        const fs::path trial = fs::path(folder) / "abgleich" / "probe";
        fs::remove_all(trial, ec);
        fs::create_directories(trial / versionName(dataVersion()), ec);
        const bool ok = writeFile(trial / versionName(dataVersion()) / name, text) && Store(trial.string(), todayLocal()).load().empty();
        fs::remove_all(trial, ec);
        return ok;
    }

    std::string Store::adopt(const std::map<std::string, std::string>& files)
    {
        namespace fs = std::filesystem;
        std::error_code ec;
        const fs::path folder(m_files), before = fs::path(m_path) / "abgleich" / "vorher";
        fs::create_directories(before, ec);
        fs::create_directories(folder, ec);
        for (const auto& [name, text] : files)
        {
            if (m_locked.contains(name))
                return name + " ist gesperrt, deshalb wurde nichts übernommen.";
            if (fs::exists(folder / name, ec) && !fs::copy_file(folder / name, before / name, fs::copy_options::overwrite_existing, ec))
                return "Vor dem Abgleich konnte keine Kopie gemacht werden, deshalb wurde nichts übernommen.";
        }
        std::string message;
        for (const auto& [name, text] : files)
            if (!writeFile(folder / name, text))
                message = name + " konnte nicht geschrieben werden.";
        Store fresh(m_path, settings.targetChanged);
        const std::string problem = fresh.load();
        fresh.m_imageVersion += m_imageVersion + 1;
        *this = std::move(fresh);
        return message.empty() ? problem : message;
    }

    bool Store::save(bool onlyMissing) const
    {
        // Verweis auf einen Eintrag: Name zum Lesen, UUID zum Wiederfinden
        const auto link = [](ordered& o, const std::string& field, const auto& list, const std::string& name)
        {
            o[field] = name;
            if (const std::string uuid = uuidOf(list, name); !uuid.empty())
                o[field + "_uuid"] = uuid;
        };
        const auto entry = [](const Ids& ids, ordered content)
        {
            ordered o{{"uuid", ids.uuid}};
            o.update(content);
            if (!ids.former.empty())
                o["alte_uuids"] = ids.former;
            if (!ids.maybe.empty())
                o["vielleicht_gleich"] = ids.maybe;
            return o;
        };
        std::map<std::string, ordered> files;
        for (const char* name : kFiles)
            files[name] = ordered::array();
        for (const auto& [date, d] : m_days)
        {
            const std::string day = isoDate(date);
            const auto moment = [&, date = date](int minute)
            {
                return minute >= 0 ? ordered{{"zeitstempel", stampOf(date, minute)}} : ordered{{"datum", day}};
            };
            for (const Weighing& w : d.weighings)
            {
                ordered o = moment(w.minute);
                o["waage_kg"] = w.scale;
                for (size_t i = 0; i < kClothes.size(); ++i)
                    o[kClothesKeys[i]] = w.worn.find(kClothes[i]) != std::string::npos;
                files["gewicht.json"].push_back(o);
            }
            for (const BellyMeasure& b : d.bellies)
            {
                ordered o = moment(b.minute);
                o["umfang_cm"] = b.cm;
                files["bauchumfang.json"].push_back(std::move(o));
            }
            for (const Entry& e : d.entries)
            {
                ordered o = moment(e.minute);
                o["name"] = e.name;
                o["kcal"] = e.n.kcal;
                o["eiweiss_g"] = e.n.protein;
                if (e.portions != 1)
                    o["portionen"] = e.portions;
                for (const EntryPart& p : e.parts)
                {
                    ordered part;
                    link(part, "lebensmittel", m_ownFoods, p.food);
                    part["gramm"] = p.grams;
                    part["kcal_je_100g"] = p.kcal100;
                    part["eiweiss_g_je_100g"] = p.protein100;
                    o["zutaten"].push_back(std::move(part));
                }
                files["essen.json"].push_back(std::move(o));
            }
            for (const auto& [name, w] : d.setsDone)
            {
                ordered sets = ordered::array(), times = ordered::array(), reps = ordered::array();
                for (int i = 0; i < 30; ++i)
                    if (w.mask & 1 << i)
                    {
                        sets.push_back(i + 1);
                        times.push_back(w.at.contains(i) ? w.at.at(i) : 0LL);
                        reps.push_back(w.reps.contains(i) ? w.reps.at(i) : 0);
                    }
                if (sets.empty())
                    continue;
                ordered o{{"datum", day}};
                link(o, "uebung", m_exercises, name);
                o["erledigte_saetze"] = sets;
                o["gewicht_kg"] = w.kg;
                if (!w.at.empty())
                    o["zeitstempel"] = times;
                if (!w.reps.empty())
                    o["geschafft"] = reps;
                files["training.json"].push_back(std::move(o));
            }
            for (const SportEntry& e : d.sports)
            {
                ordered o = moment(e.start);
                link(o, "sportart", m_sports, e.name);
                o["dauer_min"] = e.minutes;
                if (e.effort > 0)
                    o["anstrengung"] = e.effort;
                if (!e.session.empty())
                    link(o, "session", m_sessions, e.session);
                if (e.breaks > 0)
                    o["pause_min"] = e.breaks;
                files["sport.json"].push_back(std::move(o));
            }
        }
        for (const Exercise& e : m_exercises)
            files["uebungen.json"].push_back(entry(e.ids, {{"name", e.name},
                                              {"saetze", e.sets},
                                              {"wiederholungen", e.reps},
                                              {"gewicht_kg", e.kg},
                                              {"notiz", e.note},
                                              {"animation", e.animation},
                                              {"einseitig", e.oneSided},
                                              {"ausfuehrung", e.how}}));
        for (const Exercise& e : m_exercises)
        {
            ordered steps = ordered::array();
            for (const ExerciseStep& s : e.steps)
                steps.push_back({{"text", s.text}, {"sekunden", s.seconds}});
            ordered o;
            link(o, "uebung", m_exercises, e.name);
            o["ablauf"] = steps;
            o["hinweise"] = e.cues;
            files["uebungsablauf.json"].push_back(std::move(o));
        }
        for (const auto& [dish, n] : m_mensa)
            files["mensa.json"].push_back({{"gericht", dish}, {"kcal_je_100g", n.kcal}, {"eiweiss_g_je_100g", n.protein}});
        for (const Session& s : m_sessions)
        {
            ordered list = ordered::array();
            for (const std::string& name : s.exercises)
                link(list.emplace_back(ordered::object()), "uebung", m_exercises, name);
            files["sessions.json"].push_back(entry(s.ids, {{"name", s.name}, {"pause_sek", s.pause}, {"uebungen", list}}));
        }
        for (const RecipeData& r : m_recipes)
        {
            const auto step = [](int index) { return index < 0 ? ordered(nullptr) : ordered(index + 1); };
            ordered parts = ordered::array(), steps = ordered::array();
            for (const RecipePart& p : r.parts)
            {
                ordered o;
                if (p.food)
                {
                    link(o, "lebensmittel", m_ownFoods, p.name);
                    o["gramm"] = p.grams;
                }
                else
                    o = {{"zutat", p.name}, {"menge", p.amount}};
                o["in_schritt"] = step(p.into);
                if (p.also >= 0)
                    o["auch_in_schritt"] = step(p.also);
                parts.push_back(o);
            }
            for (const RecipeStep& s : r.steps)
                steps.push_back({{"text", s.text}, {"minuten", s.minutes}, {"danach_schritt", step(s.into)}});
            files["mahlzeiten.json"].push_back(entry(r.ids, {{"name", r.name},
                                             {"portionen", r.portions},
                                             {"notiz", r.note},
                                             {"zutaten", parts},
                                             {"schritte", steps}}));
        }
        for (const Sport& s : m_sports)
            files["sportarten.json"].push_back(entry(s.ids, {{"name", s.name}, {"dauer_min", s.minutes}, {"notiz", s.note}}));
        for (const Food& f : m_ownFoods)
            files["lebensmittel.json"].push_back(entry(f.ids, {{"name", f.name},
                                                  {"kcal_je_100g", f.kcal100},
                                                  {"eiweiss_g_je_100g", f.protein100},
                                                  {"einheit", f.portionName},
                                                  {"gramm_je_einheit", f.portion},
                                                  {"barcode", f.barcode},
                                                  {"artikelnummer", f.article},
                                                  {"plu", f.plu},
                                                  {"bild", f.image}}));
        for (const auto& [key, food] : m_receiptNames)
        {
            ordered o{{"zettel", key}, {"lebensmittel", nullptr}};
            if (!food.empty())
                link(o, "lebensmittel", m_ownFoods, food);
            files["kassenzettel.json"].push_back(std::move(o));
        }
        ordered clothes;
        for (size_t i = 0; i < kClothes.size(); ++i)
            clothes[kClothes[i]] = settings.clothes[i];
        files["einstellungen.json"] = {{"ziel_kcal", settings.targetKcal},
                                       {"ziel_eiweiss_g", settings.targetProtein},
                                       {"ziel_geaendert_am", isoDate(settings.targetChanged)},
                                       {"mensa_preisgruppe", settings.mensaGroup + 1},
                                       {"ton", settings.sound},
                                       {"kleidung_kg", clothes}};

        namespace fs = std::filesystem;
        std::error_code ec;
        if (m_locked.size() < kFiles.size()) // sonst sähe ein leerer Ordner wie umgewandelte Daten aus
            fs::create_directories(m_files, ec);
        bool ok = true;
        for (const auto& [name, content] : files)
        {
            if (m_locked.contains(name))
            {
                ok = false;
                continue;
            }
            // Ungültiges UTF-8 ersetzen statt eine Ausnahme zu werfen.
            const std::string text = content.dump(2, ' ', false, ordered::error_handler_t::replace) + "\n";
            const fs::path path = fs::path(m_files) / name;
            if (onlyMissing && fs::exists(path, ec))
                continue;
            if (m_written[name] == text && fs::exists(path, ec))
                continue; // nur anfassen, was sich geändert hat
            if (writeFile(path, text))
                m_written[name] = text;
            else
                ok = false;
        }
        return ok;
    }

    // ---------------------------------------------------------------- Plan

    std::string sportText(const Day& day)
    {
        std::string text;
        for (const SportEntry& e : day.sports)
            text += (text.empty() ? "" : ", ") + e.name + " " + number(e.minutes) + " Min." + (e.effort > 0 ? std::format(" ({}/10)", e.effort) : "");
        if (text.empty() && std::any_of(day.setsDone.begin(), day.setsDone.end(),
                                        [](const auto& s) { return s.second.mask != 0; }))
            text = "Kraftübungen";
        return text;
    }

    Nutrition eaten(const Day& day)
    {
        Nutrition sum;
        for (const Entry& e : day.entries)
            sum += e.n;
        return sum;
    }

    std::optional<std::pair<Date, Workout>> lastWorkout(const Store& store, const std::string& exercise, Date before)
    {
        const auto& all = store.allDays();
        for (auto it = std::make_reverse_iterator(all.lower_bound(before)); it != all.rend(); ++it)
            if (const auto w = it->second.setsDone.find(exercise); w != it->second.setsDone.end() && w->second.mask)
                return std::pair{it->first, w->second};
        return std::nullopt;
    }

    // ---------------------------------------------------------------- Auswertung

    namespace
    {
        Date windowStart(const Store& store, Date today)
        {
            return std::max(today - days(21), store.settings.targetChanged);
        }
    }

    std::optional<Trend> weightTrend(const Store& store, Date today)
    {
        std::vector<std::pair<double, double>> pts;
        for (Date d = windowStart(store, today); d <= today; d += days(1))
            if (const auto w = store.day(d).weight())
                pts.emplace_back(double((d - today).count()), *w);
        if (pts.size() < 5 || pts.back().first - pts.front().first < 13)
            return std::nullopt;
        double mx = 0, my = 0;
        for (const auto& [x, y] : pts)
        {
            mx += x / double(pts.size());
            my += y / double(pts.size());
        }
        double sxy = 0, sxx = 0;
        for (const auto& [x, y] : pts)
        {
            sxy += (x - mx) * (y - my);
            sxx += (x - mx) * (x - mx);
        }
        const double slope = sxy / sxx;
        return Trend{slope * 7, my - slope * mx};
    }

    Advice advise(const Store& store, Date today)
    {
        const auto trend = weightTrend(store, today);
        if (!trend)
            return {"Noch zu wenige Messwerte. Für eine Auswertung braucht es mindestens 5 Wiegungen über 2 Wochen.", 0};
        const std::string rate =
            (trend->kgPerWeek > 0 ? "+" : "") + number(trend->kgPerWeek, 2) + " kg pro Woche";
        if (trend->kgPerWeek < -0.7)
            return {"Trend: " + rate + ". Das ist zu schnell. Empfehlung: 150 kcal mehr.", kStep};
        if (trend->kgPerWeek > -0.1)
        {
            if (trend->weightNow <= kGoalWeight)
                return {"Trend: " + rate + ". Du bist im Zielbereich, Ziel beibehalten.", 0};
            std::optional<double> first, last;
            for (Date d = windowStart(store, today); d <= today; d += days(1))
                if (const auto b = store.day(d).belly())
                {
                    if (!first)
                        first = b;
                    last = b;
                }
            if (first && *first - *last >= 1)
                return {"Trend: " + rate + ", aber der Bauchumfang sinkt. Weiter so.", 0};
            if (store.settings.targetKcal - kStep < kMinTarget)
                return {"Trend: " + rate + ". Das Kalorienziel ist schon niedrig, bitte nicht weiter senken. "
                                           "Lieber die Mengen genauer eintragen oder ärztlich nachfragen.",
                        0};
            return {"Trend: " + rate + ". Kaum Veränderung. Empfehlung: 150 kcal weniger.", -kStep};
        }
        return {"Trend: " + rate + ". Passt, Ziel beibehalten.", 0};
    }
}
