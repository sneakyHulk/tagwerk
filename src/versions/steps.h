#pragma once

#include <map>
#include <nlohmann/json.hpp>
#include <string>

// Je Version eine Datei mit dem Schritt von der Version davor
namespace tagwerk::versions {
	using Json = nlohmann::ordered_json;
	using Documents = std::map<std::string, Json>;  // Dateiname -> Inhalt

	void toV2(Documents& files);
}  // namespace tagwerk::versions
