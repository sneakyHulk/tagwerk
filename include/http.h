#pragma once

#include <atomic>
#include <functional>
#include <string>
#include <utility>
#include <vector>

namespace tagwerk {
	struct HttpRequest {
		std::string method = "GET", url;
		std::vector<std::pair<std::string, std::string>> headers = {};
		std::string body = {};
		std::string user = {}, password = {};  // leer: ohne Anmeldung
		bool follow = false;                   // Umleitungen folgen, nur ohne Anmeldung: Das Passwort bleibt beim eigenen Server
	};
	struct HttpAnswer {
		int status = 0;  // 0: keine Antwort
		std::string body = {}, etag = {}, error = {};
	};
	// Wartet auf die Antwort, wird aus mehreren Threads gleichzeitig benutzt. cancel bricht ab.
	using Http = std::function<HttpAnswer(const HttpRequest&, const std::atomic<bool>& cancel)>;
	Http createHttp();  // leer: kein Netzwerk. Je System eine Datei in src/http
}  // namespace tagwerk
