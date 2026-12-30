#pragma once

#include "http.h"
#include "scan.h"

#include <chrono>
#include <cstdint>
#include <functional>
#include <future>
#include <memory>
#include <optional>
#include <string>
#include <vector>

namespace tagwerk
{
    // Startet work nebenher. Abgebrochene Aufträge dürfen noch auslaufen, ohne dass jemand darauf wartet.
    void runBeside(std::function<void()> work);
    void finishDownloads(); // vor dem Beenden, wenn alle Aufträge abgebrochen sind

    // Ein Auftrag nebenher. Es zählt nur der zuletzt gestartete, ältere werden abgebrochen.
    template <class T>
    class Beside
    {
    public:
        Beside() = default;
        ~Beside() { cancel(); }
        Beside(Beside&& o) noexcept : m_stop(std::move(o.m_stop)), m_result(std::move(o.m_result)) {}
        Beside& operator=(Beside&& o) noexcept
        {
            if (this != &o)
            {
                cancel();
                m_stop = std::move(o.m_stop);
                m_result = std::move(o.m_result);
            }
            return *this;
        }

        void run(std::function<T(const std::atomic<bool>& cancel)> work)
        {
            cancel();
            m_stop = std::make_shared<std::atomic<bool>>(false);
            auto promise = std::make_shared<std::promise<T>>();
            m_result = promise->get_future();
            runBeside([work = std::move(work), stop = m_stop, promise]
            {
                try
                {
                    promise->set_value(work(*stop));
                }
                catch (...)
                {
                    promise->set_exception(std::current_exception());
                }
            });
        }
        void cancel()
        {
            if (m_stop)
                *m_stop = true;
            m_stop.reset();
            m_result = {};
        }
        bool busy() const { return m_result.valid() && !ready(); }
        std::optional<T> take() // einmal, sobald es fertig ist
        {
            if (!m_result.valid() || !ready())
                return std::nullopt;
            m_stop.reset();
            try
            {
                return m_result.get();
            }
            catch (const std::exception&)
            {
                return T{};
            }
        }

    private:
        bool ready() const { return m_result.wait_for(std::chrono::seconds(0)) == std::future_status::ready; }
        std::shared_ptr<std::atomic<bool>> m_stop;
        std::future<T> m_result;
    };

    // Lädt eine Seite oder Datei, zum Beispiel den Speiseplan der Mensa
    class Download
    {
    public:
        struct Result
        {
            int status = 0; // HTTP-Status, 0: keine Verbindung
            std::string text;
        };
        void start(const Http& http, const std::string& url);
        void cancel() { m_job.cancel(); }
        bool busy() const { return m_job.busy(); }
        std::optional<Result> take() { return m_job.take(); }

    private:
        Beside<Result> m_job;
    };

    // Produktabfrage samt Bild bei Open Food Facts. Verschickt nur die Nummer des Barcodes.
    class ProductLookup
    {
    public:
        struct Result
        {
            std::string barcode;
            bool online = false;
            std::string error; // warum es nicht geklappt hat
            std::optional<Product> product;
            std::vector<std::uint8_t> image;
        };
        void start(const Http& http, const std::string& barcode);
        bool busy() const { return m_job.busy(); }
        std::optional<Result> take() { return m_job.take(); }

    private:
        Beside<Result> m_job;
    };
}
