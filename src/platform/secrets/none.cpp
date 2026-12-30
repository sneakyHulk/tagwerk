// Ersatz für Systeme, die hier keine eigene Datei haben
#include "../providers.h"

namespace tagwerk::provider
{
    bool saveSecret(const std::string&, const std::string&) { return false; }
    std::optional<std::string> loadSecret(const std::string&) { return std::nullopt; }
    void removeSecret(const std::string&) {}
}
