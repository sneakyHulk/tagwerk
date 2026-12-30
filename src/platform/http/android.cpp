#include "../providers.h"

#include <curl/curl.h>

#include <algorithm>
#include <filesystem>
#include <fstream>
#include <iterator>

namespace tagwerk::provider
{
    namespace
    {
        // Die Zertifikate, denen das Handy vertraut, als eine Datei im Speicher
        const std::string& certificates()
        {
            static const std::string all = []
            {
                std::string pem;
                for (const char* folder : {"/apex/com.android.conscrypt/cacerts", "/system/etc/security/cacerts"})
                {
                    std::error_code ec;
                    for (const auto& file : std::filesystem::directory_iterator(folder, ec))
                    {
                        std::ifstream in(file.path(), std::ios::binary);
                        const std::string text{std::istreambuf_iterator<char>(in), {}};
                        const size_t from = text.find("-----BEGIN CERTIFICATE-----");
                        const size_t to = text.find("-----END CERTIFICATE-----");
                        if (from != std::string::npos && to != std::string::npos && to > from)
                            pem += text.substr(from, to - from) + "-----END CERTIFICATE-----\n";
                    }
                    if (!pem.empty())
                        break;
                }
                return pem;
            }();
            return all;
        }

        constexpr size_t kMaxSize = 50'000'000;

        size_t onBody(char* data, size_t size, size_t count, void* to)
        {
            auto& body = static_cast<HttpAnswer*>(to)->body;
            if (body.size() + size * count > kMaxSize)
                return 0; // bricht ab
            body.append(data, size * count);
            return size * count;
        }

        size_t onHeader(char* data, size_t size, size_t count, void* to)
        {
            auto& answer = *static_cast<HttpAnswer*>(to);
            const std::string line(data, size * count);
            const size_t colon = line.find(':');
            if (line.starts_with("HTTP/"))
                answer.etag.clear(); // neue Antwort nach einer Umleitung
            else if (colon != std::string::npos)
            {
                std::string name = line.substr(0, colon);
                std::transform(name.begin(), name.end(), name.begin(), [](unsigned char c) { return char(std::tolower(c)); });
                const size_t from = line.find_first_not_of(" \t", colon + 1), to2 = line.find_last_not_of(" \t\r\n");
                const std::string value = from == std::string::npos || to2 < from ? "" : line.substr(from, to2 - from + 1);
                if (name == "oc-etag" || (name == "etag" && answer.etag.empty()))
                    answer.etag = value;
            }
            return size * count;
        }

        int onProgress(void* cancel, curl_off_t, curl_off_t, curl_off_t, curl_off_t)
        {
            return *static_cast<const std::atomic<bool>*>(cancel) ? 1 : 0;
        }

        HttpAnswer send(const HttpRequest& r, const std::atomic<bool>& cancel)
        {
            static const bool ready = curl_global_init(CURL_GLOBAL_DEFAULT) == CURLE_OK;
            CURL* c = ready ? curl_easy_init() : nullptr;
            if (!c)
                return {0, "", "", "Netzwerk nicht verfügbar"};
            HttpAnswer answer;
            const bool follow = r.follow && r.user.empty(); // mit Passwort nie zu einem anderen Server
            curl_easy_setopt(c, CURLOPT_URL, r.url.c_str());
            curl_easy_setopt(c, CURLOPT_PROTOCOLS_STR, "http,https");
            curl_easy_setopt(c, CURLOPT_REDIR_PROTOCOLS_STR, "http,https");
            curl_easy_setopt(c, CURLOPT_FOLLOWLOCATION, follow ? 1L : 0L);
            curl_easy_setopt(c, CURLOPT_MAXREDIRS, 5L);
            curl_easy_setopt(c, CURLOPT_NOSIGNAL, 1L);
            curl_easy_setopt(c, CURLOPT_CONNECTTIMEOUT, 10L);
            curl_easy_setopt(c, CURLOPT_LOW_SPEED_LIMIT, 1L); // so lange ganz ohne Daten
            curl_easy_setopt(c, CURLOPT_LOW_SPEED_TIME, follow ? 10L : 20L);
            curl_easy_setopt(c, CURLOPT_TIMEOUT, 120L);
            const std::string& pem = certificates();
            curl_blob trusted{const_cast<char*>(pem.data()), pem.size(), CURL_BLOB_NOCOPY};
            curl_easy_setopt(c, CURLOPT_CAINFO_BLOB, &trusted);
            curl_easy_setopt(c, CURLOPT_USERAGENT, "Tagwerk");
            curl_slist* headers = curl_slist_append(nullptr, "Expect:");
            if (std::none_of(r.headers.begin(), r.headers.end(), [](const auto& h) { return h.first == "Content-Type"; }))
                headers = curl_slist_append(headers, "Content-Type:"); // sonst behauptet curl, es sei ein Formular
            for (const auto& [name, value] : r.headers)
                headers = curl_slist_append(headers, (name + ": " + value).c_str());
            curl_easy_setopt(c, CURLOPT_HTTPHEADER, headers);
            if (!r.user.empty())
            {
                curl_easy_setopt(c, CURLOPT_HTTPAUTH, long(CURLAUTH_BASIC));
                curl_easy_setopt(c, CURLOPT_USERNAME, r.user.c_str());
                curl_easy_setopt(c, CURLOPT_PASSWORD, r.password.c_str());
            }
            if (!r.body.empty() || r.method == "PUT" || r.method == "POST")
            {
                curl_easy_setopt(c, CURLOPT_POSTFIELDSIZE_LARGE, curl_off_t(r.body.size()));
                curl_easy_setopt(c, CURLOPT_POSTFIELDS, r.body.data());
            }
            if (r.method == "HEAD")
                curl_easy_setopt(c, CURLOPT_NOBODY, 1L);
            else if (r.method != "GET" || !r.body.empty())
                curl_easy_setopt(c, CURLOPT_CUSTOMREQUEST, r.method.c_str());
            curl_easy_setopt(c, CURLOPT_WRITEFUNCTION, onBody);
            curl_easy_setopt(c, CURLOPT_WRITEDATA, &answer);
            curl_easy_setopt(c, CURLOPT_HEADERFUNCTION, onHeader);
            curl_easy_setopt(c, CURLOPT_HEADERDATA, &answer);
            curl_easy_setopt(c, CURLOPT_NOPROGRESS, 0L);
            curl_easy_setopt(c, CURLOPT_XFERINFOFUNCTION, onProgress);
            curl_easy_setopt(c, CURLOPT_XFERINFODATA, const_cast<std::atomic<bool>*>(&cancel));
            const CURLcode code = curl_easy_perform(c);
            long status = 0;
            curl_easy_getinfo(c, CURLINFO_RESPONSE_CODE, &status);
            if (code == CURLE_OK)
                answer.status = int(status);
            else
                answer = {0, "", "", code == CURLE_WRITE_ERROR ? "Datei zu groß" : curl_easy_strerror(code)};
            curl_slist_free_all(headers);
            curl_easy_cleanup(c);
            return answer;
        }
    }

    Http http() { return send; }
}
