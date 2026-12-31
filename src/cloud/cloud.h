#pragma once

#include <atomic>
#include <map>
#include <memory>
#include <optional>
#include <set>
#include <string>

#include "http.h"
#include "sync.h"

namespace tagwerk::cloud {
	// Speicher auf dem Server. Ordner: "v2" mit den Tabellen als "essen.json" ..., "bilder"
	class Storage {
	   public:
		virtual ~Storage() = default;
		// Dateiname -> Stand. Leer (nullopt): Fehler, steht in failed.
		virtual std::optional<std::map<std::string, std::string>> list(const std::string& folder, std::set<std::string>* folders = nullptr) = 0;
		virtual HttpAnswer get(const std::string& folder, const std::string& name) = 0;
		// state leer: nur anlegen, nichts überschreiben. 412: ein anderes Gerät war schneller, danach neu auflisten
		virtual HttpAnswer put(const std::string& folder, const std::string& name, const std::string& content, const std::string& state) = 0;

		HttpAnswer failed = {};
	};

	// Was vom Server schon bekannt ist, bleibt bis zum Beenden der App. So wird jedes Mal nur Neues geholt.
	struct Memory {
		virtual ~Memory() = default;
	};

	std::unique_ptr<Storage> pocketbase(const CloudAccount& account, const std::string& token, const Http& http, const std::atomic<bool>& cancel, std::shared_ptr<Memory>& memory);
	// Die Factory: passend zum Zugang
	std::unique_ptr<Storage> create(const CloudAccount& account, const std::string& token, const Http& http, const std::atomic<bool>& cancel, std::shared_ptr<Memory>& memory);
}  // namespace tagwerk::cloud
