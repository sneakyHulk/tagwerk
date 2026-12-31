#pragma once

#include <optional>
#include <string>

// Passwörter im sicheren Speicher des Systems. Je System eine Datei in src/secrets.
namespace tagwerk {
	bool saveSecret(const std::string& key, const std::string& secret);
	std::optional<std::string> loadSecret(const std::string& key);
	void removeSecret(const std::string& key);
}  // namespace tagwerk
