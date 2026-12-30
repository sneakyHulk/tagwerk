// Ersatz für Systeme, die hier keine eigene Datei haben
#include "../providers.h"

namespace tagwerk::provider
{
    Http http() { return {}; }
}
