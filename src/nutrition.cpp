#include "nutrition.h"
#include "scan.h"

#include <nlohmann/json.hpp>

#include <algorithm>
#include <cctype>
#include <cstdlib>
#include <map>
#include <sstream>

using json = nlohmann::ordered_json;

namespace tagwerk
{
#define TAGWERK_SWISS "https://api.webapp.prod.blv.foodcase-services.com/BLV_WebApp_WS/webresources/BLV-api/foods?lang=de&limit=3000&operator=%3E%3D&amount=0&component="
    const char* const kSwissKcalUrl = TAGWERK_SWISS "1777";
    const char* const kSwissProteinUrl = TAGWERK_SWISS "15478";
#undef TAGWERK_SWISS

    namespace
    {
        std::vector<std::string> words(const std::string& text)
        {
            std::string s = foldText(text);
            for (char& c : s)
                if (std::string_view(".,;:()/+&%*").find(c) != std::string_view::npos)
                    c = ' ';
            std::istringstream in(s);
            std::vector<std::string> out;
            for (std::string w; in >> w;)
                out.push_back(w);
            return out;
        }

        // Wie gut ein Wort der Suche zu einem Wort der Tabelle passt, 0: gar nicht
        double wordScore(const std::string& wanted, const std::string& have)
        {
            if (wanted == have)
                return 3;
            const std::string& shorter = wanted.size() < have.size() ? wanted : have;
            const std::string& longer = wanted.size() < have.size() ? have : wanted;
            if (shorter.size() >= 3 && longer.size() - shorter.size() <= (shorter.size() == 3 ? 1u : 2u) && longer.starts_with(shorter))
                return 2.8; // Kartoffel, Kartoffeln; rot, rote
            if (wanted.size() >= 4 && have.ends_with(wanted))
                return 1.6; // Süsskartoffel
            return wanted.size() >= 4 && have.starts_with(wanted) ? 1.2 : 0; // Kartoffelstock
        }

        double score(const std::vector<std::string>& wanted, const std::vector<std::string>& have)
        {
            double sum = 0;
            for (const std::string& w : wanted)
            {
                double best = 0;
                for (size_t i = 0; i < have.size(); ++i)
                    if (const double s = wordScore(w, have[i]); s > 0)
                        best = std::max(best, s + (i == 0 ? 1 : 0)); // vorne steht, worum es geht
                if (best == 0)
                    return 0;
                sum += best;
            }
            // Abgewogen wird meist roh, Zubereitetes steht deshalb weiter unten
            const bool cooked = std::any_of(have.begin(), have.end(), [](const std::string& w)
                                            { return w.starts_with("ge") && (w.ends_with("t") || w.ends_with("en")) &&
                                                     w != "geschalt"; });
            const bool raw = !cooked && std::any_of(have.begin(), have.end(), [](const auto& w)
                                                    { return w == "roh" || w == "trocken" || w == "reif"; });
            return wanted.empty() ? 0 : sum / double(wanted.size()) - 0.08 * double(have.size()) + (raw ? 0.4 : 0);
        }

        // Die Tabellen benutzen oft andere Wörter als der Einkaufszettel
        std::vector<std::vector<std::string>> variants(const std::string& name)
        {
            static const std::multimap<std::string, std::vector<std::string>> other{
                {"ei", {"huhnerei"}}, {"eier", {"huhnerei"}}, {"ei", {"eier"}},
                {"brokkoli", {"broccoli"}},
                {"hahnchen", {"poulet"}},
                {"hahnchenbrust", {"poulet", "brust"}}, {"hahnchenbrust", {"hahnchen", "brust"}},
                {"hahnchenbrustfilet", {"poulet", "brust"}}, {"hahnchenbrustfilet", {"hahnchen", "brust"}},
                {"lachsfilet", {"lachs"}},
                {"nudeln", {"teigwaren"}}, {"vollkornnudeln", {"teigwaren", "vollkorn"}},
                {"vollkornnudeln", {"vollkornteigwaren"}},
                {"tiefkuhlgemuse", {"gemusemischung"}}, {"mischgemuse", {"gemusemischung"}},
                {"ol", {"olivenol"}}, {"ol", {"rapsol"}}, {"ol", {"sonnenblumenol"}},
                {"paprika", {"peperoni"}}, {"paprika", {"gemusepaprika"}},
                {"mohren", {"karotte"}},
                {"magerquark", {"quark", "mager"}},
            };
            std::vector<std::vector<std::string>> out{words(name)};
            if (out[0] == std::vector<std::string>{"gemischtes", "gemuse"})
                out.push_back({"gemusemischung"});
            if (out[0] == std::vector<std::string>{"passierte", "tomaten"})
                out.push_back({"passata"});
            for (size_t i = 0; i < out[0].size(); ++i)
                for (auto [it, end] = other.equal_range(out[0][i]); it != end; ++it)
                {
                    auto v = out[0];
                    v.erase(v.begin() + std::ptrdiff_t(i));
                    v.insert(v.begin() + std::ptrdiff_t(i), it->second.begin(), it->second.end());
                    out.push_back(std::move(v));
                }
            return out;
        }
    }

    FoodTable parseSwissTable(const std::string& kcal, const std::string& protein)
    {
        FoodTable table;
        const json a = json::parse(kcal, nullptr, false), b = json::parse(protein, nullptr, false);
        if (!a.is_array() || !b.is_array())
            return table;
        const auto valid = [](const json& o)
        {
            return o.is_object() && o.contains("id") && o["id"].is_number_integer() && o.contains("amount") && o["amount"].is_number();
        };
        std::map<long long, double> proteins;
        for (const json& o : b)
            if (valid(o))
                proteins[o["id"].get<long long>()] = o["amount"].get<double>();
        for (const json& o : a)
        {
            if (!valid(o) || !o.contains("foodName") || !o["foodName"].is_string())
                continue;
            const auto it = proteins.find(o["id"].get<long long>());
            if (it == proteins.end() || !plausible({o["amount"].get<double>(), it->second}))
                continue;
            Food f;
            f.name = o["foodName"].get<std::string>();
            f.kcal100 = o["amount"].get<double>();
            f.protein100 = it->second;
            table.push_back(std::move(f));
        }
        return table;
    }

    const char* const kBlsPageUrl = "https://blsdb.de/download";

    namespace
    {
        // "&#47;", "&amp;" -> "/", "&"
        std::string unescape(std::string_view text)
        {
            static const std::pair<std::string_view, char> named[]{{"amp", '&'}, {"lt", '<'}, {"gt", '>'}, {"quot", '"'}, {"apos", '\''}};
            std::string out;
            for (size_t i = 0; i < text.size(); ++i)
            {
                const size_t end = text[i] == '&' ? text.find(';', i) : std::string_view::npos;
                if (end != std::string_view::npos && end - i <= 7)
                {
                    const auto name = text.substr(i + 1, end - i - 1);
                    char c = 0;
                    if (name.size() > 1 && name[0] == '#' && name.find_first_not_of("0123456789", 1) == std::string_view::npos)
                        if (const int code = std::atoi(std::string(name.substr(1)).c_str()); code > 0 && code < 128)
                            c = char(code);
                    for (const auto& [n, value] : named)
                        if (n == name)
                            c = value;
                    if (c)
                    {
                        out += c;
                        i = end;
                        continue;
                    }
                }
                out += text[i];
            }
            return out;
        }

        size_t little(std::string_view s, size_t at, int bytes)
        {
            size_t out = 0;
            for (int i = 0; i < bytes; ++i)
                out |= size_t(at + size_t(i) < s.size() ? static_cast<unsigned char>(s[at + size_t(i)]) : 0) << (8 * i);
            return out;
        }

        // Inhalt der ersten Datei im Zip, deren Name passt
        std::string unzip(std::string_view zip, const std::function<bool(std::string_view)>& wanted, const Inflate& inflate)
        {
            const size_t end = zip.rfind("PK\x05\x06");
            if (end == std::string_view::npos)
                return {};
            size_t at = little(zip, end + 16, 4);
            for (size_t left = little(zip, end + 10, 2); left > 0 && at < zip.size() && zip.substr(at, 4) == "PK\x01\x02"; --left)
            {
                const size_t method = little(zip, at + 10, 2), packed = little(zip, at + 20, 4), size = little(zip, at + 24, 4);
                const size_t nameSize = little(zip, at + 28, 2), local = little(zip, at + 42, 4);
                if (at + 46 + nameSize <= zip.size() && wanted(zip.substr(at + 46, nameSize)))
                {
                    const size_t data = local + 30 + little(zip, local + 26, 2) + little(zip, local + 28, 2);
                    if (data > zip.size() || packed > zip.size() - data)
                        return {};
                    const auto body = zip.substr(data, packed);
                    std::string out = method == 0 ? std::string(body) : method == 8 ? inflate(body) : std::string();
                    return out.size() == size ? out : std::string(); // halb geladen oder kaputt
                }
                at += 46 + nameSize + little(zip, at + 30, 2) + little(zip, at + 32, 2);
            }
            return {};
        }

        // Alle <t>-Texte eines Eintrags zusammen
        std::string textIn(std::string_view xml)
        {
            std::string out;
            for (size_t at = 0; (at = xml.find("<t", at)) != std::string_view::npos;)
            {
                const size_t open = xml.find('>', at);
                if (open == std::string_view::npos)
                    break;
                const bool isText = xml[at + 2] == '>' || xml[at + 2] == ' ';
                if (!isText || xml[open - 1] == '/')
                {
                    at = open;
                    continue;
                }
                const size_t close = xml.find("</t>", open);
                if (close == std::string_view::npos)
                    break;
                out += unescape(xml.substr(open + 1, close - open - 1));
                at = close;
            }
            return out;
        }
    }

    std::string blsFileUrl(const std::string& page)
    {
        const std::string host = "https://blsdb.de/";
        for (size_t at = 0; (at = page.find("href=\"", at)) != std::string::npos;)
        {
            at += 6;
            const size_t end = page.find('"', at);
            if (end == std::string::npos)
                break;
            std::string link = unescape(std::string_view(page).substr(at, end - at));
            if (link.starts_with("/") && !link.starts_with("//"))
                link = host + link.substr(1);
            if (link.starts_with(host) && !blsFileName(link).empty())
                return link;
        }
        return {};
    }

    std::string blsFileName(const std::string& fileUrl)
    {
        std::string name = fileUrl.substr(0, fileUrl.find('?'));
        name = name.substr(name.rfind('/') + 1);
        const bool safe = std::all_of(name.begin(), name.end(), [](unsigned char c)
                                      { return c < 128 && (std::isalnum(c) || c == '_' || c == '-' || c == '.'); });
        return safe && name.starts_with("BLS_") && name.ends_with("_DE.zip") ? name : "";
    }

    FoodTable parseBls(const std::string& zip, const Inflate& inflate)
    {
        const std::string book = unzip(zip, [](std::string_view n) { return n.find("Daten") != n.npos && n.ends_with(".xlsx"); }, inflate);
        const std::string strings = unzip(book, [](std::string_view n) { return n == "xl/sharedStrings.xml"; }, inflate);
        const std::string sheet = unzip(book, [](std::string_view n) { return n == "xl/worksheets/sheet1.xml"; }, inflate);
        std::vector<std::string_view> texts;
        for (size_t at = 0; (at = strings.find("<si>", at)) != std::string::npos;)
        {
            const size_t end = strings.find("</si>", at);
            if (end == std::string::npos)
                break;
            texts.push_back(std::string_view(strings).substr(at + 4, end - at - 4));
            at = end;
        }

        FoodTable table;
        std::string nameColumn, kcalColumn, proteinColumn; // stehen in der ersten Zeile
        const std::string_view all = sheet;
        for (size_t at = 0; (at = all.find("<row ", at)) != std::string_view::npos;)
        {
            const size_t end = all.find("</row>", at);
            if (end == std::string_view::npos)
                break;
            const std::string_view row = all.substr(at, end - at);
            at = end;
            const bool head = nameColumn.empty();
            Food food;
            std::string kcal, protein;
            int found = 0;
            for (size_t c = 0; (head || found < 3) && (c = row.find("<c r=\"", c)) != std::string_view::npos;)
            {
                const size_t close = std::min(row.find("<c r=\"", c + 1), row.size());
                const std::string_view cell = row.substr(c, close - c);
                c = close;
                const std::string column(cell.substr(6, std::min<size_t>(cell.find_first_of("0123456789", 6), cell.size()) - 6));
                if (!head && column != nameColumn && column != kcalColumn && column != proteinColumn)
                    continue;
                const size_t v = cell.find("<v>"), e = cell.find("</v>");
                if (v == std::string_view::npos || e == std::string_view::npos || e < v)
                    continue;
                std::string value(cell.substr(v + 3, e - v - 3));
                if (cell.substr(0, cell.find('>')).find(" t=\"s\"") != std::string_view::npos)
                {
                    const size_t index = size_t(std::max(0, std::atoi(value.c_str())));
                    value = index < texts.size() ? textIn(texts[index]) : "";
                }
                if (head)
                {
                    if (value == "Lebensmittelbezeichnung")
                        nameColumn = column;
                    else if (value.starts_with("ENERCC ") && value.find("[kcal/100g]") != std::string::npos)
                        kcalColumn = column;
                    else if (value.starts_with("PROT625 ") && value.find("[g/100g]") != std::string::npos)
                        proteinColumn = column;
                    continue;
                }
                ++found;
                (column == nameColumn ? food.name : column == kcalColumn ? kcal : protein) = value;
            }
            if (head)
            {
                if (nameColumn.empty() || kcalColumn.empty() || proteinColumn.empty())
                    return {};
                continue;
            }
            // Mit Punkt geschrieben, egal welche Sprache eingestellt ist. "TR" heißt Spuren.
            const auto toNumber = [](const std::string& s, double& out)
            {
                if (s == "TR")
                    return out = 0, true;
                const json n = json::parse(s, nullptr, false);
                return n.is_number() && (out = n.get<double>(), true);
            };
            if (!food.name.empty() && toNumber(kcal, food.kcal100) && toNumber(protein, food.protein100) &&
                plausible({food.kcal100, food.protein100}))
                table.push_back(std::move(food));
        }
        return table;
    }

    std::vector<size_t> rankNames(const std::vector<std::string>& names, const std::string& wanted, size_t most)
    {
        const auto all = variants(wanted);
        std::vector<std::pair<double, size_t>> hits;
        for (size_t i = 0; i < names.size(); ++i)
        {
            const auto have = words(names[i]);
            double best = 0;
            for (const auto& w : all)
                best = std::max(best, score(w, have));
            if (best > 0)
                hits.emplace_back(best, i);
        }
        std::stable_sort(hits.begin(), hits.end(), [](const auto& a, const auto& b) { return a.first > b.first; });
        // Deutlich schlechtere weglassen: bei "Ei" keine Nudeln mit Ei
        std::vector<size_t> out;
        for (size_t i = 0; i < hits.size() && i < most && hits[i].first >= hits[0].first * 0.76; ++i)
            out.push_back(hits[i].second);
        return out;
    }

    std::vector<Food> searchTable(const FoodTable& table, const std::string& name, size_t most)
    {
        std::vector<std::string> names;
        for (const Food& f : table)
            names.push_back(f.kcal100 > 0 ? f.name : ""); // Wasser und Ähnliches hilft hier nicht
        std::vector<Food> out;
        for (const size_t i : rankNames(names, name, most))
            out.push_back(table[i]);
        return out;
    }
}
