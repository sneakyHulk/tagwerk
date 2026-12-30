// Ersatz für Systeme, die hier keine eigene Datei haben
#include "../providers.h"

namespace tagwerk::provider
{
    Frame decodeImage(const std::vector<std::uint8_t>&, int) { return {}; }
    std::vector<std::uint8_t> encodeJpeg(const Frame&, int) { return {}; }
}
