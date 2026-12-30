#pragma once

#include "lidl.h"

#include <cstdint>
#include <string>
#include <vector>

// Bilder zu einem Namen suchen, bei mehreren Anbietern. Welches passt, entscheidet der Mensch.
namespace tagwerk
{
    enum class PictureSource { LidlSwiss, LidlGermany, OpenFoodFacts, Wikipedia, Openverse };
    inline constexpr int kPictureSources = 5;

    struct PictureHit
    {
        std::string name, url;
        PictureSource from = PictureSource::LidlSwiss;
    };

    // Lidl: aus den Verzeichnissen im Datenordner, ohne Abfrage
    std::vector<PictureHit> lidlPictures(const LidlIndex& index, const std::string& name);
    std::vector<PictureHit> lidlPictures(const GermanIndex& index, const std::string& name);

    // Das graue Bild "Bild folgt", das Lidl für Artikel ohne Foto schickt
    bool isPlaceholder(const std::vector<std::uint8_t>& bytes);

    // Die anderen: Adresse der Suche (leer bei Lidl) und Lesen der Antwort. Nur Bilder vom Bilderserver des Anbieters.
    std::string pictureSearchUrl(PictureSource source, const std::string& name);
    std::vector<PictureHit> parsePictures(PictureSource source, const std::string& body);
}
