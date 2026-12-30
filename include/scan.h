#pragma once

#include "core.h"

// Auswertung dessen, was die Kamera erkennt. Ohne Kamera und Netz, damit es testbar bleibt.
namespace tagwerk
{
    // Erkannter Text, Koordinaten 0..1 mit Ursprung oben links
    struct TextBox
    {
        std::string text;
        float x = 0, y = 0, w = 0, h = 0;
        float tilt = 0; // Steigung nach unten je Breite, bei schief gehaltenem Papier
    };

    struct Scan
    {
        std::string barcode;
        std::vector<TextBox> text;
        std::vector<std::string> labels; // Bildinhalt laut macOS, sicherste zuerst
    };

    // Nährwerttabelle: Werte je 100 g, nur wenn kcal und Eiweiß gefunden wurden und zusammenpassen
    std::optional<Nutrition> readLabel(const std::vector<TextBox>& text);
    // Größter Schriftzug auf der Packung als Vorschlag für den Namen
    std::string readHeadline(const std::vector<TextBox>& text);
    // Loses Lebensmittel, z. B. "banana" -> "Banane"; leer, wenn unbekannt
    std::string foodForLabels(const std::vector<std::string>& labels);

    struct Product
    {
        std::string name;
        std::optional<Nutrition> per100;
        double portion = 100;
        std::string imageUrl;
    };
    // Antwort von Open Food Facts; leer, wenn das Produkt dort fehlt
    std::optional<Product> parseProduct(const std::string& body);
    // Suche nach dem Namen. Nur Treffer mit Nährwerten; ob es dasselbe Produkt ist, muss ein Mensch entscheiden.
    std::string productSearchUrl(const std::string& name);
    std::string productUrl(const std::string& barcode);
    std::vector<Product> parseProductSearch(const std::string& body, const std::string& name = {});
    bool plausible(Nutrition n);
}
