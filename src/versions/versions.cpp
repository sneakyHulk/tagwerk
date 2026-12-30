#include "versions.h"

#include "core.h"
#include "log.h"
#include "steps.h"

#include <algorithm>
#include <array>
#include <filesystem>
#include <format>
#include <fstream>
#include <iterator>
#include <optional>

namespace tagwerk
{
    namespace
    {
        namespace fs = std::filesystem;

        // Der erste Schritt führt von Version 1 zu 2, der nächste von 2 zu 3 ...
        constexpr std::array kSteps{&versions::toV2};

        // Version 1 lag ohne eigenen Ordner direkt im Datenordner.
        constexpr std::array kFirst{"gewicht.json",   "bauchumfang.json", "essen.json",      "training.json",
                                    "sport.json",     "sportarten.json",  "uebungen.json",   "uebungsablauf.json",
                                    "sessions.json",  "mahlzeiten.json",  "mensa.json",      "lebensmittel.json",
                                    "kassenzettel.json", "einstellungen.json"};

        std::optional<std::string> readAll(const fs::path& path)
        {
            std::ifstream in(path, std::ios::binary);
            std::string text{std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>()};
            return in ? std::optional(text) : std::nullopt;
        }

        std::string failed(const std::string& what)
        {
            logLine("Datenversion: " + what);
            return what + " Bis dahin wird nichts gespeichert, deine Daten sind unverändert. ";
        }
    }

    int dataVersion() { return int(kSteps.size()) + 1; }

    std::string versionName(int version) { return "v" + std::to_string(version); }

    int versionOf(const std::string& name)
    {
        if (name.size() < 2 || name.size() > 6 || name[0] != 'v' || name[1] == '0' ||
            !std::all_of(name.begin() + 1, name.end(), [](char c) { return c >= '0' && c <= '9'; }))
            return 0;
        return std::stoi(name.substr(1));
    }

    Files convertFiles(Files files, int from)
    {
        if (from >= dataVersion())
            return files;
        versions::Documents documents;
        for (const auto& [name, text] : files)
            if (versions::Json j = versions::Json::parse(text, nullptr, false); !j.is_discarded())
                documents[name] = std::move(j);
            else
                logLine(name + " ist nicht lesbar und wird nicht umgewandelt");
        for (size_t i = size_t(std::max(from, 1)) - 1; i < kSteps.size(); ++i)
            kSteps[i](documents);
        // Nicht lesbare bleiben, wie sie sind, das Laden meldet sie.
        for (const auto& [name, j] : documents)
            files[name] = j.dump(2, ' ', false, versions::Json::error_handler_t::replace) + "\n";
        return files;
    }

    std::string prepareData(const std::string& data)
    {
        std::error_code ec;
        const fs::path folder(data);
        int newest = 0;
        const auto look = [&]
        {
            for (const auto& entry : fs::directory_iterator(folder, ec))
                if (entry.is_directory(ec))
                    newest = std::max(newest, versionOf(entry.path().filename().string()));
        };
        look();
        if (newest > dataVersion())
            return failed("Diese Daten hat schon eine neuere Version der App (" + versionName(newest) + "). Bitte aktualisiere die App.");
        if (newest == dataVersion())
            return {};

        // Version 1 in ihren eigenen Ordner schieben, der Inhalt bleibt Byte für Byte gleich
        if (newest <= 1)
            for (const char* name : kFirst)
            {
                const fs::path from = folder / name, to = folder / versionName(1) / name;
                if (!fs::exists(from, ec) || fs::exists(to, ec))
                    continue;
                fs::create_directories(to.parent_path(), ec);
                fs::rename(from, to, ec);
                if (ec)
                    return failed(std::string(name) + " konnte nicht in den Ordner v1 verschoben werden.");
                newest = 1;
            }
        if (newest == 0)
            return {}; // noch gar keine Daten

        const fs::path source = folder / versionName(newest), target = folder / versionName(dataVersion());
        Files files;
        for (const auto& entry : fs::directory_iterator(source, ec))
            if (entry.path().extension() == ".json")
            {
                const auto text = readAll(entry.path());
                if (!text)
                    return failed(entry.path().filename().string() + " konnte nicht gelesen werden.");
                files[entry.path().filename().string()] = *text;
            }
        if (ec)
            return failed("Der Ordner " + source.string() + " konnte nicht gelesen werden.");
        try
        {
            files = convertFiles(std::move(files), newest);
        }
        catch (const std::exception& e)
        {
            return failed(std::string("Die Daten konnten nicht umgewandelt werden (") + e.what() + ").");
        }
        // Erst vollständig daneben schreiben, dann umbenennen: Der neue Ordner ist ganz da oder gar nicht.
        const fs::path draft = folder / (versionName(dataVersion()) + ".neu");
        fs::remove_all(draft, ec);
        fs::create_directories(draft, ec);
        for (const auto& [name, text] : files)
        {
            std::ofstream out(draft / name, std::ios::binary);
            out << text;
            out.close();
            if (!out || readAll(draft / name) != text)
            {
                fs::remove_all(draft, ec);
                return failed(name + " konnte nicht umgewandelt gespeichert werden.");
            }
        }
        fs::rename(draft, target, ec);
        if (ec)
            return failed("Der Ordner " + target.string() + " konnte nicht angelegt werden.");
        logLine(std::format("Daten umgewandelt: {} nach {}, {} Dateien", versionName(newest), versionName(dataVersion()), files.size()));
        return {};
    }
}
