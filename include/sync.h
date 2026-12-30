#pragma once

#include "core.h"
#include "http.h"

#include <atomic>
#include <functional>
#include <future>
#include <memory>
#include <map>
#include <optional>
#include <set>
#include <string>
#include <utility>
#include <vector>

namespace tagwerk
{
    // ---- Zusammenführen, ohne Netzwerk

    // Führt zwei Stände einer JSON-Datei Eintrag für Eintrag zusammen. base: letzter gemeinsamer Stand, leer: keiner.
    // Neues bleibt auf beiden Seiten erhalten, Gelöschtes bleibt gelöscht, Geändertes schlägt Gelöschtes.
    // Haben beide dasselbe geändert, gilt mine, ohne gemeinsamen Stand theirs. Leer, wenn etwas nicht lesbar ist.
    std::optional<std::string> mergeFile(const std::string& name, const std::optional<std::string>& base,
                                         const std::string& mine, const std::string& theirs);
    bool sameJson(const std::string& a, const std::string& b);

    // ---- Server

    std::string urlPart(const std::string& text);                          // für die Adresse kodiert
    // "tagwerk.example.de/" -> "https://tagwerk.example.de". Leer: ungültig oder unverschlüsselt.
    std::string serverAddress(const std::string& typed);

    namespace cloud
    {
        struct Memory;
    }

    struct CloudAccount
    {
        std::string server, login, id; // login: E-Mail, id: Kennung des Kontos
        std::string device = "";       // steht in der Historie dabei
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
        std::string token;
        std::string folder; // Datenordner
        std::map<std::string, std::string> local;
        bool fresh = false; // hier ist noch nichts eingetragen, dann gilt der Server
        SyncState state;
        std::shared_ptr<cloud::Memory> memory = {}; // was vom letzten Mal noch bekannt ist, leer: alles holen
    };
    struct SyncDone
    {
        bool ok = false, denied = false;
        std::string error;
        SyncState state;                   // base: so steht es jetzt auf dem Server
        std::set<std::string> synced;      // diese Dateien sind wirklich abgeglichen
        int sent = 0, received = 0;        // Dateien
        bool pictures = false;             // neue Bilder geladen
        std::shared_ptr<cloud::Memory> memory = {};
    };
    SyncDone syncOnce(const SyncJob& job, const Http& http, const std::atomic<bool>& cancel);

    // ---- Ablauf in der App

    struct CloudHooks
    {
        Http http;
        std::function<bool(const std::string& key, const std::string& secret)> saveSecret; // Schlüsselbund
        std::function<std::optional<std::string>(const std::string& key)> loadSecret;
        std::function<void(const std::string& key)> removeSecret;
        std::string device = "Tagwerk";
    };

    class CloudSync
    {
    public:
        CloudSync(Store& store, CloudHooks hooks);
        ~CloudSync();
        CloudSync(const CloudSync&) = delete;
        CloudSync& operator=(const CloudSync&) = delete;

        void connect(const std::string& address, const std::string& mail, const std::string& password);
        // Legt vorher ein Konto an. code: Einladungscode, den der Server verlangt
        void create(const std::string& address, const std::string& mail, const std::string& password, const std::string& code);
        // Danach müssen sich alle anderen Geräte neu anmelden
        void changePassword(const std::string& old, const std::string& fresh);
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
            std::string token, error;
        };
        struct Shared
        {
            std::atomic<bool> cancel = false;
        };
        struct Work
        {
            SyncDone done;
            std::string token;
            bool renewed = false;
        };
        void start();
        void login(std::function<std::string(const std::atomic<bool>&)> before, CloudAccount account, std::string password);
        bool apply();

        Store& m_store;
        CloudHooks m_hooks;
        std::optional<CloudAccount> m_account;
        SyncState m_state;
        std::shared_ptr<cloud::Memory> m_memory;
        std::string m_token, m_error;
        std::shared_ptr<Shared> m_loginShared, m_workShared;
        std::future<Login> m_login;
        std::future<Work> m_work;
        std::map<std::string, std::string> m_sentLocal; // Stand, mit dem der laufende Abgleich begonnen hat
        std::optional<SyncDone> m_done;
        long long m_last = 0, m_next = 0, m_renewed = 0; // Unix-Zeit
        bool m_dirty = false, m_denied = false;
    };
}
