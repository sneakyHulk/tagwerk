#pragma once

#include "camera.h"
#include "http.h"
#include "sound.h"
#include "sync.h"

#include <cstdint>
#include <memory>
#include <optional>
#include <string>
#include <vector>

namespace fett
{
    // Alles, was vom Betriebssystem abhängt. Der Rest der App ist überall derselbe Code.
    //
    // Umgesetzt wird es in src/platform: ein Ordner je Aufgabe, darin eine Datei je System.
    // Was ein System nicht hat, bleibt einfach weg, dann gilt der Ersatz.
    class Platform
    {
    public:
        virtual ~Platform() = default;

        virtual std::string device() const { return "Fett"; } // so heißt die App in den Nextcloud-Einstellungen
        virtual Http http() { return {}; }                     // leer: kein Netzwerk
        virtual void openBrowser(const std::string& /*url*/) {}

        // Passwörter im sicheren Speicher des Systems
        virtual bool saveSecret(const std::string& /*key*/, const std::string& /*secret*/) { return false; }
        virtual std::optional<std::string> loadSecret(const std::string& /*key*/) { return std::nullopt; }
        virtual void removeSecret(const std::string& /*key*/) {}

        virtual std::unique_ptr<Camera> camera() { return std::make_unique<Camera>(); }
        virtual bool playSound(Sound) { return false; } // kehrt sofort zurück. False: kein Ton

        // Bilddatei (JPEG, PNG ...) lesen, längste Seite höchstens maxSide; leer bei Fehler
        virtual Frame decodeImage(const std::vector<std::uint8_t>& /*bytes*/, int /*maxSide*/) { return {}; }
        virtual Scan scanImageFile(const std::string& /*path*/, bool /*receipt*/ = false) { return {}; }

        std::vector<std::uint8_t> encodeFrame(const Frame& frame, int maxSide = 1600); // ganzes Bild als JPEG
        std::vector<std::uint8_t> encodeSquare(const Frame& frame);                    // mittleres Quadrat als JPEG

    protected:
        // frame ist geprüft und hat keine Lücken zwischen den Zeilen
        virtual std::vector<std::uint8_t> encodeJpeg(const Frame& /*frame*/, int /*maxSide*/) { return {}; }
    };

    // Die Factory für das System, für das gebaut wurde
    std::shared_ptr<Platform> createPlatform();

    CloudHooks cloudHooks(const std::shared_ptr<Platform>& platform); // was der Abgleich vom System braucht
}
