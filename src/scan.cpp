#include "scan.h"

#include <nlohmann/json.hpp>

#include <algorithm>
#include <format>
#include <cmath>
#include <regex>

using nlohmann::json;

namespace tagwerk
{
    namespace
    {
        std::string lowerAscii(std::string s)
        {
            for (char& c : s)
                if (c >= 'A' && c <= 'Z')
                    c = char(c - 'A' + 'a');
            return s;
        }

        bool contains(const std::string& s, std::initializer_list<const char*> words)
        {
            return std::any_of(words.begin(), words.end(),
                               [&](const char* w) { return s.find(w) != std::string::npos; });
        }

        double toNumber(std::string s)
        {
            std::replace(s.begin(), s.end(), ',', '.');
            double value = 0, place = 0;
            for (const char c : s) // unabhängig von der eingestellten Sprache
            {
                if (c == '.')
                    place = 1;
                else if (place > 0)
                    value += (c - '0') * (place /= 10);
                else
                    value = value * 10 + (c - '0');
            }
            return value;
        }

        // Text der Zeile rechts ab dem Stichwort, von links nach rechts
        std::string rowFrom(const std::vector<TextBox>& all, const TextBox& key)
        {
            std::vector<const TextBox*> row;
            const float middle = key.y + key.h / 2;
            for (const TextBox& b : all)
                if (b.x >= key.x - .001f && std::abs(b.y + b.h / 2 - middle) < .6f * std::max(key.h, b.h))
                    row.push_back(&b);
            std::sort(row.begin(), row.end(), [](auto* a, auto* b) { return a->x < b->x; });
            std::string out;
            for (const TextBox* b : row)
                out += b->text + " ";
            return lowerAscii(out);
        }

        std::optional<double> firstMatch(const std::string& s, const char* pattern)
        {
            std::smatch m;
            if (std::regex_search(s, m, std::regex(pattern)))
                return toNumber(m[1]);
            return std::nullopt;
        }

        std::optional<double> jsonNumber(const json& o, const char* key)
        {
            const auto it = o.find(key);
            if (it == o.end())
                return std::nullopt;
            if (it->is_number())
                return it->get<double>();
            if (it->is_string() && std::regex_match(it->get<std::string>(), std::regex("\\d+([.,]\\d+)?")))
                return toNumber(it->get<std::string>());
            return std::nullopt;
        }

    }

    bool plausible(Nutrition n)
    {
        // 1 g Eiweiß hat etwa 4 kcal, mehr Eiweiß als Kalorien geht also nicht.
        return n.kcal >= 0 && n.kcal <= 905 && n.protein >= 0 && n.protein <= 100 && n.protein * 4 <= n.kcal * 1.2 + 5;
    }

    std::optional<Nutrition> readLabel(const std::vector<TextBox>& text)
    {
        std::optional<double> kcal, protein;
        for (const TextBox& b : text)
        {
            const std::string s = lowerAscii(b.text);
            if (!protein && contains(s, {"eiweiß", "eiweiss", "protein"}))
                protein = firstMatch(rowFrom(text, b), "(\\d{1,3}(?:[.,]\\d{1,2})?)\\s*g?\\b");
            if (!kcal && contains(s, {"energie", "brennwert", "energy", "kcal"}))
            {
                const std::string row = rowFrom(text, b);
                kcal = firstMatch(row, "(\\d{1,3}(?:[.,]\\d)?)\\s*kcal");
                if (!kcal && row.find("kcal") != std::string::npos) // "kJ/kcal 264/63"
                    kcal = firstMatch(row, "\\d{1,4}\\s*/\\s*(\\d{1,3})\\b");
            }
        }
        if (!kcal || !protein || !plausible({*kcal, *protein}))
            return std::nullopt;
        return Nutrition{*kcal, *protein};
    }

    std::string readHeadline(const std::vector<TextBox>& text)
    {
        const TextBox* best = nullptr;
        for (const TextBox& b : text)
        {
            const auto letters = std::count_if(b.text.begin(), b.text.end(), [](char c)
                                               { return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z'); });
            const bool table = b.text.find_first_of("0123456789") != std::string::npos ||
                               contains(lowerAscii(b.text), {"hrwert", "energie", "brennwert", "eiwei"});
            if (!table && b.h > .05f && letters >= 3 && b.text.size() < 50 && (!best || b.h > best->h))
                best = &b;
        }
        return best ? best->text : "";
    }

    std::string foodForLabels(const std::vector<std::string>& labels)
    {
        static const std::pair<const char*, const char*> map[]{
            {"banana", "Banane"},
            {"apple", "Apfel"},
            {"broccoli", "Brokkoli"},
            {"egg", "Ei"},
            {"fried_egg", "Ei"},
            {"scrambled_eggs", "Ei"},
            {"salmon", "Lachsfilet"},
            {"tuna", "Thunfisch (eigener Saft)"},
            {"potato", "Kartoffeln"},
            {"white_bread", "Vollkornbrot"},
            {"bread", "Vollkornbrot"},
            {"rice", "Reis (trocken)"},
            {"spaghetti", "Vollkornnudeln (trocken)"},
            {"pasta", "Vollkornnudeln (trocken)"},
            {"tortilla", "Wrap"},
            {"almond", "Nüsse"},
            {"peanut", "Nüsse"},
            {"nut", "Nüsse"},
            {"oatmeal", "Haferflocken"},
            {"yogurt", "Skyr"},
            {"grilled_chicken", "Hähnchenbrust (roh)"},
            {"green_beans", "Gemischtes Gemüse"},
            {"salad", "Salat"},
        };
        for (const std::string& label : labels)
            for (const auto& [id, food] : map)
                if (label == id)
                    return food;
        return {};
    }

    static Product productFrom(const json& p)
    {
        const auto str = [&](const char* key)
        { return p.contains(key) && p[key].is_string() ? p[key].get<std::string>() : std::string(); };

        Product out;
        out.name = str("product_name_de");
        if (out.name.empty())
            out.name = str("product_name");
        std::string brand = str("brands");
        brand = brand.substr(0, brand.find(','));
        if (!brand.empty() && lowerAscii(out.name).find(lowerAscii(brand)) == std::string::npos)
            out.name = out.name.empty() ? brand : brand + " " + out.name;
        // Nur Bilder vom Bilderserver der Datenbank laden
        if (const std::string url = str("image_front_small_url");
            url.starts_with("https://images.openfoodfacts.org/"))
            out.imageUrl = url;
        if (const auto portion = jsonNumber(p, "serving_quantity"); portion && *portion >= 1 && *portion <= 2000)
            out.portion = *portion;
        if (p.contains("nutriments") && p["nutriments"].is_object())
        {
            const json& n = p["nutriments"];
            auto kcal = jsonNumber(n, "energy-kcal_100g");
            if (!kcal)
                if (const auto kj = jsonNumber(n, "energy_100g"))
                    kcal = *kj / 4.184;
            const auto protein = jsonNumber(n, "proteins_100g");
            if (kcal && protein && plausible({*kcal, *protein}))
                out.per100 = Nutrition{*kcal, *protein};
        }
        return out;
    }

    std::optional<Product> parseProduct(const std::string& body)
    {
        const json root = json::parse(body, nullptr, false);
        if (!root.is_object() || !root.contains("product") || !root["product"].is_object())
            return std::nullopt;
        return productFrom(root["product"]);
    }

    std::vector<Product> parseProductSearch(const std::string& body, const std::string& name)
    {
        std::vector<Product> out;
        const json root = json::parse(body, nullptr, false);
        if (!root.is_object() || !root.contains("hits") || !root["hits"].is_array())
            return out;
        for (const json& hit : root["hits"])
            if (hit.is_object())
                if (Product p = productFrom(hit); p.per100 && p.per100->kcal > 0 && !p.name.empty() &&
                    std::none_of(out.begin(), out.end(), [&](const Product& o)
                                 { return o.name == p.name && std::abs(o.per100->kcal - p.per100->kcal) < 1; }))
                    out.push_back(std::move(p));
        std::stable_partition(out.begin(), out.end(), [&](const Product& p) { return foldText(p.name) == foldText(name); });
        if (out.size() > 5)
            out.resize(5);
        return out;
    }

    std::string productUrl(const std::string& barcode)
    {
        return "https://world.openfoodfacts.org/api/v2/product/" + barcode +
               ".json?fields=product_name,product_name_de,brands,nutriments,serving_quantity,image_front_small_url";
    }

    std::string productSearchUrl(const std::string& name)
    {
        std::string query;
        for (const char c : name)
            // Satzzeichen hätten in der Suche eine eigene Bedeutung
            query += static_cast<unsigned char>(c) >= 128 ? std::format("%{:02X}", static_cast<unsigned char>(c))
                     : std::isalnum(static_cast<unsigned char>(c)) ? std::string(1, c)
                                                                   : "%20";
        return "https://search.openfoodfacts.org/search?page_size=30&langs=de&fields=product_name,product_name_de,nutriments&q=" +
               query + "%20nutriments.energy-kcal_100g:%5B1%20TO%20905%5D"; // nur Treffer mit Nährwerten
    }
}
