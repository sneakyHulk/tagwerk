#include <algorithm>
#include <cmath>
#include <format>
#include <nlohmann/json.hpp>
#include <vector>

#include "../entries.h"
#include "cloud.h"

// PocketBase mit unseren Skripten (packaging/server). Jeder Eintrag hat dort seinen eigenen Stand.
//   v2:essen            die Tabelle selbst. Ohne sie gilt die Tabelle als nicht vorhanden, auch eine leere Liste hat sie.
//                       Bei den Einstellungen steht der Inhalt gleich darin.
//   v2:essen:<Eintrag>  ein Eintrag: "data" wie in der Datei, "position" für die Reihenfolge
//   image:<Dateiname>   zu diesem Namen gibt es ein Bild
namespace tagwerk::cloud {
	namespace {
		using ordered = nlohmann::ordered_json;

		struct Doc {
			std::string rev;
			ordered data;  // null: keine Daten
			double position = 0;
		};
		struct Known : Memory {
			long long last = 0;  // bis hierhin sind alle Änderungen bekannt
			std::map<std::string, Doc> docs;
		};

		bool same(const ordered& a, const ordered& b) { return nlohmann::json(a) == nlohmann::json(b); }

		std::string text(const ordered& o, const char* field) {
			const auto it = o.is_object() ? o.find(field) : o.end();
			return it != o.end() && it->is_string() ? it->get<std::string>() : "";
		}

		// Behält so viele Positionen wie möglich, damit ein Eintrag in der Mitte nicht alle dahinter ändert.
		// Leer (nullopt) heißt: neuer Eintrag.
		std::vector<double> placed(const std::vector<std::optional<double>>& old) {
			const size_t n = old.size();
			// Längste aufsteigende Folge: ends[k] ist das kleinste Ende einer Folge der Länge k + 1
			std::vector<size_t> ends, before(n, n);
			for (size_t i = 0; i < n; ++i) {
				if (!old[i]) continue;
				const auto at = std::lower_bound(ends.begin(), ends.end(), *old[i], [&](size_t k, double v) { return *old[k] < v; });
				if (at != ends.begin()) before[i] = *std::prev(at);
				if (at == ends.end())
					ends.push_back(i);
				else
					*at = i;
			}
			std::vector<bool> keep(n);
			for (size_t i = ends.empty() ? n : ends.back(); i != n; i = before[i]) keep[i] = true;

			std::vector<double> out(n);
			for (size_t i = 0; i < n;) {
				if (keep[i]) {
					out[i] = *old[i];
					++i;
					continue;
				}
				size_t end = i;
				while (end < n && !keep[end]) ++end;
				const double count = double(end - i);
				const double from = i ? out[i - 1] : end < n ? *old[end] - count - 1 : 0;
				const double step = end < n ? (*old[end] - from) / (count + 1) : 1;
				for (size_t k = i; k < end; ++k) out[k] = from + step * double(k - i + 1);
				i = end;
			}
			for (size_t i = 1; i < n; ++i)
				if (!(out[i] - out[i - 1] > 1e-6))  // kein Platz mehr dazwischen: einmal alles neu
				{
					for (size_t k = 0; k < n; ++k) out[k] = double(k + 1);
					break;
				}
			return out;
		}

		class PocketBase : public Storage {
		   public:
			PocketBase(const CloudAccount& account, const std::string& token, const Http& http, const std::atomic<bool>& cancel, std::shared_ptr<Memory>& memory)
			    : m_root(account.server + "/api/tagwerk"), m_token(token), m_device(account.device), m_http(http), m_cancel(cancel) {
				m_known = std::dynamic_pointer_cast<Known>(memory);
				if (!m_known) memory = m_known = std::make_shared<Known>();
			}

			std::optional<std::map<std::string, std::string>> list(const std::string& folder, std::set<std::string>* folders) override {
				if (m_ask && !refresh()) return std::nullopt;
				std::map<std::string, std::string> out;
				for (const auto& [id, doc] : m_known->docs) {
					const size_t a = id.find(':');
					if (a == std::string::npos) continue;
					const std::string first = id.substr(0, a), rest = id.substr(a + 1);
					if (first == "image") {
						if (folder == "bilder") out[rest] = doc.rev;
						continue;
					}
					if (folders) folders->insert(first);
					if (first == folder && rest.find(':') == std::string::npos) out[rest + ".json"] = stateOf(id);
				}
				return out;
			}

			HttpAnswer get(const std::string& folder, const std::string& name) override {
				if (folder == "bilder") return send("GET", "/images/" + urlPart(name));
				const std::string table = tableOf(folder, name);
				const auto it = m_known->docs.find(table);
				if (it == m_known->docs.end()) return {404};
				if (!it->second.data.is_null()) return {200, it->second.data.dump(2)};
				std::vector<const Doc*> rows;
				each(table, [&](const std::string&, const Doc& d) { rows.push_back(&d); });
				std::stable_sort(rows.begin(), rows.end(), [](const Doc* x, const Doc* y) { return x->position < y->position; });
				ordered all = ordered::array();
				for (const Doc* d : rows) all.push_back(d->data);
				return {200, all.dump(2)};
			}

			HttpAnswer put(const std::string& folder, const std::string& name, const std::string& content, const std::string& state) override {
				return folder == "bilder" ? putImage(name, content, state) : putTable(tableOf(folder, name), content, state);
			}

		   private:
			static std::string tableOf(const std::string& folder, const std::string& name) { return folder + ":" + name.substr(0, name.rfind(".json")); }

			template <class F>
			void each(const std::string& table, F&& f) const {
				const std::string start = table + ":";
				for (auto it = m_known->docs.lower_bound(start); it != m_known->docs.end() && it->first.starts_with(start); ++it) f(it->first, it->second);
			}

			// Ändert sich, sobald sich irgendein Eintrag der Tabelle ändert
			std::string stateOf(const std::string& table) const {
				const auto it = m_known->docs.find(table);
				if (it == m_known->docs.end()) return "";
				unsigned long long h = 14695981039346656037ULL;  // FNV-1a
				const auto add = [&](const std::string& s) {
					for (const unsigned char c : s + '\n') h = (h ^ c) * 1099511628211ULL;
				};
				add(it->second.rev);
				each(table, [&](const std::string& id, const Doc& d) {
					add(id);
					add(d.rev);
				});
				return std::format("{:016x}", h);
			}

			// Holt alles, was sich seit dem letzten Mal geändert hat
			bool refresh() {
				for (bool more = true; more;) {
					const HttpAnswer a = send("GET", std::format("/changes?since={}", m_known->last));
					const ordered j = a.status == 200 ? ordered::parse(a.body, nullptr, false) : ordered();
					const auto until = j.is_object() ? j.find("last") : j.end();
					if (!j.is_object() || until == j.end() || !until->is_number_integer() || !j.contains("entries") || !j["entries"].is_array()) {
						failed = a.status == 200 ? HttpAnswer{0, "", "", "Die Antwort war nicht lesbar"} : a;
						return false;
					}
					if (j.value("all", false))  // dort wurde eine Sicherung eingespielt
						m_known->docs.clear();
					for (const ordered& r : j["entries"]) {
						const std::string id = text(r, "id");
						if (r.value("deleted", false))
							m_known->docs.erase(id);
						else
							m_known->docs[id] = {text(r, "state"), r.value("data", ordered()), r.value("position", 0.0)};
					}
					m_known->last = until->get<long long>();
					more = j.value("more", false);
				}
				m_ask = false;
				return true;
			}

			HttpAnswer outrun()  // jemand war schneller: beim nächsten Auflisten alles neu holen
			{
				m_known->docs.clear();
				m_known->last = 0;
				m_ask = true;
				return {412};
			}

			HttpAnswer putTable(const std::string& table, const std::string& content, const std::string& state) {
				if (state != stateOf(table)) return outrun();
				const ordered all = ordered::parse(content, nullptr, false);
				if (!all.is_structured()) return {0, "", "", "Der Inhalt war nicht lesbar"};

				std::vector<std::pair<std::string, Doc>> changes;  // rev: der bisherige Stand, data null: löschen
				const auto& docs = m_known->docs;
				if (all.is_array()) {
					std::vector<std::string> ids = entryKeys(all);
					std::vector<std::optional<double>> old;
					for (std::string& id : ids) {
						id = table + ":" + id;
						const auto it = docs.find(id);
						old.push_back(it == docs.end() ? std::nullopt : std::optional(it->second.position));
					}
					const std::vector<double> places = placed(old);
					for (size_t i = 0; i < ids.size(); ++i) {
						const auto it = docs.find(ids[i]);
						if (it == docs.end())
							changes.push_back({ids[i], {"", all[i], places[i]}});
						else if (it->second.position != places[i] || !same(it->second.data, all[i]))
							changes.push_back({ids[i], {it->second.rev, all[i], places[i]}});
					}
					const std::set<std::string> wanted(ids.begin(), ids.end());
					each(table, [&](const std::string& id, const Doc& d) {
						if (!wanted.contains(id)) changes.push_back({id, {d.rev, nullptr}});
					});
				}
				// Die Tabelle selbst zuletzt: Bricht es vorher ab, gilt sie beim ersten Mal noch als nicht vorhanden.
				const auto own = docs.find(table);
				const bool create = own == docs.end();
				if (create || (all.is_object() && !same(own->second.data, all))) changes.push_back({table, {create ? "" : own->second.rev, all.is_object() ? all : ordered()}});

				constexpr size_t kAtOnce = 500;  // jede Anfrage gilt ganz oder gar nicht
				for (size_t from = 0; from < changes.size(); from += kAtOnce) {
					const size_t to = std::min(from + kAtOnce, changes.size());
					ordered list = ordered::array();
					for (size_t i = from; i < to; ++i) {
						const auto& [id, d] = changes[i];
						ordered o{{"id", id}, {"state", d.rev}};
						if (id != table && d.data.is_null())
							o["deleted"] = true;
						else if (id != table)
							o["position"] = d.position;
						if (!d.data.is_null()) o["data"] = d.data;
						list.push_back(std::move(o));
					}
					const HttpAnswer a = send("POST", "/changes", {{"Content-Type", "application/json"}}, ordered{{"device", m_device}, {"entries", list}}.dump(-1, ' ', false, ordered::error_handler_t::replace));
					if (a.status == 409) return outrun();
					if (a.status != 200) return a;
					const ordered done = ordered::parse(a.body, nullptr, false);
					const auto states = done.is_object() ? done.find("states") : done.end();
					if (!done.is_object() || states == done.end() || !states->is_array() || states->size() != to - from) return {0, "", "", "Die Antwort war nicht lesbar"};
					for (size_t i = from; i < to; ++i) {
						const auto& [id, d] = changes[i];
						if (id != table && d.data.is_null())
							m_known->docs.erase(id);
						else
							m_known->docs[id] = {(*states)[i - from].is_string() ? (*states)[i - from].get<std::string>() : "", d.data, d.position};
					}
				}
				return {201, "", stateOf(table)};
			}

			HttpAnswer putImage(const std::string& name, const std::string& bytes, const std::string& state) {
				const std::string id = "image:" + name;
				HttpAnswer a = send("PUT", "/images/" + urlPart(name) + "?device=" + urlPart(m_device), {{"X-State", state}, {"Content-Type", "application/octet-stream"}}, bytes);
				if (a.status == 409) return outrun();
				if (a.status != 200) return a;
				a.etag = text(ordered::parse(a.body, nullptr, false), "state");
				m_known->docs[id] = {a.etag, nullptr};
				return a;
			}

			HttpAnswer send(const std::string& method, const std::string& path, std::vector<std::pair<std::string, std::string>> headers = {}, std::string body = {}) {
				if (m_cancel) return {0, "", "", "abgebrochen"};
				headers.push_back({"Authorization", m_token});
				return m_http({method, m_root + path, std::move(headers), std::move(body)}, m_cancel);
			}

			std::string m_root, m_token, m_device;
			const Http& m_http;
			const std::atomic<bool>& m_cancel;
			std::shared_ptr<Known> m_known;
			bool m_ask = true;
		};
	}  // namespace

	std::unique_ptr<Storage> pocketbase(const CloudAccount& account, const std::string& token, const Http& http, const std::atomic<bool>& cancel, std::shared_ptr<Memory>& memory) {
		return std::make_unique<PocketBase>(account, token, http, cancel, memory);
	}
}  // namespace tagwerk::cloud
