// Ersatz für Systeme, die hier keine eigene Datei haben, zurzeit auch Android
#include "text.h"

namespace tagwerk {
	bool canReadText() { return false; }
	std::vector<TextBox> readText(const CameraImage&) { return {}; }
}  // namespace tagwerk
