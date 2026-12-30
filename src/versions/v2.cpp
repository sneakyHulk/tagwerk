#include "steps.h"

#include "core.h"
#include "uuid.h"

#include <set>
#include <utility>

// Version 2: Lebensmittel, Mahlzeiten, Übungen, Sessions und Sportarten bekommen eine UUID, und Verweise darauf auch.
namespace tagwerk::versions
{
    namespace
    {
        using Known = std::map<std::string, std::string>; // "uebung|Plank" -> UUID

        void link(Json& j, const Known& known)
        {
            if (j.is_object())
                for (const std::string field : {"lebensmittel", "uebung", "session", "sportart"})
                    if (const auto it = j.find(field); it != j.end() && it->is_string() && !j.contains(field + "_uuid"))
                        if (const auto id = known.find(entryKey(field, it->get<std::string>())); id != known.end())
                            j[field + "_uuid"] = id->second;
            if (j.is_structured())
                for (Json& x : j)
                    link(x, known);
        }
    }

    void toV2(Documents& files)
    {
        static constexpr std::pair<const char*, const char*> kinds[]{{"lebensmittel.json", "lebensmittel"},
                                                                     {"mahlzeiten.json", "mahlzeit"},
                                                                     {"uebungen.json", "uebung"},
                                                                     {"sessions.json", "session"},
                                                                     {"sportarten.json", "sportart"}};
        Known known;
        for (const auto& [name, kind] : kinds)
        {
            const auto file = files.find(name);
            if (file == files.end() || !file->second.is_array())
                continue;
            std::set<std::string> used;
            for (Json& o : file->second)
            {
                if (!o.is_object() || !o.contains("name") || !o["name"].is_string())
                    continue;
                const std::string key = entryKey(kind, o["name"].get<std::string>());
                std::string uuid = o.contains("uuid") && o["uuid"].is_string() ? o["uuid"].get<std::string>() : "";
                // Aus dem Namen berechnet, damit jedes Gerät auf dieselbe kommt
                for (int i = 1; uuid.empty() || !used.insert(uuid).second; ++i)
                    uuid = uuidFor(key + (i > 1 ? "#" + std::to_string(i) : ""));
                o["uuid"] = uuid;
                known.try_emplace(key, uuid);
            }
        }
        if (const auto file = files.find("sessions.json"); file != files.end() && file->second.is_array())
            for (Json& o : file->second)
                if (o.is_object() && o.contains("uebungen") && o["uebungen"].is_array())
                    for (Json& e : o["uebungen"])
                        if (e.is_string())
                            e = Json{{"uebung", e.get<std::string>()}};
        for (auto& [name, content] : files)
            link(content, known);
    }
}
