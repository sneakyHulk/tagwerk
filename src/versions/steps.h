#pragma once

#include <map>
#include <string>

#include <nlohmann/json.hpp>

// Je Version eine Datei mit dem Schritt von der Version davor
namespace tagwerk::versions
{
    using Json = nlohmann::ordered_json;
    using Documents = std::map<std::string, Json>; // Dateiname -> Inhalt

    void toV2(Documents& files);
}
