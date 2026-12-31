#pragma once

#include <array>
#include <string>
#include <utility>
#include <vector>

#include "camera.h"

// Text im Kamerabild erkennen. Je System eine Datei in src/text.
namespace tagwerk {
	struct TextBox {
		std::string text;
		std::array<std::pair<float, float>, 4> corners;  // x und y in Bildpunkten: links oben, rechts oben, rechts unten, links unten, so wie man ihn liest
	};

	bool canReadText();  // false: Dieses System kann es noch nicht
	std::vector<TextBox> readText(const CameraImage& image);
}  // namespace tagwerk
