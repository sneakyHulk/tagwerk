#pragma once

#include <string>

namespace fett
{
    std::string newUuid(); // zufällig (Version 4), für alles, was neu angelegt wird
    // Aus dem Text berechnet (Version 5): Gleicher Text ergibt auf jedem Gerät dieselbe UUID.
    // Für Einträge aus der Zeit, als es noch keine UUIDs gab.
    std::string uuidFor(const std::string& text);
}
