#pragma once

#include "scan.h"

#include <array>
#include <map>

// Mensa Garching: Speiseplan aus der offenen eat-api der TUM-Entwicklergruppe, geschätzte Nährwerte, Kassenzettel
namespace tagwerk
{
    inline constexpr std::array<const char*, 3> kMensaGroups{"Studierende", "Bedienstete", "Gäste"};

    struct MensaPrice
    {
        double base = 0;   // fester Teil in Euro
        double per100 = 0; // Euro je 100 g, 0: Festpreis
    };

    struct MensaDish
    {
        std::string name;
        std::string type;                     // "Pasta", "Grill", "Beilage" ...
        std::array<MensaPrice, 3> prices{};   // Reihenfolge wie kMensaGroups
        double priceFor(double grams, int group) const;
    };

    using MensaMenu = std::map<Date, std::vector<MensaDish>>;

    std::string mensaWeek(Date date); // "2026/51", Kalenderwoche nach ISO
    std::string mensaUrl(const std::string& week);
    std::optional<MensaMenu> parseMensa(const std::string& json); // leer, wenn es kein Speiseplan ist
    const std::vector<MensaDish>& mensaSides(); // stehen nicht im Speiseplan

    // Der Speiseplan enthält keine Nährwerte: grobe Schätzung nach Name und Art, dazu eine übliche Menge
    struct MensaGuess
    {
        double kcal100, protein100, grams;
    };
    MensaGuess guessMensa(const MensaDish& dish);

    struct MensaPortion
    {
        MensaDish dish;
        double grams = 0;
        double kcal100 = 0, protein100 = 0;
        bool edited = false; // Nährwerte selbst eingetragen
    };
    // Rechnet aus dem bezahlten Preis zurück, wie viel es war. Mehrere Gerichte behalten ihr Verhältnis.
    bool scaleToPrice(std::vector<MensaPortion>& plate, double paid, int group);

    struct MensaItem
    {
        std::string name;
        double price = 0;
        double grams = 0; // nur wenn das Gewicht auf dem Zettel steht
    };
    struct MensaReceipt
    {
        std::vector<MensaItem> items;
        double total = 0;
    };
    MensaReceipt readMensaReceipt(const std::vector<TextBox>& text);
    // Passendes Gericht zu einem Zettelnamen, auch über die Art ("Pasta"). -1: keins
    int suggestMensa(const std::string& receiptName, const std::vector<MensaDish>& dishes);
}
