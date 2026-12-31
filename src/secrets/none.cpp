// Ersatz für Systeme, die hier keine eigene Datei haben
#include "secrets.h"

namespace tagwerk {
	bool saveSecret(const std::string&, const std::string&) { return false; }
	std::optional<std::string> loadSecret(const std::string&) { return std::nullopt; }
	void removeSecret(const std::string&) {}
}  // namespace tagwerk
