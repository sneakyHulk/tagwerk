#include "receipt.h"

#include <algorithm>
#include <cmath>
#include <regex>
#include <sstream>

namespace tagwerk
{
    namespace
    {
        // Typische Verwechslungen der Texterkennung geradeziehen
        std::string repair(std::string s)
        {
            // Kyrillische Buchstaben, die wie lateinische aussehen (vor allem das A hinter dem Preis)
            static const std::pair<std::string, char> twins[]{{"А", 'A'}, {"В", 'B'}, {"С", 'C'}, {"Е", 'E'}, {"К", 'K'},
                                                              {"М", 'M'}, {"Н", 'H'}, {"О", 'O'}, {"Р", 'P'}, {"Т", 'T'},
                                                              {"а", 'a'}, {"е", 'e'}, {"о", 'o'}, {"р", 'p'}, {"с", 'c'}};
            for (const auto& [from, to] : twins)
                for (size_t p = 0; (p = s.find(from, p)) != std::string::npos; ++p)
                    s.replace(p, from.size(), 1, to);
            // Ziffern mitten im Wort: "Vol1milch", "Br0t"
            const auto letter = [&](size_t i)
            { return std::isalpha(static_cast<unsigned char>(s[i])) || static_cast<unsigned char>(s[i]) >= 0x80; };
            for (size_t i = 1; i + 1 < s.size(); ++i)
                if ((s[i] == '1' || s[i] == '0') && letter(i - 1) && letter(i + 1))
                    s[i] = s[i] == '1' ? 'l' : 'o';
            return s;
        }

        std::vector<std::string> words(const std::string& text)
        {
            std::string s = foldText(text);
            for (char& c : s)
                if (std::string_view(".,;:()/-+&%*").find(c) != std::string_view::npos)
                    c = ' ';
            std::istringstream in(s);
            std::vector<std::string> out;
            for (std::string w; in >> w;)
                out.push_back(w);
            return out;
        }

        bool hasWord(const std::vector<std::string>& all, std::initializer_list<const char*> wanted)
        {
            return std::any_of(all.begin(), all.end(),
                               [&](const std::string& w)
                               { return std::any_of(wanted.begin(), wanted.end(), [&](auto* x) { return w == x; }); });
        }

        bool hasPart(const std::string& s, std::initializer_list<const char*> parts)
        {
            return std::any_of(parts.begin(), parts.end(), [&](auto* p) { return s.find(p) != std::string::npos; });
        }

        struct Line
        {
            float y = 0, h = 0;
            std::vector<const TextBox*> boxes;
        };

        // Zeilen zusammensetzen; ein schief gehaltener Zettel wird über die Neigung der Texte ausgeglichen.
        std::vector<std::string> lines(const std::vector<TextBox>& text)
        {
            std::vector<std::pair<float, float>> tilts; // Neigung, Gewicht
            float total = 0;
            for (const TextBox& b : text)
            {
                // Kurze Wörter werden oft als gerade gemeldet, lange Zeilen sind verlässlicher.
                tilts.emplace_back(b.tilt, b.w * b.w);
                total += b.w * b.w;
            }
            std::sort(tilts.begin(), tilts.end());
            float tilt = 0, sum = 0;
            for (const auto& [t, w] : tilts)
                if ((sum += w) >= total / 2)
                {
                    tilt = t;
                    break;
                }

            std::vector<std::pair<float, const TextBox*>> sorted;
            for (const TextBox& b : text)
                sorted.emplace_back(b.y + b.h / 2 - tilt * (b.x + b.w / 2), &b);
            std::sort(sorted.begin(), sorted.end());
            std::vector<Line> rows;
            for (const auto& [y, b] : sorted)
            {
                // Die Höhe schräger Textkästen enthält die Neigung, die hier nicht zählt.
                const float h = std::max(.004f, b->h - std::abs(tilt) * b->w);
                if (rows.empty() || y - rows.back().y > .5f * std::min(h, rows.back().h))
                    rows.push_back({y, h, {}});
                rows.back().boxes.push_back(b);
            }
            std::vector<std::string> out;
            for (Line& row : rows)
            {
                std::sort(row.boxes.begin(), row.boxes.end(), [](auto* a, auto* b) { return a->x < b->x; });
                std::string s;
                for (const TextBox* b : row.boxes)
                    s += (s.empty() ? "" : " ") + b->text;
                out.push_back(repair(s));
            }
            return out;
        }

        size_t distance(const std::string& a, const std::string& b)
        {
            std::vector<size_t> row(b.size() + 1);
            for (size_t j = 0; j <= b.size(); ++j)
                row[j] = j;
            for (size_t i = 1; i <= a.size(); ++i)
            {
                size_t diagonal = row[0];
                row[0] = i;
                for (size_t j = 1; j <= b.size(); ++j)
                {
                    const size_t old = row[j];
                    row[j] = std::min({row[j] + 1, row[j - 1] + 1, diagonal + (a[i - 1] != b[j - 1])});
                    diagonal = old;
                }
            }
            return row.back();
        }
    }

    std::string receiptKey(const std::string& name)
    {
        std::string out;
        for (const char c : foldText(name))
            if ((c >= 'a' && c <= 'z') || (c >= '0' && c <= '9'))
                out += c;
        return out;
    }

    bool similarKeys(const std::string& a, const std::string& b)
    {
        // Etwa ein Lesefehler je 8 Zeichen. Verschiedene Ziffern zählen immer als verschieden (1,5 % / 3,5 %).
        const auto digits = [](const std::string& s)
        {
            std::string d;
            std::copy_if(s.begin(), s.end(), std::back_inserter(d), [](char c) { return c >= '0' && c <= '9'; });
            return d;
        };
        return a == b || (digits(a) == digits(b) && distance(a, b) <= std::min(a.size(), b.size()) / 8);
    }

    std::vector<std::string> textLines(const std::vector<TextBox>& text) { return lines(text); }

    std::vector<ReceiptItem> readReceipt(const std::vector<TextBox>& text)
    {
        static const std::regex priced(R"(^(.*?)\s*(-?)\s*(\d{1,3})\s?[.,]\s?(\d{2})\s*(-?)\s*[A-Da-d]?\s*$)");
        static const std::regex multiple(R"(\s*(\d{1,3}[.,]\d{2}\s*[xX*]\s*\d{1,2}|\d{1,2}\s*[xX*]\s*\d{1,3}[.,]\d{2})\s*$)");
        std::vector<ReceiptItem> out;
        for (const std::string& line : textLines(text))
        {
            const std::string folded = foldText(line);
            const auto all = words(line);
            if (folded.find("zwischensumme") == std::string::npos &&
                (hasPart(folded, {"zu zahlen", "gesamtbetrag"}) || hasWord(all, {"summe", "gesamt", "total"})))
                break; // darunter kommen nur noch Zahlung und Steuer
            std::smatch m;
            if (!std::regex_match(line, m, priced) || m[2].length() || m[5].length())
                continue; // ohne Preis oder Abzug
            if (hasPart(folded, {"pfand", "leergut", "rabatt", "preisvorteil", "coupon", "gutschein", "gespart",
                                 "lidl plus", "tragetasche", "kartenzahlung", "ruckgeld", "mwst", "zwischensumme",
                                 "eur/kg", "kg x"}) ||
                hasWord(all, {"karte", "bar", "netto", "brutto", "betrag", "visa", "mastercard", "girocard", "gegeben"}))
                continue;
            const std::string name = std::regex_replace(m[1].str(), multiple, "");
            const auto letters = std::count_if(name.begin(), name.end(), [](unsigned char c)
                                               { return std::isalpha(c) || c >= 0x80; });
            if (letters < 3)
                continue;
            out.push_back({name, std::stoi(m[3]) + std::stoi(m[4]) / 100.0});
        }
        return out;
    }

    void ReceiptCollector::add(const std::vector<ReceiptItem>& items)
    {
        size_t position = 0; // neue Artikel hinter dem zuletzt gesehenen einfügen, so bleibt die Reihenfolge
        for (const ReceiptItem& item : items)
        {
            const std::string key = receiptKey(item.name);
            const auto same = [&](const Row& row)
            {
                return std::abs(row.price - item.price) < 0.005 &&
                       std::any_of(row.names.begin(), row.names.end(),
                                   [&](const auto& n) { return similarKeys(receiptKey(n.first), key); });
            };
            auto row = std::find_if(m_rows.begin(), m_rows.end(), same);
            if (row == m_rows.end())
            {
                const size_t at = position ? position : (m_rows.empty() ? 0 : m_rows.size());
                row = m_rows.insert(m_rows.begin() + std::ptrdiff_t(at), Row{item.price, 0, {}});
            }
            position = size_t(row - m_rows.begin()) + 1;
            ++row->hits;
            const auto name =
                std::find_if(row->names.begin(), row->names.end(), [&](const auto& n) { return n.first == item.name; });
            if (name == row->names.end())
                row->names.emplace_back(item.name, 1);
            else
                ++name->second;
        }
    }

    std::vector<ReceiptItem> ReceiptCollector::items() const
    {
        std::vector<ReceiptItem> out;
        for (const Row& row : m_rows)
            if (row.hits >= 3)
            {
                const auto best = std::max_element(row.names.begin(), row.names.end(),
                                                   [](const auto& a, const auto& b) { return a.second < b.second; });
                out.push_back({best->first, row.price});
            }
        return out;
    }

    std::string suggestFood(const std::string& receiptName, const std::vector<Food>& foods)
    {
        const auto receipt = words(receiptName); // Zahlen helfen nur, wenn auch ein Wort passt
        const auto fits = [](const std::string& a, const std::string& b)
        {
            if (a == b || (a == "ei" && b == "eier"))
                return true;
            // Einzahl und Mehrzahl: Banane, Bananen
            const std::string& shorter = a.size() < b.size() ? a : b;
            const std::string& longer = a.size() < b.size() ? b : a;
            if (shorter.size() >= 4 && longer.size() - shorter.size() <= 2 && longer.starts_with(shorter))
                return true;
            // Zusammensetzung auf dem Zettel, das Wichtige steht hinten: Weizen-brötchen
            return a.size() >= 6 && b.size() > a.size() && b.ends_with(a);
        };
        const auto withoutNumbers = [](std::vector<std::string> all)
        {
            std::erase_if(all, [](const std::string& w) { return w.find_first_not_of("0123456789") == std::string::npos; });
            return all;
        };
        std::string best;
        double bestScore = 0;
        for (const Food& f : foods)
        {
            const auto name = withoutNumbers(words(f.name.substr(0, f.name.find(" ("))));
            const auto hits = std::count_if(name.begin(), name.end(),
                                            [&](const std::string& w)
                                            {
                                                return std::any_of(receipt.begin(), receipt.end(),
                                                                   [&](const std::string& r) { return fits(w, r); });
                                            });
            const double share = name.empty() ? 0 : double(hits) / double(name.size());
            const double score = share + double(hits) * 0.5;
            if (share >= 0.6 && score > bestScore)
            {
                bestScore = score;
                best = f.name;
            }
        }
        return best;
    }
}
