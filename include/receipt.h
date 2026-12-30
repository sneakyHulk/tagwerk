#pragma once

#include "scan.h"

// Kassenzettel lesen: aus erkanntem Text werden Artikelzeilen.
namespace tagwerk
{
    struct ReceiptItem
    {
        std::string name; // wie auf dem Zettel, z. B. "Skyr Natur 500g"
        double price = 0;
    };

    // Erkannte Texte zu Zeilen zusammensetzen, von oben nach unten
    std::vector<std::string> textLines(const std::vector<TextBox>& text);

    // Artikel eines Bildes von oben nach unten, ohne Pfand, Rabatte, Summen und Zahlungszeilen
    std::vector<ReceiptItem> readReceipt(const std::vector<TextBox>& text);

    // Sammelt über viele Bilder hinweg. Lange Zettel kann man so Stück für Stück zeigen, Lesefehler
    // einzelner Bilder fallen heraus.
    class ReceiptCollector
    {
    public:
        void add(const std::vector<ReceiptItem>& items);
        std::vector<ReceiptItem> items() const; // nur mehrfach gesehene
        void clear() { m_rows.clear(); }

    private:
        struct Row
        {
            double price = 0;
            int hits = 0;
            std::vector<std::pair<std::string, int>> names; // Lesarten mit Häufigkeit
        };
        std::vector<Row> m_rows;
    };

    // Vorschlag für einen Zettelnamen: "Bio Bananen" -> "Banane". Leer, wenn nichts passt.
    std::string suggestFood(const std::string& receiptName, const std::vector<Food>& foods);
}
