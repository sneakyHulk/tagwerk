#pragma once

#include <nlohmann/json.hpp>
#include <string>
#include <vector>

namespace tagwerk {
	// Woran man jeden Eintrag einer Liste wiedererkennt, in ihrer Reihenfolge. Jeder Schlüssel kommt nur einmal vor.
	std::vector<std::string> entryKeys(const nlohmann::ordered_json& list);
}  // namespace tagwerk
