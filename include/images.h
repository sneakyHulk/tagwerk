#pragma once

#include <cstdint>
#include <memory>
#include <vector>

#include "camera.h"

// Bilddateien lesen und schreiben. Je System eine Datei in src/images.
namespace tagwerk {
	// JPEG, PNG ... lesen, längste Seite höchstens maxSide; leer bei Fehler
	std::shared_ptr<const Frame> decodeImage(const std::vector<std::uint8_t>& bytes, int maxSide);
	// frame hat keine Lücken zwischen den Zeilen und ist nicht leer, sonst encodeFrame nehmen
	std::vector<std::uint8_t> encodeJpeg(const std::shared_ptr<const Frame>& frame, int maxSide);

	// Überall gleich, siehe src/images.cpp
	std::vector<std::uint8_t> encodeFrame(const std::shared_ptr<const Frame>& frame, int maxSide = 100000);  // ganzes Bild als JPEG, nie vergrößert
	std::vector<std::uint8_t> encodeSquare(const std::shared_ptr<const Frame>& frame);                       // mittleres Quadrat als JPEG
}  // namespace tagwerk
