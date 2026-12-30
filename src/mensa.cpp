#include "mensa.h"

#include "receipt.h"

#include <algorithm>
#include <cmath>
#include <format>
#include <nlohmann/json.hpp>
#include <regex>
#include <sstream>

namespace tagwerk
{
    using nlohmann::json;

    namespace
    {
        std::vector<std::string> longWords(const std::string& text)
        {
            std::string s = foldText(text);
            for (char& c : s)
                if (std::string_view(".,;:()/-+&%*\"").find(c) != std::string_view::npos)
                    c = ' ';
            std::istringstream in(s);
            std::vector<std::string> out;
            for (std::string w; in >> w;)
                if (w.size() >= 3 && w != "mit" && w != "und" && w != "vom" && w != "aus" && w != "der" && w != "auf" &&
                    w != "stuck")
                    out.push_back(w);
            return out;
        }

        bool has(const std::string& s, std::initializer_list<const char*> parts)
        {
            return std::any_of(parts.begin(), parts.end(), [&](auto* p) { return s.find(p) != std::string::npos; });
        }
    }

    double MensaDish::priceFor(double grams, int group) const
    {
        const MensaPrice& p = prices[size_t(std::clamp(group, 0, 2))];
        return p.base + p.per100 * grams / 100;
    }

    std::string mensaWeek(Date date)
    {
        // Die Woche gehört zu dem Jahr, in dem ihr Donnerstag liegt.
        const Date thursday = date + days(4 - weekday(date));
        const auto year = std::chrono::year_month_day(thursday).year();
        const Date first = std::chrono::sys_days(year / std::chrono::January / 1);
        return std::format("{}/{:02}", int(year), (thursday - first).count() / 7 + 1);
    }

    std::string mensaUrl(const std::string& week)
    {
        return "https://tum-dev.github.io/eat-api/mensa-garching/" + week + ".json";
    }

    std::optional<MensaMenu> parseMensa(const std::string& text)
    {
        try
        {
            const json root = json::parse(text);
            MensaMenu menu;
            for (const json& day : root.at("days"))
            {
                const auto date = parseDate(day.at("date").get<std::string>());
                if (!date)
                    return std::nullopt;
                for (const json& d : day.at("dishes"))
                {
                    MensaDish dish{d.at("name"), d.value("dish_type", "")};
                    const json prices = d.value("prices", json::object());
                    for (const auto& [key, i] : {std::pair{"students", 0}, {"staff", 1}, {"guests", 2}})
                        if (prices.contains(key) && prices[key].is_object())
                        {
                            const auto euro = [&](const char* field)
                            {
                                const json& p = prices[key];
                                return p.contains(field) && p[field].is_number() ? std::max(0.0, p[field].get<double>()) : 0.0;
                            };
                            dish.prices[size_t(i)] = {euro("base_price"), euro("price_per_unit")};
                        }
                    menu[*date].push_back(std::move(dish));
                }
            }
            return menu;
        }
        catch (const std::exception&)
        {
            return std::nullopt;
        }
    }

    const std::vector<MensaDish>& mensaSides()
    {
        static const std::vector<MensaDish> sides = []
        {
            std::vector<MensaDish> all;
            for (const char* name : {"Reis", "Nudeln", "Kartoffeln", "Pommes", "Gemüse", "Salat vom Buffet", "Sauce", "Semmel"})
                all.push_back({name, "Beilage", {{{0, .9}, {0, 1.15}, {0, 1.6}}}}); // üblicher Preis nach Gewicht
            return all;
        }();
        return sides;
    }

    MensaGuess guessMensa(const MensaDish& dish)
    {
        const std::string n = foldText(dish.name), t = foldText(dish.type);
        if (t == "beilage")
        {
            static const std::map<std::string, MensaGuess> sides{
                {"reis", {130, 2.7, 180}},     {"nudeln", {150, 5, 200}},         {"kartoffeln", {75, 2, 200}},
                {"pommes", {290, 3.5, 150}},   {"gemuse", {45, 2, 150}},          {"salat vom buffet", {50, 1.5, 150}},
                {"sauce", {90, 1.5, 80}},      {"semmel", {270, 9, 60}}};
            if (const auto it = sides.find(n); it != sides.end())
                return it->second;
        }
        if (has(t, {"dessert"}))
        {
            if (has(n, {"obstsalat", "ananas", "melone", "grutze"}))
                return {has(n, {"grutze", "kokos"}) ? 90.0 : 50.0, 0.7, 150};
            if (has(n, {"mousse", "mascarpone", "triffle"}))
                return {240, 4.5, 130};
            if (has(n, {"panna", "tiramisu", "bieramisu"}))
                return {210, 3, 130};
            if (has(n, {"quark", "topfen"}))
                return {135, 7, 150};
            if (has(n, {"joghurt"}))
                return {100, 3.8, 150};
            return {145, 3.5, 150};
        }
        if (has(t, {"suppe", "supe"})) // "Tagessupe" steht so im Speiseplan
            return has(n, {"linsen", "erbsen", "bohnen"}) ? MensaGuess{75, 4, 300}
                   : has(n, {"kase", "rahm", "kokos", "creme"}) ? MensaGuess{70, 1.8, 300}
                                                                : MensaGuess{50, 1.8, 300};
        if (has(t, {"pizza"}))
            return {245, 10, 400};
        if (has(t, {"suß", "suss"}))
            return has(n, {"milchreis"}) ? MensaGuess{130, 3.5, 350} : MensaGuess{215, 5.5, 300};
        if (has(t, {"pasta"}))
            return has(n, {"spatzle", "magronen", "knopfle"}) ? MensaGuess{190, 8, 400}
                   : has(n, {"lasagne", "cannelloni"})        ? MensaGuess{140, 7, 400}
                   : has(n, {"gorgonzola", "carbonara", "kase", "pesto", "truffel"}) ? MensaGuess{170, 6, 400}
                   : has(n, {"bolognese"})                     ? MensaGuess{145, 7.5, 400}
                                                               : MensaGuess{135, 4.8, 400};
        if (has(t, {"studitopf"}))
            return has(n, {"linsen", "bohnen", "erbsen", "chili"})                        ? MensaGuess{90, 5, 450}
                   : has(n, {"reis", "bulgur", "couscous", "polenta", "zartweizen", "hirse"}) ? MensaGuess{110, 3.5, 400}
                                                                                          : MensaGuess{70, 2.2, 450};
        if (has(t, {"fisch"}))
            return has(n, {"chips"})                           ? MensaGuess{220, 9, 400}
                   : has(n, {"backteig", "panier", "mullerin"}) ? MensaGuess{215, 13, 220}
                                                               : MensaGuess{125, 14, 250};
        if (has(n, {"wurst", "krainer"}))
            return {260, 12, 200};
        if (has(n, {"schnitzel", "cordon", "knusper"}))
            return {225, 16, 220};
        if (has(n, {"chickenwings", "ente", "hahnchenkeule", "hahnchenschenkel", "brathahnchen"}))
            return {215, 18, 250};
        if (has(n, {"kofte", "cevapcici", "pflanzerl", "hacksteak"}))
            return {210, 14, 220};
        if (has(n, {"steak", "hahnchenbrust"}))
            return {140, 19, 220};
        if (has(n, {"halloumi", "falafel", "rosti", "fruhlingsrolle", "strudel", "yufka", "kartoffeltaschen"}))
            return {205, 7.5, 250};
        if (has(n, {"tofu", "chunks", "soja", "stripes"}))
            return {130, 9, 300};
        if (has(t, {"fleisch"}) && !has(t, {"fleischlos"}))
            return {135, 12, 300};
        if (has(n, {"huhn", "chicken", "rind", "schwein"}))
            return {135, 11, 300};
        if (has(n, {"gnocchi", "schupfnudel", "knodel", "nudel", "reis", "gratin"}))
            return {150, 4.5, 350};
        return {105, 3.8, 350}; // Gemüsegerichte, Currys, Aufläufe
    }

    bool scaleToPrice(std::vector<MensaPortion>& plate, double paid, int group)
    {
        double fixed = 0, weighed = 0;
        for (const MensaPortion& p : plate)
        {
            fixed += p.dish.priceFor(0, group);
            weighed += p.dish.priceFor(p.grams, group) - p.dish.priceFor(0, group);
        }
        if (weighed <= 0 || paid <= fixed)
            return false;
        const double factor = (paid - fixed) / weighed;
        for (MensaPortion& p : plate)
            if (p.dish.prices[size_t(std::clamp(group, 0, 2))].per100 > 0)
                p.grams = std::round(p.grams * factor);
        return true;
    }

    MensaReceipt readMensaReceipt(const std::vector<TextBox>& text)
    {
        static const std::regex priced(R"(^(.*?)\s*(-?)\s*(\d{1,3})\s?[.,]\s?(\d{2})\s*(-?)\s*(€|EUR|[A-Da-d])?\s*$)");
        static const std::regex kilo(R"((\d{1,2})\s?[.,]\s?(\d{3})\s*kg)", std::regex::icase);
        static const std::regex gram(R"((^|\s)(\d{2,4})\s*g(\s|$))", std::regex::icase);
        // Was neben dem Namen übrig bleibt: Gewicht, Einzelpreis, Mengen
        static const std::regex details(
            R"(\d{1,2}\s?[.,]\s?\d{3}\s*kg|\d+\s*g\b|\d+[.,]\d{2}\s*(€|EUR)?|/?\s*\d*\s*(kg|g)\b|€|\bEUR\b|\b\d+\s*x\b|\bx\s*\d*|[*@/])",
            std::regex::icase);
        MensaReceipt out;
        std::string waiting; // Name ohne Preis, der Preis folgt vielleicht in der nächsten Zeile
        double waitingGrams = 0;
        for (const std::string& line : textLines(text))
        {
            const std::string folded = foldText(line);
            std::smatch m;
            const bool price = std::regex_match(line, m, priced);
            const double euro = price ? std::stoi(m[3]) + std::stoi(m[4]) / 100.0 : 0;
            const bool minus = price && (m[2].length() || m[5].length());
            if (folded.find("zwischensumme") == std::string::npos &&
                has(folded, {"summe", "gesamt", "total", "zu zahlen", "endbetrag"}))
            {
                if (!price || minus)
                    continue;
                out.total = euro;
                break; // darunter kommen Zahlung, Guthaben und Steuer
            }
            if (minus || has(folded, {"mwst", "ust", "steuer", "netto", "brutto", "guthaben", "karte", "rest", "bar ",
                                      "ruckgeld", "zwischensumme", "pfand", "bon", "beleg", "datum", "kasse", "tel", "strasse",
                                      "straße", "str.", "studierendenwerk", "studentenwerk", "mensa", "danke", "uhr", "rabatt"}))
                continue;
            double grams = 0;
            if (std::smatch w; std::regex_search(line, w, kilo))
                grams = std::stoi(w[1]) * 1000 + std::stoi(w[2]);
            else if (std::regex_search(line, w, gram) && line.find("100 g") == std::string::npos)
                grams = std::stoi(w[2]);
            std::string name = std::regex_replace(price ? m[1].str() : line, details, " ");
            name = std::regex_replace(name, std::regex(R"(\s+)"), " ");
            while (!name.empty() && (name.front() == ' ' || std::isdigit(static_cast<unsigned char>(name.front()))))
                name.erase(name.begin());
            while (!name.empty() && name.back() == ' ')
                name.pop_back();
            const auto letters = std::count_if(name.begin(), name.end(),
                                               [](unsigned char c) { return std::isalpha(c) || c >= 0x80; });
            if (letters >= 3 && !price)
            {
                waiting = name;
                waitingGrams = grams;
            }
            if (letters < 3 && !price)
            {
                if (grams > 0 && !waiting.empty())
                    waitingGrams = grams;
                else if (grams > 0 && !out.items.empty() && out.items.back().grams == 0)
                    out.items.back().grams = grams;
                continue;
            }
            if (!price || euro <= 0)
                continue;
            if (letters < 3)
            {
                name = waiting;
                grams = grams > 0 ? grams : waitingGrams;
            }
            waiting.clear();
            waitingGrams = 0;
            if (!name.empty())
                out.items.push_back({name, euro, grams});
        }
        return out;
    }

    int suggestMensa(const std::string& receiptName, const std::vector<MensaDish>& dishes)
    {
        const auto wanted = longWords(receiptName);
        if (wanted.empty())
            return -1;
        int best = -1;
        double bestScore = 0.49;
        for (size_t i = 0; i < dishes.size(); ++i)
        {
            const auto score = [&](const std::string& text)
            {
                const auto all = longWords(text);
                double hits = 0;
                for (const std::string& w : wanted) // Kassen kürzen gern ab: "Hähnchenbr."
                    hits += std::any_of(all.begin(), all.end(), [&](const std::string& d)
                                        { return d.starts_with(w) || (d.size() >= 4 && w.starts_with(d)); });
                return hits / double(wanted.size());
            };
            // Der Name zählt mehr als die Art, bei gleicher Art gewinnt das erste Gericht.
            const double s = std::max(score(dishes[i].name), 0.9 * score(dishes[i].type));
            if (s > bestScore)
            {
                bestScore = s;
                best = int(i);
            }
        }
        return best;
    }
}
