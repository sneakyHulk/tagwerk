#include "log.h"

#include <chrono>
#include <csignal>
#include <cstdlib>
#include <cstring>
#include <ctime>
#include <deque>
#include <exception>
#include <filesystem>
#include <format>
#include <fstream>
#include <mutex>
#ifdef __ANDROID__
#include <android/log.h>
#endif
#ifndef _WIN32
#include <fcntl.h>
#include <unistd.h>
#endif

namespace tagwerk
{
    namespace
    {
        std::mutex g_mutex;
        std::string g_path;
        char g_crashPath[1024] = ""; // im Absturz darf kein Speicher mehr geholt werden

        void rotate()
        {
            namespace fs = std::filesystem;
            std::error_code ec;
            if (const auto size = fs::file_size(g_path, ec); ec || size < 1'000'000)
                return;
            fs::path old(g_path);
            old.replace_filename(old.stem().string() + "-alt" + old.extension().string());
            fs::rename(g_path, old, ec);
        }

        extern "C" void onCrash(int signal)
        {
#ifndef _WIN32
            // Hier sind nur wenige Systemaufrufe erlaubt, deshalb kein logLine().
            if (const int file = open(g_crashPath, O_WRONLY | O_APPEND | O_CREAT, 0644); file >= 0)
            {
                char text[] = "ABSTURZ, Signal 00. Genaueres steht im Absturzbericht von macOS (Konsole, tagwerk)\n";
                text[16] = char('0' + signal / 10 % 10);
                text[17] = char('0' + signal % 10);
                [[maybe_unused]] const auto written = write(file, text, sizeof text - 1);
                close(file);
            }
#endif
            std::signal(signal, SIG_DFL);
            std::raise(signal);
        }
    }

    void openLog(const std::string& path)
    {
        std::lock_guard lock(g_mutex);
        std::error_code ec;
        std::filesystem::create_directories(std::filesystem::path(path).parent_path(), ec);
        g_path = path;
        if (path.size() < sizeof g_crashPath)
            std::memcpy(g_crashPath, path.c_str(), path.size() + 1);
        rotate();
    }

    void logLine(const std::string& text)
    {
#ifdef __ANDROID__
        __android_log_write(ANDROID_LOG_INFO, "tagwerk", text.c_str()); // so steht es auch in der Ausgabe von CLion
#endif
        std::lock_guard lock(g_mutex);
        if (g_path.empty())
            return;
        const auto now = std::chrono::system_clock::now();
        const std::time_t seconds = std::chrono::system_clock::to_time_t(now);
        const auto ms = std::chrono::duration_cast<std::chrono::milliseconds>(now.time_since_epoch()).count() % 1000;
        const std::tm t = *std::localtime(&seconds);
        std::string line = text;
        for (char& c : line) // eine Meldung bleibt eine Zeile
            if (c == '\n' || c == '\r')
                c = ' ';
        rotate();
        std::ofstream(g_path, std::ios::app)
            << std::format("{:04}-{:02}-{:02} {:02}:{:02}:{:02}.{:03}  {}\n", t.tm_year + 1900, t.tm_mon + 1, t.tm_mday,
                           t.tm_hour, t.tm_min, t.tm_sec, ms, line);
    }

    std::vector<std::string> lastLogLines(size_t count)
    {
        std::lock_guard lock(g_mutex);
        std::deque<std::string> lines;
        std::ifstream file(g_path);
        for (std::string line; std::getline(file, line);)
        {
            lines.push_back(line);
            if (lines.size() > count)
                lines.pop_front();
        }
        return {lines.begin(), lines.end()};
    }

    void logCrashes()
    {
        std::set_terminate([]
        {
            std::string what = "unbekannter Fehler";
            if (const auto error = std::current_exception())
                try
                {
                    std::rethrow_exception(error);
                }
                catch (const std::exception& e)
                {
                    what = e.what();
                }
                catch (...)
                {
                }
            logLine("ABSTURZ: " + what);
            std::abort();
        });
        for (const int signal : {SIGSEGV, SIGABRT, SIGILL, SIGFPE})
            std::signal(signal, onCrash);
#ifndef _WIN32
        std::signal(SIGBUS, onCrash);
        std::signal(SIGTRAP, onCrash);
#endif
    }
}
