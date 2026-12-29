#pragma once

#include "core.h"
#include "http.h"

#include <atomic>
#include <functional>
#include <future>
#include <memory>
#include <mutex>
#include <map>
#include <optional>
#include <set>
#include <string>
#include <utility>
#include <vector>

namespace fett
{
    // ---- Zusammenführen, ohne Netzwerk

    // Führt zwei Stände einer JSON-Datei Eintrag für Eintrag zusammen. base: letzter gemeinsamer Stand, leer: keiner.
    // Neues bleibt auf beiden Seiten erhalten, Gelöschtes bleibt gelöscht, Geändertes schlägt Gelöschtes.
    // Haben beide dasselbe geändert, gilt mine, ohne gemeinsamen Stand theirs. Leer, wenn etwas nicht lesbar ist.
    std::optional<std::string> mergeFile(const std::string& name, const std::optional<std::string>& base,
                                         const std::string& mine, const std::string& theirs);
    bool sameJson(const std::string& a, const std::string& b);

    // ---- WebDAV

    std::map<std::string, std::string> readListing(const std::string& xml, std::set<std::string>* folders = nullptr); // Dateiname -> ETag
    std::string urlPart(const std::string& text);                          // für die Adresse kodiert
    // "cloud.example.de/index.php/apps/files" -> "https://cloud.example.de". Leer: ungültig oder unverschlüsselt.
    std::string serverAddress(const std::string& typed);

    struct CloudAccount
    {
        std::string server, user, login; // user: Kennung im Pfad, login: Name zum Anmelden
        bool ownApp = false; // über unsere Nextcloud-App, dann ist das Passwort ein Schlüssel nur für ihren Bereich
        std::string key() const { return login + "@" + server; }
    };

    // Stand nach dem letzten Abgleich
    struct SyncState
    {
        struct Picture
        {
            std::string etag, hash;
        };
        std::map<std::string, std::string> base, etags;
        std::map<std::string, Picture> pictures;
        bool converted = false; // stammt noch aus einer älteren Datenversion
    };

    struct SyncJob
    {
        CloudAccount account;
        std::string password;
        std::string folder; // Datenordner
        std::map<std::string, std::string> local;
        bool fresh = false; // hier ist noch nichts eingetragen, dann gilt der Server
        SyncState state;
    };
    struct SyncDone
    {
        bool ok = false, denied = false;
        std::string error;
        SyncState state;                   // base: so steht es jetzt auf dem Server
        std::set<std::string> synced;      // diese Dateien sind wirklich abgeglichen
        int sent = 0, received = 0;        // Dateien
        bool pictures = false;             // neue Bilder geladen
    };
    SyncDone syncOnce(const SyncJob& job, const Http& http, const std::atomic<bool>& cancel);

    // ---- Ablauf in der App

    struct CloudHooks
    {
        Http http;
        std::function<void(const std::string& url)> openBrowser;
        std::function<bool(const std::string& key, const std::string& secret)> saveSecret; // Schlüsselbund
        std::function<std::optional<std::string>(const std::string& key)> loadSecret;
        std::function<void(const std::string& key)> removeSecret;
        std::string device = "Fett"; // so heißt die App in den Nextcloud-Einstellungen
    };

    class CloudSync
    {
    public:
        CloudSync(Store& store, CloudHooks hooks);
        ~CloudSync();
        CloudSync(const CloudSync&) = delete;
        CloudSync& operator=(const CloudSync&) = delete;

        void connect(const std::string& address); // öffnet die Anmeldung von Nextcloud im Browser
        void cancelLogin();
        void disconnect();
        void touch(); // hier hat sich etwas geändert
        void syncNow();
        // In jedem Bild. mayApply: gerade ist kein Formular offen. True: die Daten wurden neu geladen.
        bool update(bool mayApply);
        void finish(double seconds); // vor dem Beenden, wartet höchstens so lange

        bool connected() const { return m_account.has_value(); }
        bool loggingIn() const { return m_login.valid(); }
        bool busy() const { return m_work.valid(); }
        bool waiting() const { return m_done.has_value(); } // fertig, aber ein Formular ist noch offen
        const CloudAccount& account() const { return *m_account; }
        const std::string& error() const { return m_error; }
        long long last() const { return m_last; } // letzter Abgleich, 0: in dieser Sitzung noch keiner

    private:
        struct Login
        {
            CloudAccount account;
            std::string password, error;
        };
        struct Shared
        {
            std::atomic<bool> cancel = false;
            std::mutex mutex;
            std::string url; // im Browser zu öffnen
        };
        struct Work
        {
            SyncDone done;
            std::string password;
        };
        void start();
        bool apply();

        Store& m_store;
        CloudHooks m_hooks;
        std::optional<CloudAccount> m_account;
        SyncState m_state;
        std::string m_password, m_error;
        std::shared_ptr<Shared> m_loginShared, m_workShared, m_leaveShared;
        std::future<Login> m_login;
        std::future<Work> m_work;
        std::future<void> m_leave; // Abmelden beim Server
        std::map<std::string, std::string> m_sentLocal; // Stand, mit dem der laufende Abgleich begonnen hat
        std::optional<SyncDone> m_done;
        long long m_last = 0, m_next = 0; // Unix-Zeit
        bool m_dirty = false, m_denied = false;
    };
}
