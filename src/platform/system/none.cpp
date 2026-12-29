// Ersatz für Systeme, die hier keine eigene Datei haben
#include "../providers.h"

namespace fett::provider
{
    std::string device() { return "Fett"; }
    void openBrowser(const std::string&) {}
}
