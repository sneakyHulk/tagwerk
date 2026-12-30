#include "sync.h"
#include "cloud/cloud.h"
#include "entries.h"
#include "versions.h"
#include "log.h"

#include <sstream>
#include <iterator>
#include <nlohmann/json.hpp>

#include <algorithm>
#include <chrono>
#include <filesystem>
#include <format>
#include <fstream>
#include <set>
#include <thread>

namespace tagwerk
{
    using ordered = nlohmann::ordered_json;
    namespace fs = std::filesystem;

    namespace
    {
        constexpr int kQuiet = 3, kEvery = 60; // Sekunden nach einer Änderung und zwischen zwei Abgleichen

        std::string dump(const ordered& j) { return j.dump(2, ' ', false, ordered::error_handler_t::replace) + "\n"; }

        std::optional<ordered> parse(const std::string& text)
        {
            ordered j = ordered::parse(text, nullptr, false);
            return j.is_discarded() ? std::nullopt : std::optional(std::move(j));
        }

        // Gleichheit ohne Rücksicht auf die Reihenfolge der Felder
        bool equal(const ordered& a, const ordered& b) { return nlohmann::json(a) == nlohmann::json(b); }

        std::string text(const ordered& o, const char* field)
        {
            const auto it = o.find(field);
            return it != o.end() && it->is_string() ? it->get<std::string>() : "";
        }

        long long moment(const ordered& o)
        {
            if (const auto it = o.find("zeitstempel"); it != o.end() && it->is_number())
                return it->get<long long>();
            const auto date = parseDate(text(o, "datum"));
            return date ? stampOf(*date, 0) : 0;
        }

        // Woran man einen Eintrag wiedererkennt
        std::string keyOf(const ordered& o)
        {
            if (!o.is_object())
                return o.dump();
            if (const std::string uuid = text(o, "uuid"); !uuid.empty())
                return uuid;
            std::string key = o.contains("zeitstempel") && o["zeitstempel"].is_number() ? o["zeitstempel"].dump() : text(o, "datum");
            for (const char* field : {"name", "uebung", "sportart", "gericht", "zettel"})
                if (o.contains(field))
                    key += "|" + text(o, field);
            return key;
        }

        struct Items
        {
            std::vector<std::string> order;
            std::map<std::string, ordered> values;
        };
        Items itemsOf(const ordered& list)
        {
            Items r;
            r.order = entryKeys(list);
            for (size_t i = 0; i < r.order.size(); ++i)
                r.values.emplace(r.order[i], list[i]);
            return r;
        }

        using Maybe = std::optional<ordered>;
        Maybe field(const ordered& o, const std::string& name)
        {
            const auto it = o.find(name);
            return it == o.end() ? Maybe() : Maybe(std::in_place, *it);
        }
        bool same(const Maybe& a, const Maybe& b) { return a.has_value() == b.has_value() && (!a || equal(*a, *b)); }

        ordered mergeFields(const Maybe& base, const ordered& mine, const ordered& theirs);

        // Ein Wert oder Eintrag, leer: gibt es auf dieser Seite nicht
        Maybe mergeValue(const Maybe& base, const Maybe& mine, const Maybe& theirs)
        {
            if (same(mine, theirs))
                return mine;
            if (base && same(base, mine))
                return theirs;
            if (base && same(base, theirs))
                return mine;
            if (!mine || !theirs) // neu, oder eine Seite hat geändert und die andere gelöscht
                return mine ? mine : theirs;
            if (mine->is_object() && theirs->is_object())
                return mergeFields(base, *mine, *theirs);
            return base ? mine : theirs;
        }

        // Listen von UUIDs: Element für Element, was eine Seite dazugetan oder entfernt hat, gilt
        ordered mergeIds(const Maybe& base, const Maybe& mine, const Maybe& theirs)
        {
            const auto has = [](const Maybe& list, const ordered& id) { return list && std::find(list->begin(), list->end(), id) != list->end(); };
            ordered out = ordered::array();
            for (const Maybe* side : {&mine, &theirs})
                if (*side)
                    for (const ordered& id : **side)
                        if (!has(Maybe(std::in_place, out), id) && (!has(base, id) || (has(mine, id) && has(theirs, id))))
                            out.push_back(id);
            return out;
        }

        ordered mergeFields(const Maybe& base, const ordered& mine, const ordered& theirs)
        {
            ordered out = ordered::object();
            const auto old = [&](const std::string& name) { return base && base->is_object() ? field(*base, name) : Maybe(); };
            for (const auto& [name, value] : mine.items())
                if (const Maybe v = mergeValue(old(name), Maybe(std::in_place, value), field(theirs, name)))
                    out[name] = *v;
            for (const auto& [name, value] : theirs.items())
                if (!mine.contains(name))
                    if (const Maybe v = mergeValue(old(name), Maybe(), Maybe(std::in_place, value)))
                        out[name] = *v;
            for (const char* name : {"alte_uuids", "vielleicht_gleich"})
                if (mine.contains(name) || theirs.contains(name))
                {
                    const ordered ids = mergeIds(old(name), field(mine, name), field(theirs, name));
                    out.erase(name);
                    if (!ids.empty())
                        out[name] = ids;
                }
            return out;
        }

        // Die Sätze einer Übung stehen in drei gleich langen Listen, zusammengeführt wird Satz für Satz.
        ordered splitSets(ordered o)
        {
            const auto sets = field(o, "erledigte_saetze"), times = field(o, "zeitstempel"), reps = field(o, "geschafft");
            if (!sets || !sets->is_array())
                return o;
            ordered split = ordered::object();
            for (size_t i = 0; i < sets->size(); ++i)
                split[(*sets)[i].dump()] = {{"zeit", times && times->is_array() && i < times->size() ? (*times)[i] : ordered(0)},
                                            {"geschafft", reps && reps->is_array() && i < reps->size() ? (*reps)[i] : ordered(0)}};
            for (const char* name : {"erledigte_saetze", "zeitstempel", "geschafft"})
                o.erase(name);
            o["saetze"] = split;
            return o;
        }
        ordered joinSets(ordered o)
        {
            const auto split = field(o, "saetze");
            if (!split)
                return o;
            std::map<int, ordered> sorted;
            for (const auto& [set, value] : split->items())
                sorted[std::atoi(set.c_str())] = value;
            ordered sets = ordered::array(), times = ordered::array(), reps = ordered::array();
            bool anyTime = false, anyReps = false;
            for (const auto& [set, value] : sorted)
            {
                sets.push_back(set);
                times.push_back(value.value("zeit", ordered(0)));
                reps.push_back(value.value("geschafft", ordered(0)));
                anyTime |= times.back() != 0;
                anyReps |= reps.back() != 0;
            }
            o.erase("saetze");
            o["erledigte_saetze"] = sets;
            if (anyTime)
                o["zeitstempel"] = times;
            if (anyReps)
                o["geschafft"] = reps;
            return o;
        }

        std::vector<std::string> restricted(const std::vector<std::string>& order, const std::set<std::string>& keep)
        {
            std::vector<std::string> r;
            std::copy_if(order.begin(), order.end(), std::back_inserter(r), [&](const std::string& k) { return keep.contains(k); });
            return r;
        }

        // ---- Einträge mit UUID

        const char* kindOf(const std::string& file) // leer: Datei ohne solche Einträge
        {
            static const std::map<std::string, const char*> kinds{{"lebensmittel.json", "lebensmittel"}, {"mahlzeiten.json", "mahlzeit"},
                                                                  {"uebungen.json", "uebung"},           {"sessions.json", "session"},
                                                                  {"sportarten.json", "sportart"}};
            const auto it = kinds.find(file);
            return it == kinds.end() ? "" : it->second;
        }

        // Verweise mit derselben UUID sollen auf allen Seiten gleich heißen. Sonst sähe eine umbenannte Zutat
        // wie eine geänderte Mahlzeit aus. Den heutigen Namen setzt danach das Laden ein.
        void sameNames(ordered& j, std::map<std::string, std::string>& names)
        {
            static constexpr const char* fields[]{"lebensmittel", "uebung", "session", "sportart"};
            if (j.is_object())
                for (const std::string field : fields)
                    if (const std::string uuid = text(j, (field + "_uuid").c_str()); !uuid.empty())
                        j[field] = names.try_emplace(field + uuid, text(j, field.c_str())).first->second;
            if (j.is_structured())
                for (ordered& x : j)
                    sameNames(x, names);
        }

        std::set<std::string> idList(const ordered& o, const char* name)
        {
            std::set<std::string> out;
            if (const auto it = o.find(name); it != o.end() && it->is_array())
                for (const ordered& id : *it)
                    if (id.is_string())
                        out.insert(id.get<std::string>());
            return out;
        }

        // from geht in to auf: Was to nicht weiß, kommt dazu.
        void fold(ordered& to, const ordered& from)
        {
            const std::string own = text(to, "uuid");
            for (const auto& [name, value] : from.items())
                if (!to.contains(name) || (to[name].is_string() && to[name].get<std::string>().empty()))
                    if (name != "alte_uuids" && name != "vielleicht_gleich")
                        to[name] = value;
            std::set<std::string> former = idList(to, "alte_uuids");
            former.merge(idList(from, "alte_uuids"));
            former.insert(text(from, "uuid"));
            former.erase(own);
            to["alte_uuids"] = former;
            std::set<std::string> maybe = idList(to, "vielleicht_gleich");
            for (const std::string& id : former)
                maybe.erase(id);
            to.erase("vielleicht_gleich");
            if (!maybe.empty())
                to["vielleicht_gleich"] = maybe;
        }

        // Ein Wort mehr oder ein Tippfehler: "Skyr" und "Skyr Natur"
        bool similarNames(const std::string& a, const std::string& b)
        {
            const auto words = [](const std::string& name)
            {
                std::istringstream in(foldText(name));
                return std::set<std::string>(std::istream_iterator<std::string>(in), {});
            };
            const auto x = words(a), y = words(b);
            const bool inside = std::includes(x.begin(), x.end(), y.begin(), y.end()) || std::includes(y.begin(), y.end(), x.begin(), x.end());
            return (inside && !x.empty() && !y.empty()) || similarKeys(receiptKey(a), receiptKey(b));
        }

        // Dasselbe auf zwei Geräten angelegt hat zwei UUIDs. Gleicher Name oder Barcode: zusammenlegen, ähnlicher Name: fragen.
        void joinTwins(std::map<std::string, ordered>& merged, const std::map<std::string, ordered>& base,
                       const std::map<std::string, ordered>& mine, const std::map<std::string, ordered>& theirs)
        {
            // Schon früher zusammengelegt, die andere Seite hatte den alten Eintrag noch
            std::map<std::string, std::string> movedTo;
            for (const auto& [key, o] : merged)
                for (const std::string& former : idList(o, "alte_uuids"))
                    movedTo[former] = key;
            for (const auto& [former, key] : movedTo)
                if (const auto old = merged.find(former); old != merged.end() && former != key && merged.contains(key))
                {
                    fold(merged[key], old->second);
                    merged.erase(old);
                }

            std::vector<std::string> keys;
            for (const auto& [key, o] : merged)
                keys.push_back(key);
            for (size_t i = 0; i < keys.size(); ++i)
                for (size_t k = i + 1; k < keys.size(); ++k)
                {
                    const auto a = merged.find(keys[i]), b = merged.find(keys[k]);
                    if (a == merged.end() || b == merged.end())
                        continue;
                    const auto onlyIn = [&](const std::string& key, const auto& here, const auto& there)
                    {
                        return here.contains(key) && !there.contains(key) && !base.contains(key);
                    };
                    const bool both = (onlyIn(a->first, mine, theirs) && onlyIn(b->first, theirs, mine)) || // beide neu,
                                      (onlyIn(a->first, theirs, mine) && onlyIn(b->first, mine, theirs));  // jeder auf einem Gerät
                    const std::string nameA = text(a->second, "name"), nameB = text(b->second, "name");
                    const std::string barcode = text(a->second, "barcode");
                    if (nameA == nameB || (both && !barcode.empty() && barcode == text(b->second, "barcode")))
                    {
                        // Den schon bekannten behalten, sonst entscheidet die UUID: So kommt jedes Gerät auf dasselbe.
                        const bool first = base.contains(a->first) || !base.contains(b->first);
                        const auto keep = first ? a : b, drop = first ? b : a;
                        fold(keep->second, drop->second);
                        merged.erase(drop);
                    }
                    else if (both && similarNames(nameA, nameB))
                    {
                        std::set<std::string> maybe = idList(a->second, "vielleicht_gleich");
                        maybe.insert(b->first);
                        a->second["vielleicht_gleich"] = maybe;
                    }
                }
        }

        ordered mergeList(const std::string& name, const ordered* base, const ordered& mine, const ordered& theirs)
        {
            const bool training = name == "training.json";
            const auto items = [&](const ordered& list)
            {
                Items r = itemsOf(list);
                if (training)
                    for (auto& [key, o] : r.values)
                        o = splitSets(std::move(o));
                return r;
            };
            const Items b = base ? items(*base) : Items{}, m = items(mine), t = items(theirs);
            const auto get = [](const Items& from, const std::string& key)
            {
                const auto it = from.values.find(key);
                return it == from.values.end() ? Maybe() : Maybe(std::in_place, it->second);
            };
            std::map<std::string, ordered> merged;
            for (const Items* side : {&m, &t})
                for (const std::string& key : side->order)
                    if (!merged.contains(key))
                        if (Maybe v = mergeValue(get(b, key), get(m, key), get(t, key)))
                            merged.emplace(key, training ? joinSets(std::move(*v)) : std::move(*v));
            if (*kindOf(name))
                joinTwins(merged, b.values, m.values, t.values);

            // Reihenfolge: wer sie geändert hat, gewinnt. Was nur die andere Seite kennt, kommt dahinter.
            std::set<std::string> common;
            for (const std::string& key : b.order)
                if (m.values.contains(key) && t.values.contains(key))
                    common.insert(key);
            const bool moved = !base || restricted(b.order, common) != restricted(m.order, common);
            std::vector<std::string> order = moved ? m.order : t.order;
            const std::set<std::string> known(order.begin(), order.end());
            for (const std::string& key : moved ? t.order : m.order)
                if (!known.contains(key))
                    order.push_back(key);
            std::vector<ordered> list;
            for (const std::string& key : order)
                if (const auto it = merged.find(key); it != merged.end())
                    list.push_back(it->second);
            if (std::any_of(list.begin(), list.end(), [](const ordered& o) { return moment(o) != 0; }))
                std::stable_sort(list.begin(), list.end(), [](const ordered& x, const ordered& y) { return moment(x) < moment(y); });
            return ordered(list);
        }

        std::string readFile(const fs::path& path)
        {
            std::ifstream in(path, std::ios::binary);
            return {std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>()};
        }

        bool writeFile(const fs::path& path, const std::string& content)
        {
            std::error_code ec;
            fs::create_directories(path.parent_path(), ec);
            const fs::path tmp = path.string() + ".neu";
            std::ofstream out(tmp, std::ios::binary | std::ios::trunc);
            out.write(content.data(), std::streamsize(content.size()));
            out.close();
            if (!out)
                return false;
            fs::rename(tmp, path, ec);
            return !ec;
        }

        std::string hashOf(const std::string& bytes) // FNV-1a, nur um Änderungen zu bemerken
        {
            unsigned long long h = 14695981039346656037ULL;
            for (const unsigned char c : bytes)
                h = (h ^ c) * 1099511628211ULL;
            return std::format("{:016x}", h);
        }

        fs::path syncFolder(const std::string& data) { return fs::path(data) / "abgleich"; }

        // Auch der gemeinsame Stand gehört zu einer Datenversion. Version 1 lag direkt im Ordner.
        fs::path stateFolder(const std::string& data, int version)
        {
            return version <= 1 ? syncFolder(data) : syncFolder(data) / versionName(version);
        }

        SyncState loadState(const std::string& data)
        {
            SyncState s;
            std::error_code ec;
            int version = dataVersion();
            while (version > 1 && !fs::exists(stateFolder(data, version) / "stand.json", ec))
                --version;
            const fs::path folder = stateFolder(data, version);
            const auto j = parse(readFile(folder / "stand.json"));
            if (!j || !j->is_object())
                return s;
            try
            {
                for (const auto& [name, etag] : j->at("dateien").items())
                {
                    const std::string content = readFile(folder / "stand" / name);
                    if (!parse(content))
                        continue; // dann eben ohne gemeinsamen Stand
                    s.etags[name] = etag.get<std::string>();
                    s.base[name] = content;
                }
                for (const auto& [name, p] : j->at("bilder").items())
                    s.pictures[name] = {p.at("etag"), p.at("pruefsumme")};
                if (version < dataVersion())
                {
                    s.base = convertFiles(std::move(s.base), version);
                    s.etags.clear(); // auf dem Server liegt die neue Version in einem anderen Ordner
                    s.converted = true;
                }
            }
            catch (const std::exception&)
            {
                return {};
            }
            return s;
        }

        bool saveState(const std::string& data, const SyncState& s)
        {
            bool ok = true;
            ordered files = ordered::object(), pictures = ordered::object();
            for (const auto& [name, content] : s.base)
            {
                const fs::path path = stateFolder(data, dataVersion()) / "stand" / name;
                ok &= readFile(path) == content || writeFile(path, content);
                files[name] = s.etags.contains(name) ? s.etags.at(name) : "";
            }
            for (const auto& [name, p] : s.pictures)
                pictures[name] = {{"etag", p.etag}, {"pruefsumme", p.hash}};
            const std::string content = dump({{"dateien", files}, {"bilder", pictures}});
            const fs::path path = stateFolder(data, dataVersion()) / "stand.json";
            return (readFile(path) == content || writeFile(path, content)) && ok;
        }

        std::string hostOf(const std::string& url)
        {
            const size_t from = url.find("://");
            if (from == std::string::npos)
                return "";
            return url.substr(from + 3, url.find_first_of("/?#", from + 3) - from - 3);
        }

        bool localHost(const std::string& host)
        {
            const std::string name = host.substr(0, host.find(':'));
            return name == "localhost" || name == "127.0.0.1";
        }

        std::string describe(const HttpAnswer& a)
        {
            if (a.status == 0)
                return a.error.empty() ? "Keine Verbindung zum Server" : "Keine Verbindung zum Server: " + a.error;
            if (a.status == 401)
                return "Du bist hier nicht mehr angemeldet. Bitte trennen und neu anmelden.";
            if (a.status == 429)
                return "Zu viele Versuche. Bitte in ein paar Minuten noch einmal.";
            if (a.status == 507)
                return "Dein Konto auf dem Server ist voll.";
            if (a.status == 412)
                return "Andere Geräte gleichen gerade auch ab, gleich noch einmal.";
            if (a.status >= 300 && a.status < 400)
                return "Die Adresse leitet weiter. Bitte die Adresse nehmen, bei der man am Ende landet.";
            return std::format("Der Server antwortet mit Fehler {}", a.status);
        }
    }

    std::vector<std::string> entryKeys(const ordered& list)
    {
        std::vector<std::string> out;
        std::set<std::string> known;
        for (const ordered& o : list)
        {
            const std::string first = keyOf(o);
            std::string key = first;
            for (int i = 2; !known.insert(key).second; ++i)
                key = first + "#" + std::to_string(i);
            out.push_back(key);
        }
        return out;
    }

    bool sameJson(const std::string& a, const std::string& b)
    {
        if (a == b)
            return true;
        const auto x = parse(a), y = parse(b);
        return x && y && equal(*x, *y);
    }

    std::optional<std::string> mergeFile(const std::string& name, const std::optional<std::string>& base, const std::string& mine,
                                         const std::string& theirs)
    {
        auto m = parse(mine), t = parse(theirs);
        auto b = base ? parse(*base) : std::nullopt;
        if (!m || !t || m->is_array() != t->is_array() || m->is_object() != t->is_object())
            return std::nullopt;
        if (equal(*m, *t))
            return mine;
        if (b && equal(*b, *m))
            return theirs;
        if (b && equal(*b, *t))
            return mine;
        try
        {
            if (m->is_object())
                return dump(mergeFields(b, *m, *t));
            std::map<std::string, std::string> names;
            for (auto* side : {&b, &t, &m})
                if (*side && (*side)->is_array())
                {
                    sameNames(**side, names);
                }
            if (m->is_array())
                return dump(mergeList(name, b && b->is_array() ? &*b : nullptr, *m, *t));
        }
        catch (const std::exception&)
        {
        }
        return std::nullopt;
    }

    std::string urlPart(const std::string& text)
    {
        std::string out;
        for (const unsigned char c : text)
            if (std::isalnum(c) || c == '-' || c == '_' || c == '.' || c == '~')
                out += char(c);
            else
                out += std::format("%{:02X}", int(c));
        return out;
    }

    std::string serverAddress(const std::string& typed)
    {
        std::string s = typed;
        s.erase(0, s.find_first_not_of(" \t\n"));
        s.erase(s.find_last_not_of(" \t\n") + 1);
        if (s.empty())
            return "";
        if (s.find("://") == std::string::npos)
            s = "https://" + s;
        const std::string host = hostOf(s);
        const bool safe = s.starts_with("https://") || (s.starts_with("http://") && localHost(host)); // sonst wäre das Passwort lesbar
        if (!safe || host.empty() || s.find_first_of(" \"<>\\") != std::string::npos || host.find('@') != std::string::npos)
            return "";
        s = s.substr(0, s.find_first_of("?#"));
        for (const char* tail : {"/_/", "/api/"})
            s = s.substr(0, s.find(tail, s.find("://") + 3));
        while (s.ends_with('/'))
            s.pop_back();
        return s;
    }

    SyncDone syncOnce(const SyncJob& job, const Http& http, const std::atomic<bool>& cancel)
    {
        SyncDone done;
        done.state = job.state;
        std::shared_ptr<cloud::Memory> memory = job.memory;
        const auto server = cloud::create(job.account, job.token, http, cancel, memory);
        done.memory = memory;
        const auto fail = [&](const HttpAnswer& a)
        {
            done.error = describe(a);
            done.denied = a.status == 401;
            return done;
        };
        // Auch auf dem Server liegen die Datenversionen nebeneinander.
        std::set<std::string> folders;
        if (!server->list("", &folders))
            return fail(server->failed);
        int older = 0;
        for (const std::string& f : folders)
        {
            const int version = versionOf(f);
            if (version > dataVersion())
            {
                done.error = "Auf dem Server liegen schon Daten einer neueren App-Version. Bitte aktualisiere hier die App.";
                return done;
            }
            if (version < dataVersion())
                older = std::max(older, version);
        }
        const std::string root = versionName(dataVersion());
        auto remote = server->list(root);
        if (!remote)
            return fail(server->failed);

        // Was in der neuen Version dort noch fehlt, kommt umgewandelt aus der älteren. Die ältere bleibt, wie sie ist.
        Files before;
        const auto missing = [&](const std::string& name) { return !remote->contains(name); };
        const auto names = Store::fileNames();
        if (older > 0 && (job.state.converted || job.state.base.empty()) && std::any_of(names.begin(), names.end(), missing))
        {
            const std::string from = versionName(older);
            const auto there = server->list(from);
            if (!there)
                return fail(server->failed);
            for (const auto& [name, etag] : *there)
                if (name.ends_with(".json"))
                {
                    const HttpAnswer a = server->get(from, name);
                    if (a.status != 200)
                        return fail(a);
                    before[name] = a.body;
                }
            try
            {
                before = convertFiles(std::move(before), older);
            }
            catch (const std::exception&)
            {
                done.error = "Die älteren Daten auf dem Server konnten nicht umgewandelt werden, es wurde nichts verändert.";
                return done;
            }
        }

        std::string problem;
        for (const std::string& name : Store::fileNames())
        {
            const auto mine = job.local.find(name);
            const auto base = job.state.base.contains(name) ? std::optional(job.state.base.at(name)) : std::nullopt;
            for (int attempt = 0;; ++attempt)
            {
                const auto there = remote->find(name);
                std::string etag = there == remote->end() ? "" : there->second;
                std::optional<std::string> theirs;
                bool loaded = false;
                if (there != remote->end())
                {
                    if (base && !etag.empty() && job.state.etags.contains(name) && etag == job.state.etags.at(name))
                        theirs = base;
                    else
                    {
                        const HttpAnswer a = server->get(root, name);
                        if (a.status == 200)
                        {
                            theirs = a.body;
                            loaded = true;
                        }
                        else if (a.status != 404)
                            return fail(a);
                        else
                            etag.clear();
                    }
                }
                else if (const auto old = before.find(name); old != before.end())
                {
                    theirs = old->second;
                    loaded = true;
                }
                if (loaded && !Store::readable(job.folder, name, *theirs))
                {
                    problem = name + " auf dem Server ist nicht lesbar und wird nicht verändert.";
                    break;
                }
                if (mine == job.local.end() && !theirs)
                    break;
                // Hat der Server die Datei nicht mehr, wird sie wieder hochgeladen und nie hier gelöscht.
                const auto merged = !theirs                                  ? std::optional(mine->second)
                                    : mine == job.local.end() || (job.fresh && !base) ? theirs
                                                                             : mergeFile(name, base, mine->second, *theirs);
                const bool combined = merged && !(theirs && *merged == *theirs) && !(mine != job.local.end() && *merged == mine->second);
                if (!merged || (combined && !Store::readable(job.folder, name, *merged)))
                {
                    problem = name + " konnte nicht zusammengeführt werden und bleibt auf beiden Seiten, wie es ist.";
                    break;
                }
                if (theirs && there != remote->end() && sameJson(*merged, *theirs))
                {
                    done.state.base[name] = *theirs;
                    done.state.etags[name] = etag;
                }
                else
                {
                    const HttpAnswer a = server->put(root, name, *merged, etag);
                    if (a.status == 412) // ein anderes Gerät war schneller
                    {
                        if (attempt >= 5)
                            return fail(a);
                        std::this_thread::sleep_for(std::chrono::milliseconds(100 * attempt));
                        remote = server->list(root);
                        if (!remote)
                            return fail(server->failed);
                        continue;
                    }
                    if (a.status != 200 && a.status != 201 && a.status != 204)
                        return fail(a);
                    done.state.base[name] = *merged;
                    done.state.etags[name] = a.etag; // leer: beim nächsten Mal nachsehen
                    ++done.sent;
                }
                if (mine == job.local.end() || !sameJson(*merged, mine->second))
                    ++done.received;
                done.synced.insert(name);
                break;
            }
        }

        // Bilder: nur die, die ein Lebensmittel benutzt
        std::set<std::string> wanted;
        if (const auto it = done.state.base.find("lebensmittel.json"); it != done.state.base.end())
            if (const auto foods = parse(it->second); foods && foods->is_array())
                for (const ordered& f : *foods)
                    if (const std::string image = text(f, "bild"); !image.empty() && image[0] != '.' && image.find_first_of("/\\") == std::string::npos)
                        wanted.insert(image);
        if (!wanted.empty())
        {
            const std::string folder = "bilder"; // für alle Versionen gemeinsam
            const auto there = server->list(folder);
            if (!there)
                return fail(server->failed);
            for (const std::string& name : wanted)
            {
                const fs::path path = fs::path(job.folder) / "bilder" / "lebensmittel" / name;
                const std::string bytes = readFile(path), hash = hashOf(bytes);
                const auto on = there->find(name);
                const auto known = job.state.pictures.find(name);
                const bool changedHere = known == job.state.pictures.end() || known->second.hash != hash;
                const bool changedThere = on != there->end() && (known == job.state.pictures.end() || on->second.empty() || known->second.etag != on->second);
                if (on == there->end() && bytes.empty())
                    continue;
                if (on != there->end() && !changedThere && !changedHere)
                    continue;
                if (on != there->end() && (bytes.empty() || changedThere))
                {
                    const HttpAnswer a = server->get(folder, name);
                    if (a.status != 200)
                        return fail(a);
                    // Nur hier geändert oder auf beiden Seiten: das eigene Bild gilt, sofern es schon einmal abgeglichen war
                    const bool mineWins = !bytes.empty() && changedHere && known != job.state.pictures.end();
                    if (a.body == bytes || a.body.empty())
                    {
                        done.state.pictures[name] = {on->second, hash};
                        continue;
                    }
                    if (!mineWins)
                    {
                        if (!writeFile(path, a.body))
                        {
                            problem = "Ein Bild konnte nicht gespeichert werden.";
                            continue;
                        }
                        done.state.pictures[name] = {on->second, hashOf(a.body)};
                        done.pictures = true;
                        continue;
                    }
                }
                const HttpAnswer a = server->put(folder, name, bytes, on == there->end() ? "" : on->second);
                if (a.status == 412)
                    continue; // beim nächsten Mal
                if (a.status != 200 && a.status != 201 && a.status != 204)
                    return fail(a);
                done.state.pictures[name] = {a.etag, hash};
            }
        }
        done.ok = true;
        done.error = problem;
        return done;
    }

    // ---------------------------------------------------------------- Ablauf

    CloudSync::CloudSync(Store& store, CloudHooks hooks) : m_store(store), m_hooks(std::move(hooks))
    {
        if (const auto j = parse(readFile(syncFolder(store.path()) / "konto.json")); j && j->is_object())
            if (CloudAccount a{serverAddress(text(*j, "adresse")), text(*j, "anmeldename"), text(*j, "konto"), m_hooks.device};
                text(*j, "art") == "pocketbase" && !a.server.empty() && !a.login.empty() && !a.id.empty())
            {
                m_account = a;
                m_state = loadState(store.path());
            }
    }

    CloudSync::~CloudSync()
    {
        if (m_loginShared)
            m_loginShared->cancel = true;
        if (m_workShared)
            m_workShared->cancel = true;
        // Die Futures warten hier, bis der Abbruch angekommen ist.
    }

    namespace
    {
        std::string trimmed(std::string s)
        {
            s.erase(0, s.find_first_not_of(" \t\n"));
            s.erase(s.find_last_not_of(" \t\n") + 1);
            return s;
        }

        size_t length(const std::string& s) // in Zeichen, nicht in Bytes
        {
            return size_t(std::count_if(s.begin(), s.end(), [](char c) { return (static_cast<unsigned char>(c) & 0xC0) != 0x80; }));
        }

        HttpAnswer sendJson(const Http& http, const std::string& method, const std::string& url, const ordered& body, const std::atomic<bool>& cancel, const std::string& token = "")
        {
            std::vector<std::pair<std::string, std::string>> headers{{"Content-Type", "application/json"}};
            if (!token.empty())
                headers.push_back({"Authorization", token});
            return http({method, url, headers, body.dump(-1, ' ', false, ordered::error_handler_t::replace)}, cancel);
        }

        const char* const kUsers = "/api/collections/users/";
        const char* const kBadAddress = "Diese Adresse geht nicht. Sie sieht etwa so aus: https://tagwerk.example.de";
    }

    // before läuft vor dem Anmelden und meldet einen Fehler oder nichts
    void CloudSync::login(std::function<std::string(const std::atomic<bool>&)> before, CloudAccount account, std::string password)
    {
        m_error.clear();
        m_loginShared = std::make_shared<Shared>();
        m_login = std::async(std::launch::async, [before = std::move(before), account = std::move(account), password = std::move(password), http = m_hooks.http,
                                                  shared = m_loginShared]() mutable -> Login
        {
            const auto broken = [&](const std::string& why) { return Login{{}, "", shared->cancel ? "" : why}; };
            const HttpAnswer info = http({"GET", account.server + "/api/tagwerk/info"}, shared->cancel);
            const auto i = parse(info.body);
            if (info.status == 0 || (info.status >= 300 && info.status < 400) || info.status >= 500)
                return broken(describe(info));
            if (info.status != 200 || !i || !i->is_object() || text(*i, "app") != "tagwerk")
                return broken("Unter dieser Adresse antwortet kein Tagwerk-Server.");
            if (const std::string problem = before ? before(shared->cancel) : ""; !problem.empty())
                return broken(problem);
            const HttpAnswer a = sendJson(http, "POST", account.server + kUsers + "auth-with-password", {{"identity", account.login}, {"password", password}}, shared->cancel);
            if (a.status == 400)
                return broken("E-Mail oder Passwort stimmt nicht.");
            const auto j = parse(a.body);
            const auto who = j && j->is_object() ? field(*j, "record") : Maybe();
            if (a.status != 200 || !who || !who->is_object())
                return broken(describe(a));
            account.id = text(*who, "id");
            const std::string token = text(*j, "token");
            if (account.id.empty() || token.empty())
                return broken("Die Antwort vom Server war nicht lesbar.");
            return {account, token, ""};
        });
    }

    void CloudSync::connect(const std::string& address, const std::string& mail, const std::string& password)
    {
        const std::string server = serverAddress(address);
        if (server.empty())
            m_error = kBadAddress;
        else if (!m_login.valid() && m_hooks.http)
            login({}, {server, trimmed(mail), "", m_hooks.device}, password);
    }

    void CloudSync::create(const std::string& address, const std::string& mail, const std::string& password, const std::string& code)
    {
        const std::string server = serverAddress(address), user = trimmed(mail);
        if (server.empty())
            m_error = kBadAddress;
        else if (user.find('@') == std::string::npos)
            m_error = "Das ist keine E-Mail-Adresse.";
        else if (length(password) < 10)
            m_error = "Das Passwort braucht mindestens 10 Zeichen.";
        else if (!m_login.valid() && m_hooks.http)
            login([=, http = m_hooks.http](const std::atomic<bool>& cancel) -> std::string
            {
                const HttpAnswer a = sendJson(http, "POST", server + "/api/tagwerk/account", {{"email", user}, {"password", password}, {"code", trimmed(code)}}, cancel);
                return a.status == 200   ? ""
                       : a.status == 403 ? "Der Einladungscode stimmt nicht."
                       : a.status == 400 ? "Mit dieser E-Mail geht es nicht. Vielleicht gibt es das Konto schon, dann bitte anmelden."
                                         : describe(a);
            }, {server, user, "", m_hooks.device}, password);
    }

    void CloudSync::changePassword(const std::string& old, const std::string& fresh)
    {
        if (!m_account || m_login.valid() || !m_hooks.http)
            return;
        if (length(fresh) < 10)
        {
            m_error = "Das neue Passwort braucht mindestens 10 Zeichen.";
            return;
        }
        if (m_token.empty())
            m_token = m_hooks.loadSecret(m_account->key()).value_or("");
        login([=, http = m_hooks.http, account = *m_account, token = m_token](const std::atomic<bool>& cancel) -> std::string
        {
            const HttpAnswer a = sendJson(http, "PATCH", account.server + kUsers + "records/" + account.id,
                                          {{"oldPassword", old}, {"password", fresh}, {"passwordConfirm", fresh}}, cancel, token);
            return a.status == 200 ? "" : a.status == 400 ? "Das alte Passwort stimmt nicht. Es gilt weiter." : describe(a);
        }, *m_account, fresh);
    }

    void CloudSync::cancelLogin()
    {
        if (m_loginShared)
            m_loginShared->cancel = true;
    }

    void CloudSync::disconnect()
    {
        if (!m_account)
            return;
        if (m_workShared)
            m_workShared->cancel = true;
        if (m_work.valid())
            m_work.wait();
        m_work = {};
        m_done.reset();
        m_hooks.removeSecret(m_account->key());
        m_account.reset();
        m_token.clear();
        m_error.clear();
        m_state = {};
        m_memory.reset();
        m_last = m_renewed = 0;
        m_denied = false;
        std::error_code ec;
        const fs::path folder = syncFolder(m_store.path());
        fs::remove(folder / "konto.json", ec);
        for (int v = 1; v <= dataVersion(); ++v)
            fs::remove(stateFolder(m_store.path(), v) / "stand.json", ec); // der gemeinsame Stand gilt nur für diesen Server
        logLine("Abgleich: getrennt");
    }

    void CloudSync::touch()
    {
        m_dirty = true;
        if (m_error.empty())
            m_next = unixNow() + kQuiet;
    }

    void CloudSync::syncNow()
    {
        m_denied = false;
        m_next = 0;
    }

    void CloudSync::start()
    {
        SyncJob job{*m_account, m_token, m_store.path(), m_store.texts(), false, m_state, m_memory};
        job.fresh = m_state.base.empty() && m_store.ownFoods().empty() &&
                    std::all_of(m_store.allDays().begin(), m_store.allDays().end(), [](const auto& d)
                    { return d.second.entries.empty() && d.second.weighings.empty() && d.second.bellies.empty() && d.second.sports.empty() && d.second.setsDone.empty(); });
        m_sentLocal = job.local;
        m_dirty = false;
        m_workShared = std::make_shared<Shared>();
        const bool renew = unixNow() - m_renewed > 86400; // einmal am Tag und nach jedem Start
        m_work = std::async(std::launch::async, [job = std::move(job), hooks = m_hooks, shared = m_workShared, renew]() mutable -> Work
        {
            if (job.token.empty())
                job.token = hooks.loadSecret(job.account.key()).value_or("");
            if (job.token.empty())
            {
                SyncDone d;
                d.denied = true;
                d.error = "Der Zugang ist auf diesem Gerät nicht lesbar. Bitte trennen und neu anmelden.";
                return {d, ""};
            }
            bool renewed = false;
            if (renew)
            {
                const HttpAnswer a = sendJson(hooks.http, "POST", job.account.server + kUsers + "auth-refresh", ordered::object(), shared->cancel, job.token);
                const auto j = parse(a.body);
                if (const std::string token = a.status == 200 && j && j->is_object() ? text(*j, "token") : ""; !token.empty())
                {
                    job.token = token;
                    renewed = hooks.saveSecret(job.account.key(), token);
                }
            }
            return {syncOnce(job, hooks.http, shared->cancel), job.token, renewed};
        });
    }

    bool CloudSync::apply()
    {
        const SyncDone done = std::move(*m_done);
        m_done.reset();
        const auto current = m_store.texts();
        std::map<std::string, std::string> changed;
        for (const auto& [name, merged] : done.state.base)
        {
            if (!done.synced.contains(name))
                continue;
            const auto now = current.find(name);
            const auto before = m_sentLocal.find(name);
            if (now == current.end())
            {
                if (before == m_sentLocal.end()) // fehlt hier noch, gesperrte Dateien prüft adopt()
                    changed[name] = merged;
                continue;
            }
            // Seit dem Start des Abgleichs kann hier etwas dazugekommen sein
            const auto final = before == m_sentLocal.end() || sameJson(now->second, before->second)
                                   ? std::optional(merged)
                                   : mergeFile(name, before->second, now->second, merged);
            if (!final)
                continue;
            if (!sameJson(*final, now->second))
                changed[name] = *final;
            if (!sameJson(*final, merged))
                touch();
        }
        std::string problem;
        if (!changed.empty() || done.pictures)
        {
            problem = m_store.adopt(changed);
            if (!problem.empty())
            {
                m_error = problem;
                return true; // der alte gemeinsame Stand bleibt, beim nächsten Mal wird neu zusammengeführt
            }
        }
        m_state = done.state;
        if (!saveState(m_store.path(), m_state))
            m_error = "Der Stand des Abgleichs konnte nicht gespeichert werden.";
        if (done.sent || done.received || done.pictures)
            logLine(std::format("Abgleich: {} Tabellen geschickt, {} geholt{}", done.sent, done.received, done.pictures ? ", neue Bilder" : ""));
        m_last = unixNow();
        return !changed.empty() || done.pictures;
    }

    bool CloudSync::update(bool mayApply)
    {
        const auto ready = [](const auto& f) { return f.valid() && f.wait_for(std::chrono::seconds(0)) == std::future_status::ready; };
        if (m_login.valid())
        {
            if (ready(m_login))
            {
                const Login r = m_login.get();
                m_error = r.error;
                if (r.error.empty() && !r.token.empty())
                {
                    if (m_account && (m_account->server != r.account.server || m_account->id != r.account.id))
                        disconnect();
                    if (!m_hooks.saveSecret(r.account.key(), r.token) ||
                        !writeFile(syncFolder(m_store.path()) / "konto.json",
                                   dump({{"art", "pocketbase"}, {"adresse", r.account.server}, {"anmeldename", r.account.login}, {"konto", r.account.id}})))
                        m_error = "Der Zugang konnte nicht gespeichert werden.";
                    m_account = r.account;
                    m_token = r.token;
                    m_renewed = unixNow();
                    m_denied = false;
                    m_next = 0;
                    logLine("Abgleich: verbunden mit " + hostOf(r.account.server));
                }
            }
        }
        if (!m_account || !m_hooks.http)
            return false;
        if (ready(m_work))
        {
            Work w = m_work.get();
            m_memory = w.done.memory;
            if (w.renewed)
                m_renewed = unixNow();
            m_next = unixNow() + kEvery;
            if (w.done.ok)
            {
                m_token = w.token;
                m_error = w.done.error;
                m_done = std::move(w.done);
            }
            else
            {
                if (m_error != w.done.error)
                    logLine("Abgleich: " + w.done.error);
                m_error = w.done.error;
                m_dirty = true;
                if ((m_denied = w.done.denied))
                    m_token.clear();
            }
        }
        if (m_done)
            return mayApply && apply();
        if (!m_work.valid() && !m_denied && unixNow() >= m_next)
            start();
        return false;
    }

    void CloudSync::finish(double seconds)
    {
        cancelLogin();
        if (!m_account || !m_hooks.http || m_denied)
            return;
        const auto end = std::chrono::steady_clock::now() + std::chrono::duration<double>(seconds);
        // Erst einen laufenden Abgleich abwarten, danach die letzten Änderungen schicken
        for (bool again = true; again && std::chrono::steady_clock::now() < end;)
        {
            if (!m_work.valid() && !m_done && m_dirty)
                start();
            again = m_work.valid();
            if (again && m_work.wait_until(end) != std::future_status::ready)
                break;
            const bool failed = again && !m_error.empty();
            m_next = unixNow() + kEvery;
            update(true);
            if (failed || !m_error.empty())
                break;
            again = m_work.valid() || m_dirty;
        }
        if (m_workShared)
            m_workShared->cancel = true;
    }
}
