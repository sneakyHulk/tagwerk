// Ersatz für Systeme, die hier keine eigene Datei haben
#include "images.h"

namespace tagwerk {
	std::shared_ptr<const Frame> decodeImage(const std::vector<std::uint8_t>&, int) { return {}; }
	std::vector<std::uint8_t> encodeJpeg(const std::shared_ptr<const Frame>&, int) { return {}; }
}  // namespace tagwerk
