#include "lidl.h"

#include "scan.h"

#include <nlohmann/json.hpp>

#include <algorithm>
#include <sstream>

namespace tagwerk
{
    namespace
    {
        using json = nlohmann::ordered_json;

        bool digit(char c) { return c >= '0' && c <= '9'; }

        std::string between(const std::string& s, const std::string& from, const std::string& to, size_t at = 0)
        {
            const size_t a = s.find(from, at);
            if (a == std::string::npos)
                return {};
            const size_t b = s.find(to, a + from.size());
            return b == std::string::npos ? std::string() : s.substr(a + from.size(), b - a - from.size());
        }

        std::string utf8(unsigned long c)
        {
            std::string s;
            if (c < 0x80)
                s += char(c);
            else if (c < 0x800)
                s += {char(0xC0 | c >> 6), char(0x80 | (c & 63))};
            else if (c < 0x10000)
                s += {char(0xE0 | c >> 12), char(0x80 | (c >> 6 & 63)), char(0x80 | (c & 63))};
            else if (c < 0x110000)
                s += {char(0xF0 | c >> 18), char(0x80 | (c >> 12 & 63)), char(0x80 | (c >> 6 & 63)), char(0x80 | (c & 63))};
            return s;
        }

        std::string decode(const std::string& s) // &amp; &#xF6; und so weiter
        {
            std::string out;
            for (size_t i = 0; i < s.size(); ++i)
            {
                const size_t end = s[i] == '&' ? s.find(';', i) : std::string::npos;
                if (end == std::string::npos || end - i > 9)
                {
                    out += s[i];
                    continue;
                }
                const std::string name = s.substr(i + 1, end - i - 1);
                if (name.size() > 1 && name[0] == '#')
                {
                    const bool hex = name[1] == 'x' || name[1] == 'X';
                    out += utf8(std::strtoul(name.c_str() + (hex ? 2 : 1), nullptr, hex ? 16 : 10));
                }
                else if (name == "amp")
                    out += '&';
                else if (name == "quot")
                    out += '"';
                else if (name == "apos")
                    out += '\'';
                else if (name == "nbsp")
                    out += ' ';
                else if (name != "lt" && name != "gt")
                    out += s.substr(i, end - i + 1);
                i = end;
            }
            return out;
        }

        std::string squeeze(const std::string& s)
        {
            std::istringstream in(s);
            std::string out;
            for (std::string word; in >> word;)
                out += (out.empty() ? "" : " ") + word;
            return out;
        }

        std::string plainText(std::string html)
        {
            for (size_t at; (at = html.find("<style")) != std::string::npos;) // Gestaltung ist kein Text
            {
                const size_t end = html.find("</style>", at);
                html.erase(at, end == std::string::npos ? end : end + 8 - at);
            }
            std::string out;
            bool tag = false;
            for (const char c : html)
            {
                if (c == '<')
                    tag = true;
                if (!tag)
                    out += c;
                if (c == '>')
                {
                    tag = false;
                    out += ' ';
                }
            }
            return squeeze(decode(out));
        }

        // Erste Zahl ab at, höchstens reach Zeichen entfernt
        std::optional<double> numberAfter(const std::string& s, size_t at, size_t reach)
        {
            const size_t stop = std::min(s.size(), at + reach);
            while (at < stop && !digit(s[at]))
                ++at;
            if (at >= stop)
                return std::nullopt;
            double value = 0;
            for (; at < s.size() && digit(s[at]); ++at)
                value = value * 10 + (s[at] - '0');
            if (at + 1 < s.size() && (s[at] == ',' || s[at] == '.') && digit(s[at + 1]))
                for (double place = .1; ++at < s.size() && digit(s[at]); place /= 10)
                    value += place * (s[at] - '0');
            return value;
        }
    }

    // "Nährwerte ø/100g: Energie 1169 kJ/280 kcal, Fett 13,0 g, … Eiweiss 24,0 g"
    static std::optional<Nutrition> nutritionIn(const std::string& text)
    {
        const size_t values = text.find("Nährwert");
        const size_t kcal = values == std::string::npos ? values : text.find("kcal", values);
        if (kcal == std::string::npos || kcal - values > 120)
            return std::nullopt;
        const std::string head = text.substr(values, kcal - values);
        size_t from = head.find_last_not_of(' ');
        while (from != std::string::npos && from > 0 &&
               (digit(head[from - 1]) || head[from - 1] == ',' || head[from - 1] == '.'))
            --from;
        const auto energy = from == std::string::npos ? std::nullopt : numberAfter(head, from, 1);
        const size_t protein = text.find("Eiwei", kcal);
        const auto grams =
            protein != std::string::npos && protein - kcal < 400 ? numberAfter(text, protein, 14) : std::nullopt;
        bool per100 = false;
        for (const char* unit : {"100g", "100 g", "100ml", "100 ml"})
            per100 |= head.find(unit) != std::string::npos;
        if (!per100 || !energy || !grams || !plausible({*energy, *grams}))
            return std::nullopt;
        return Nutrition{*energy, *grams};
    }

    LidlIndex parseLidlIndex(const std::string& xml)
    {
        LidlIndex out;
        for (size_t at = 0; (at = xml.find("<url>", at)) != std::string::npos;)
        {
            const size_t end = xml.find("</url>", at);
            if (end == std::string::npos)
                break;
            const std::string entry = xml.substr(at, end - at);
            at = end;
            // Die Artikelnummer steht am Anfang des Bildnamens: …/176789_FKBF.jpg
            const LidlEntry e{squeeze(decode(between(entry, "<image:title>", "</image:title>"))),
                              between(entry, "<loc>", "</loc>"), between(entry, "<image:loc>", "</image:loc>")};
            const std::string file = e.image.substr(e.image.rfind('/') + 1);
            const size_t digits = size_t(std::find_if_not(file.begin(), file.end(), digit) - file.begin());
            if (digits < 4 || digits > 8 || !e.page.starts_with("https://sortiment.lidl.ch/") ||
                !e.image.starts_with("https://sortiment.lidl.ch/"))
                continue;
            out.emplace(std::stoi(file.substr(0, digits)), e);
        }
        return out;
    }

    std::string lidlIndexText(const LidlIndex& index)
    {
        json list = json::array();
        for (const auto& [number, e] : index)
            list.push_back({{"artikelnummer", number}, {"name", e.name}, {"seite", e.page}, {"bild", e.image}});
        return list.dump(1, ' ', false, json::error_handler_t::replace) + "\n";
    }

    LidlIndex readLidlIndex(const std::string& text)
    {
        LidlIndex out;
        const json list = json::parse(text, nullptr, false);
        if (!list.is_array())
            return out;
        try
        {
            for (const json& o : list)
                out[o.at("artikelnummer")] = {o.at("name"), o.at("seite"), o.at("bild")};
        }
        catch (const std::exception&)
        {
            out.clear(); // wird dann neu geladen
        }
        return out;
    }

    std::optional<LidlArticle> parseLidlPage(const std::string& html)
    {
        const std::string text = plainText(html);
        LidlArticle a;
        const size_t number = text.find("Artikelnr.:");
        if (number == std::string::npos)
            return std::nullopt;
        a.number = int(numberAfter(text, number, 16).value_or(0));
        a.name = squeeze(decode(between(html, "<title>", "</title>")));
        a.name = squeeze(a.name.substr(0, a.name.rfind('|')));
        if (a.number <= 0 || a.name.empty())
            return std::nullopt;
        if (const size_t plu = text.find("PLU:"); plu != std::string::npos)
            if (const auto value = numberAfter(text, plu, 8))
                a.plu = std::to_string(long(*value));

        // "pro 80g | 100g = 1.11 CHF", aber nicht "pro 100g, ca. 200-400g" oder "pro 100g"
        const std::string price = squeeze(decode(between(html, "id=\"pdp-base-price\">", "<")));
        if (price.starts_with("pro ") && price.find('|') != std::string::npos)
        {
            const std::string amount = squeeze(price.substr(4, price.find('|') - 4));
            const size_t unit = amount.find_first_not_of("0123456789.,");
            if (unit != std::string::npos && unit > 0)
            {
                const std::string name = squeeze(amount.substr(unit));
                const double value = numberAfter(amount, 0, 1).value_or(0);
                a.grams = name == "g" ? value : name == "kg" ? value * 1000 : 0;
            }
        }

        a.per100 = nutritionIn(text);
        return a;
    }

    const GermanArticle* GermanIndex::find(int number) const
    {
        for (const GermanArticle& a : articles)
            if (std::find(a.numbers.begin(), a.numbers.end(), number) != a.numbers.end())
                return &a;
        return nullptr;
    }

    std::string germanId(const std::string& page)
    {
        const size_t at = page.rfind("/p");
        const std::string id = at == std::string::npos ? "" : page.substr(at + 2);
        return !id.empty() && std::all_of(id.begin(), id.end(), digit) ? id : "";
    }

    std::vector<std::string> germanPages(const std::string& sitemap)
    {
        std::vector<std::string> out;
        for (size_t at = 0; (at = sitemap.find("<loc>", at)) != std::string::npos; ++at)
        {
            const std::string page = between(sitemap, "<loc>", "</loc>", at);
            // Achtstellig sind die Artikel aus den Filialen, neunstellig der Online-Shop.
            if (page.starts_with("https://www.lidl.de/p/") && germanId(page).size() == 8)
                out.push_back(page);
        }
        return out;
    }

    std::optional<GermanArticle> parseGermanPage(const std::string& html)
    {
        const auto script = [&](const std::string& mark, size_t from) -> std::string
        {
            const size_t at = html.find(mark, from);
            const size_t open = at == std::string::npos ? at : html.find('>', at);
            const size_t end = open == std::string::npos ? open : html.find("</script>", open);
            return end == std::string::npos ? std::string() : html.substr(open + 1, end - open - 1);
        };
        GermanArticle a;
        try
        {
            for (size_t at = 0; (at = html.find("application/ld+json", at)) != std::string::npos; ++at)
            {
                const json o = json::parse(script("application/ld+json", at), nullptr, false);
                if (!o.is_object() || o.value("@type", "") != "Product")
                    continue;
                a.id = o.value("sku", "");
                a.name = squeeze(decode(o.value("name", "")));
                const std::string brand = o.contains("brand") && o["brand"].is_object() ? o["brand"].value("name", "") : "";
                if (!brand.empty() && a.name.find(brand) == std::string::npos)
                    a.name = brand + " " + a.name;
                if (o.contains("image") && o["image"].is_array() && !o["image"].empty() && o["image"][0].is_string())
                    a.image = o["image"][0];
                break;
            }
            if (a.id.empty() || a.name.empty() || !std::all_of(a.id.begin(), a.id.end(), digit))
                return std::nullopt;
            if (!a.image.starts_with("https://www.lidl.de/") &&
                !a.image.starts_with("https://imgproxy-retcat.assets.schwarz/"))
                a.image.clear();

            // Die Seitendaten sind eine Liste, in der Zahlen auf andere Einträge der Liste zeigen.
            const json data = json::parse(script("__NUXT_DATA__", 0), nullptr, false);
            const auto at = [&](const json& index) -> const json&
            {
                static const json none;
                return index.is_number_integer() && index.get<long>() >= 0 && size_t(index.get<long>()) < data.size()
                           ? data[size_t(index.get<long>())]
                           : none;
            };
            if (data.is_array())
                for (const json& o : data)
                {
                    if (o.is_string() && o.get_ref<const std::string&>().find("Nährwert") != std::string::npos && !a.per100)
                        a.per100 = nutritionIn(plainText(o.get<std::string>()));
                    if (!o.is_object() || !o.contains("erpNumber") || !o.contains("ians") || !o.contains("eans"))
                        continue;
                    const json& erp = at(o["erpNumber"]);
                    const std::string id = erp.is_string() ? erp.get<std::string>() : erp.dump();
                    if (id.size() < 8 || !a.id.starts_with(id))
                        continue; // anderer Artikel, zum Beispiel eine Empfehlung
                    a.id = id; // bei Varianten hängt an der ersten Nummer noch etwas dran
                    const auto list = [&](const char* key, size_t least, size_t most)
                    {
                        std::vector<std::string> values;
                        for (const json& i : at(o[key]))
                            if (const json& v = at(i); v.is_string())
                                if (const std::string s = v; s.size() >= least && s.size() <= most &&
                                                             std::all_of(s.begin(), s.end(), digit))
                                    values.push_back(s);
                        return values;
                    };
                    if (a.numbers.empty())
                        for (const std::string& s : list("ians", 4, 8))
                            a.numbers.push_back(std::stoi(s));
                    if (a.barcodes.empty())
                        a.barcodes = list("eans", 8, 13);
                }
            a.page = "https://www.lidl.de/p/p" + a.id;
        }
        catch (const std::exception&)
        {
            return std::nullopt; // Aufbau der Seite hat sich geändert
        }
        return a;
    }

    std::string germanIndexText(const GermanIndex& index)
    {
        json list = json::array();
        for (const GermanArticle& a : index.articles)
            list.push_back({{"artikelnummern", a.numbers}, {"name", a.name}, {"barcodes", a.barcodes}, {"id", a.id}, {"bild", a.image}});
        const json root{{"stand", index.date}, {"artikel", list}};
        return root.dump(1, ' ', false, json::error_handler_t::replace) + "\n";
    }

    GermanIndex readGermanIndex(const std::string& text)
    {
        GermanIndex out;
        const json root = json::parse(text, nullptr, false);
        if (!root.is_object())
            return out;
        try
        {
            out.date = root.at("stand");
            for (const json& o : root.at("artikel"))
                out.articles.push_back({o.at("artikelnummern"), o.at("id"), o.at("name"),
                                        "https://www.lidl.de/p/p" + o.at("id").get<std::string>(), o.at("bild"),
                                        o.at("barcodes"), {}});
        }
        catch (const std::exception&)
        {
            return {};
        }
        return out;
    }

    int lidlNumber(const std::string& field)
    {
        std::istringstream in(field);
        int out = 0;
        for (std::string word; in >> word;)
            if (word.size() >= 4 && word.size() <= 9 && std::all_of(word.begin(), word.end(), digit))
                out = std::stoi(word);
        return out;
    }
}
