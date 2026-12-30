// Ersatz für Systeme, die hier keine eigene Datei haben
#include "../providers.h"

namespace tagwerk::provider
{
    std::unique_ptr<Camera> camera() { return std::make_unique<Camera>(); }
    Scan scanImageFile(const std::string&, bool) { return {}; }
}
