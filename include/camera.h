#pragma once

#include "scan.h"

#include <cstdint>
#include <string>
#include <vector>

namespace tagwerk
{
    struct CameraDevice
    {
        std::string id, name;
    };

    struct Frame
    {
        int width = 0, height = 0;
        std::vector<std::uint8_t> bgra;
    };

    // Kamera mit laufender Erkennung. Hier wird nichts gespeichert oder verschickt.
    // Diese Klasse selbst ist der Ersatz für Systeme ohne Kamera.
    class Camera
    {
    public:
        enum class State
        {
            Off,
            Asking, // das System fragt gerade nach der Erlaubnis
            Running,
            Denied,
            Failed
        };
        Camera() = default;
        virtual ~Camera() = default; // danach ist die Kamera sicher aus
        Camera(const Camera&) = delete;
        Camera& operator=(const Camera&) = delete;

        virtual bool available() const { return false; }
        virtual std::vector<CameraDevice> devices() { return {}; }
        virtual void start(const std::string& /*deviceId*/) {} // leer: Standardkamera
        virtual void stop() {}
        // Kassenzettel: nur Text lesen, dafür auch kleine Schrift und ohne Rechtschreibkorrektur
        virtual void setReceiptMode(bool /*on*/) {}
        virtual State state() const { return State::Off; }
        virtual bool takeFrame(Frame& /*out*/) { return false; } // true, wenn es ein neues Bild gibt
        virtual bool takeScan(Scan& /*out*/, Frame* /*picture*/ = nullptr) { return false; } // picture: Bild, auf dem es erkannt wurde
    };
}
