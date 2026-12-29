// Ersatz für Systeme, die hier keine eigene Datei haben
#include "../providers.h"

namespace fett::provider
{
    Http http() { return {}; }
}
