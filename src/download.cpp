#include "download.h"
#include "log.h"

#include <algorithm>
#include <format>
#include <mutex>

namespace tagwerk
{
    namespace
    {
        std::mutex g_mutex;
        std::vector<std::future<void>> g_running;

        HttpAnswer get(const Http& http, const std::string& url, const std::atomic<bool>& cancel)
        {
            if (!http)
                return {0, "", "", "hier gibt es kein Netzwerk"};
            HttpRequest request;
            request.url = url;
            request.headers = {{"User-Agent", "Tagwerk/0.1"}};
            request.follow = true;
            return http(request, cancel);
        }

        std::string hostOf(const std::string& url)
        {
            const size_t from = url.find("://");
            return from == std::string::npos ? "?" : url.substr(from + 3, url.find('/', from + 3) - from - 3);
        }
    }

    void runBeside(std::function<void()> work)
    {
        std::lock_guard lock(g_mutex);
        std::erase_if(g_running, [](const auto& f) { return f.wait_for(std::chrono::seconds(0)) == std::future_status::ready; });
        g_running.push_back(std::async(std::launch::async, std::move(work)));
    }

    void finishDownloads()
    {
        std::vector<std::future<void>> rest;
        {
            std::lock_guard lock(g_mutex);
            rest.swap(g_running);
        }
        for (const auto& f : rest)
            f.wait();
    }

    void Download::start(const Http& http, const std::string& url)
    {
        m_job.run([http, url](const std::atomic<bool>& cancel)
        {
            HttpAnswer a = get(http, url, cancel);
            if (!cancel)
                logLine(std::format("{}: Antwort {}{}", hostOf(url), a.status, a.error.empty() ? "" : ", " + a.error));
            return Result{a.status, a.body.size() < 20'000'000 ? std::move(a.body) : std::string()};
        });
    }

    void ProductLookup::start(const Http& http, const std::string& barcode)
    {
        m_job.run([http, barcode](const std::atomic<bool>& cancel)
        {
            Result r;
            r.barcode = barcode;
            const HttpAnswer a = get(http, productUrl(barcode), cancel);
            r.online = a.status == 200 || a.status == 404; // 404: Produkt unbekannt
            if (!a.error.empty())
                r.error = a.error;
            else if (!r.online)
                r.error = "Antwort " + std::to_string(a.status) + " vom Server";
            if (cancel)
                return r;
            logLine(std::format("Barcode {}: Antwort {}, {} Bytes{}", barcode, a.status, a.body.size(),
                                r.error.empty() ? "" : ", " + r.error));
            if (r.online)
                r.product = parseProduct(a.body);
            if (!r.product || r.product->imageUrl.empty())
                return r;
            const HttpAnswer image = get(http, r.product->imageUrl, cancel);
            if (image.status == 200 && image.body.size() < 3'000'000)
                r.image.assign(image.body.begin(), image.body.end());
            else if (!cancel)
                logLine("Produktbild zu " + barcode + " konnte nicht geladen werden"); // ohne Bild geht es auch
            return r;
        });
    }
}
