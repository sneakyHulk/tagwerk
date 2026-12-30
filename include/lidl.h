#pragma once

#include "core.h"

#include <map>
#include <optional>
#include <string>
#include <vector>

namespace tagwerk
{
    // Artikelnummern von Lidl. Deutschland und die Schweiz benutzen dieselben Nummern, beide Quellen ergänzen sich:
    // Schweiz: Ein Verzeichnis nennt zu jeder Nummer die Produktseite, dort stehen Name, Bild, Gewicht und manchmal
    // die Nährwerte. Deutschland: Die Nummer steht erst auf der Seite selbst, dafür meist mit Barcode. Der führt bei
    // Open Food Facts zu genau diesem Produkt.
    inline constexpr const char* kLidlIndexUrl = "https://sortiment.lidl.ch/sitemaps/de.xml";

    struct LidlEntry
    {
        std::string name, page, image;
    };
    using LidlIndex = std::map<int, LidlEntry>;

    LidlIndex parseLidlIndex(const std::string& xml);
    std::string lidlIndexText(const LidlIndex& index); // JSON für den Datenordner
    LidlIndex readLidlIndex(const std::string& json);

    struct LidlArticle
    {
        int number = 0;
        std::string name, plu;
        std::optional<Nutrition> per100;
        double grams = 0; // Gewicht laut Preisangabe, 0: unbekannt
        bool piece() const { return !plu.empty() && grams > 0 && grams <= 400; } // lose Backware
    };
    std::optional<LidlArticle> parseLidlPage(const std::string& html);

    inline constexpr const char* kGermanSitemapUrl = "https://www.lidl.de/p/export/DE/de/product_sitemap.xml.gz";

    struct GermanArticle
    {
        std::vector<int> numbers; // leer: Seite ohne kurze Artikelnummer
        std::string id, name, page, image;
        std::vector<std::string> barcodes;
        std::optional<Nutrition> per100; // nur bei Artikeln aus dem Online-Shop
    };
    struct GermanIndex
    {
        std::string date; // zuletzt vollständig abgeglichen, "2026-12-29"
        std::vector<GermanArticle> articles;
        const GermanArticle* find(int number) const;
    };
    std::vector<std::string> germanPages(const std::string& sitemap); // nur Artikel aus den Filialen
    std::string germanId(const std::string& page);                    // ".../p11001365" -> "11001365"
    std::optional<GermanArticle> parseGermanPage(const std::string& html);
    std::string germanIndexText(const GermanIndex& index);
    GermanIndex readGermanIndex(const std::string& json);

    // Artikelnummer aus dem Eingabefeld, 0: keine. Bei mehreren zählt die letzte.
    int lidlNumber(const std::string& field);
}
