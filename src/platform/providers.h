#pragma once

#include "platform.h"

// Ein Ordner je Aufgabe, darin eine Datei je System: camera/mac.mm, camera/android.cpp ...
// Fehlt die Datei für ein System, nimmt CMake none.cpp aus demselben Ordner.
// Was die Funktionen tun sollen, steht bei Platform in platform.h.
namespace fett::provider
{
    // camera/
    std::unique_ptr<Camera> camera();
    Scan scanImageFile(const std::string& path, bool receipt);

    // http/
    Http http();

    // images/
    Frame decodeImage(const std::vector<std::uint8_t>& bytes, int maxSide);
    std::vector<std::uint8_t> encodeJpeg(const Frame& frame, int maxSide);

    // secrets/
    bool saveSecret(const std::string& key, const std::string& secret);
    std::optional<std::string> loadSecret(const std::string& key);
    void removeSecret(const std::string& key);

    // sound/
    bool playSound(Sound sound);

    // system/
    std::string device();
    void openBrowser(const std::string& url);
}
