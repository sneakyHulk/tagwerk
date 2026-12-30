#pragma once

#include "core.h"

#include <functional>
#include <string>
#include <string_view>
#include <vector>

// Amtliche Nährwerttabellen. In data/naehrwerte liegen die unveränderten Originaldateien, gesucht wird auf dem Mac.
namespace tagwerk
{
    using FoodTable = std::vector<Food>; // nur Name, kcal und Eiweiß je 100 g

    // Schweizer Nährwertdatenbank: eine Abfrage für die Kalorien, eine für das Eiweiß
    extern const char* const kSwissKcalUrl;
    extern const char* const kSwissProteinUrl;
    // Leer, wenn eine der Antworten nicht lesbar ist
    FoodTable parseSwissTable(const std::string& kcal, const std::string& protein);

    // Bundeslebensmittelschlüssel: Auf der Seite steht der Link zur Zip-Datei, darin liegt eine Excel-Tabelle.
    extern const char* const kBlsPageUrl;
    std::string blsFileUrl(const std::string& page);     // leer, wenn kein Link zu blsdb.de da ist
    std::string blsFileName(const std::string& fileUrl); // "BLS_4_0_2025_DE.zip"
    using Inflate = std::function<std::string(std::string_view)>;
    FoodTable parseBls(const std::string& zip, const Inflate& inflate); // leer, wenn etwas nicht lesbar ist

    // Welche Namen passen, die besten zuerst
    std::vector<size_t> rankNames(const std::vector<std::string>& names, const std::string& wanted, size_t most);
    // Beste Treffer zuerst: "Eier" findet "Hühnerei, ganz, roh", "Hähnchenbrust" findet "Poulet, Brust".
    std::vector<Food> searchTable(const FoodTable& table, const std::string& name, size_t most = 6);
}
