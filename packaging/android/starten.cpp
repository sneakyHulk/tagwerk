// Startet die Android-App vom Mac aus, wie es sonst Android Studio macht.
//   android          öffnet die App und zeigt ihre Ausgabe. Stopp beendet auch die App.
//   android --debug  öffnet die App, sie wartet dann auf den Debugger von CLion
#include <arpa/inet.h>
#include <fcntl.h>
#include <poll.h>
#include <sys/socket.h>
#include <sys/wait.h>
#include <unistd.h>

#include <algorithm>
#include <cerrno>
#include <csignal>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <format>
#include <fstream>
#include <iterator>
#include <string>
#include <vector>

namespace
{
    namespace fs = std::filesystem;
    const std::string kSdk = ANDROID_SDK, kApp = "local.tagwerk", kPort = "5039", kInner = "5040";
    const std::string kAdb = kSdk + "/platform-tools/adb";
    std::string g_device;                        // Kennung des Geräts
    volatile std::sig_atomic_t g_stop = 0;

    pid_t begin(const std::vector<std::string>& command, int out, bool alone = false)
    {
        const pid_t child = fork();
        if (child != 0)
            return child;
        if (alone)
            setsid(); // läuft weiter, wenn dieses Programm endet
        if (out >= 0)
        {
            dup2(out, 1);
            dup2(out, 2);
        }
        std::vector<char*> args;
        for (const std::string& a : command)
            args.push_back(const_cast<char*>(a.c_str()));
        args.push_back(nullptr);
        execv(args[0], args.data());
        _exit(127);
    }

    // Wartet und liefert, was das Programm ausgibt. code: 0, wenn alles gut ging
    std::string run(const std::vector<std::string>& command, int* code = nullptr)
    {
        int pipes[2];
        if (pipe(pipes) != 0)
            return {};
        fcntl(pipes[0], F_SETFD, FD_CLOEXEC);
        const pid_t child = begin(command, pipes[1]);
        close(pipes[1]);
        std::string text;
        char part[4096];
        for (ssize_t n; (n = read(pipes[0], part, sizeof part)) != 0;)
            if (n > 0)
                text.append(part, size_t(n));
            else if (errno != EINTR)
                break;
        close(pipes[0]);
        int status = 1;
        while (waitpid(child, &status, 0) < 0 && errno == EINTR)
            ;
        if (code)
            *code = status;
        while (!text.empty() && (text.back() == '\n' || text.back() == '\r'))
            text.pop_back();
        return text;
    }

    std::vector<std::string> adbCommand(std::vector<std::string> args)
    {
        std::vector<std::string> all{kAdb, "-s", g_device};
        all.insert(all.end(), args.begin(), args.end());
        return all;
    }
    std::string adb(std::vector<std::string> args, int* code = nullptr) { return run(adbCommand(std::move(args)), code); }
    std::string shell(const std::string& command, int* code = nullptr) { return adb({"shell", command}, code); }

    [[noreturn]] void fail(const std::string& why)
    {
        std::fprintf(stderr, "%s\n", why.c_str());
        std::exit(1);
    }
    void say(const std::string& what)
    {
        std::printf("%s\n", what.c_str());
        std::fflush(stdout);
    }

    // Ein angeschlossenes Handy geht vor, sonst ein laufender Emulator
    std::string findDevice()
    {
        const std::string list = run({kAdb, "devices"});
        std::string emulator;
        for (size_t at = 0; at < list.size();)
        {
            const size_t end = std::min(list.find('\n', at), list.size());
            const std::string line = list.substr(at, end - at);
            at = end + 1;
            if (const size_t tab = line.find('\t'); tab != std::string::npos)
            {
                const std::string name = line.substr(0, tab), state = line.substr(tab + 1);
                if (state.starts_with("unauthorized"))
                    say("Bitte am Handy das USB-Debugging erlauben.");
                if (!state.starts_with("device"))
                    continue;
                if (!name.starts_with("emulator-"))
                    return name;
                emulator = name;
            }
        }
        return emulator;
    }

    void startEmulator()
    {
        const fs::path home = fs::path(std::getenv("HOME")) / ".android/avd";
        const std::string avd = ANDROID_GERAET;
        if (!fs::exists(home / (avd + ".ini")))
        {
            say("Virtuelles Handy wird angelegt ...");
            std::string image = ANDROID_ABBILD;
            for (char& c : image)
                if (c == '/')
                    c = ';';
            int code = 0;
            const std::string text = run({"/bin/sh", "-c", "echo no | \"$0\" create avd -n \"$1\" -k \"$2\" -d pixel_7",
                                          kSdk + "/cmdline-tools/latest/bin/avdmanager", avd, image}, &code);
            if (code != 0 || !fs::exists(home / (avd + ".ini")))
                fail("Das virtuelle Handy lässt sich nicht anlegen:\n" + text);
            std::ofstream(home / (avd + ".avd") / "config.ini", std::ios::app) << "hw.keyboard=yes\n"; // Tastatur des Macs benutzen
        }
        say("Emulator startet ...");
        const int log = open(ANDROID_ZIEL "/emulator.txt", O_WRONLY | O_CREAT | O_TRUNC | O_CLOEXEC, 0644);
        const bool hidden = std::getenv("TAGWERK_OHNE_FENSTER") != nullptr; // für Tests
        std::vector<std::string> command{kSdk + "/emulator/emulator", "-avd", avd, "-no-boot-anim"};
        // Das Umstellen der Sprache startet Android noch einmal neu, deshalb nur beim ersten Mal
        const fs::path german = home / (avd + ".avd") / "sprache-eingestellt";
        const bool translate = !fs::exists(german);
        if (translate)
            command.insert(command.end(), {"-change-locale", "de-DE"});
        if (hidden)
            command.insert(command.end(), {"-no-window", "-no-audio", "-no-snapshot"});
        const pid_t emulator = begin(command, log, true);
        std::string server;
        int steady = 0;
        for (int i = 0; i < 240 && !g_stop; ++i)
        {
            int status = 0;
            if (waitpid(emulator, &status, WNOHANG) == emulator)
                fail("Der Emulator ist gleich wieder beendet. Näheres: " ANDROID_ZIEL "/emulator.txt");
            g_device = findDevice();
            // Bereit ist es erst, wenn es eine Weile durchläuft, beim Umstellen der Sprache länger
            const std::string now = g_device.empty() ? "" : shell("[ $(getprop sys.boot_completed) = 1 ] && getprop persist.sys.locale | grep -q de && pidof system_server");
            steady = !now.empty() && now == server ? steady + 1 : 0;
            server = now;
            if (steady >= (translate ? 15 : 5))
            {
                std::ofstream(german) << "de-DE\n";
                shell("settings put secure show_ime_with_hard_keyboard 1"); // Bildschirmtastatur trotzdem zeigen
                return;
            }
            sleep(1);
        }
        fail("Der Emulator ist nicht fertig geworden. Näheres: " ANDROID_ZIEL "/emulator.txt");
    }

    // ---- Debugger: CLion spricht mit Anschluss 5039, dahinter 5040 geht es zum lldb-server auf dem Gerät.
    // Dazwischen nur eine Änderung: Android benutzt SIGSEGV im normalen Betrieb für sich selbst, LLDB würde
    // ständig anhalten. Der Server soll es deshalb gleich durchreichen. Echte Abstürze kommen danach als SIGABRT an.

    int socketTo(const std::string& port, bool listening)
    {
        const int s = socket(AF_INET, SOCK_STREAM, 0);
        fcntl(s, F_SETFD, FD_CLOEXEC);
        const int yes = 1;
        setsockopt(s, SOL_SOCKET, SO_REUSEADDR, &yes, sizeof yes);
        sockaddr_in at{};
        at.sin_family = AF_INET;
        at.sin_port = htons(std::uint16_t(std::stoi(port)));
        at.sin_addr.s_addr = htonl(INADDR_LOOPBACK); // nur dieser Mac
        const auto* address = reinterpret_cast<const sockaddr*>(&at);
        if (listening ? bind(s, address, sizeof at) != 0 || listen(s, 1) != 0 : connect(s, address, sizeof at) != 0)
        {
            close(s);
            return -1;
        }
        return s;
    }

    std::string passSegfaults(std::string data)
    {
        const std::string name = "$QPassSignals:";
        const size_t from = data.find(name), to = from == std::string::npos ? from : data.find('#', from);
        if (to == std::string::npos || to + 2 >= data.size())
            return data;
        std::string body = data.substr(from + 1, to - from - 1);
        body += body.back() == ':' ? "0b" : ";0b";
        unsigned sum = 0;
        for (const unsigned char c : body)
            sum += c;
        return data.substr(0, from + 1) + body + std::format("#{:02x}", sum & 255) + data.substr(to + 3);
    }

    void sendAll(int to, const std::string& data)
    {
        for (size_t done = 0; done < data.size();)
        {
            const ssize_t n = write(to, data.data() + done, data.size() - done);
            if (n <= 0)
                _exit(0);
            done += size_t(n);
        }
    }

    [[noreturn]] void relay(int door, const std::string& ticket)
    {
        std::signal(SIGPIPE, SIG_IGN);
        const auto current = []
        {
            std::ifstream in(ANDROID_ZIEL "/debugger.txt");
            return std::string{std::istreambuf_iterator<char>(in), {}};
        };
        pollfd waiting{door, POLLIN, 0};
        while (poll(&waiting, 1, 500) <= 0)
            if (current() != ticket) // inzwischen wurde neu gestartet
                _exit(0);
        const int clion = accept(door, nullptr, nullptr);
        close(door);
        const int device = socketTo(kInner, false);
        if (clion < 0 || device < 0)
            _exit(1);
        pollfd both[2]{{clion, POLLIN, 0}, {device, POLLIN, 0}};
        std::string part(1 << 16, '\0');
        while (poll(both, 2, -1) > 0)
            for (int i = 0; i < 2; ++i)
                if (both[i].revents != 0)
                {
                    const ssize_t n = read(both[i].fd, part.data(), part.size());
                    if (n <= 0)
                        _exit(0);
                    const std::string data = part.substr(0, size_t(n));
                    sendAll(both[1 - i].fd, i == 0 ? passSegfaults(data) : data);
                }
        _exit(0);
    }

    void prepareDebugger(const std::string& pid)
    {
        std::string server;
        for (const auto& f : fs::recursive_directory_iterator(kSdk + "/ndk/" ANDROID_NDK_VERSION "/toolchains/llvm/prebuilt",
                                                              fs::directory_options::skip_permission_denied))
            if (f.path().filename() == "lldb-server" && f.path().parent_path().filename() == "aarch64")
                server = f.path();
        int code = 0;
        adb({"push", server, "/data/local/tmp/tagwerk-lldb-server"}, &code);
        if (server.empty() || code != 0)
            fail("Der Debugger lässt sich nicht aufs Gerät kopieren.");
        shell("run-as " + kApp + " sh -c 'cp /data/local/tmp/tagwerk-lldb-server lldb-server && chmod 700 lldb-server'", &code);
        if (code != 0)
            fail("Der Debugger darf nicht in die App.");
        adb({"forward", "tcp:" + kInner, "tcp:" + kPort});
        adb({"pull", "/system/bin/app_process64", ANDROID_ZIEL "/app_process64"}); // Hauptprogramm jeder Android-App, das braucht LLDB
        const std::string ticket = pid + " " + std::to_string(getpid());
        std::ofstream(ANDROID_ZIEL "/debugger.txt") << ticket; // ein älterer Vermittler hört damit auf
        int door = -1;
        for (int i = 0; i < 40 && door < 0; ++i, usleep(100'000))
            door = socketTo(kPort, true);
        if (door < 0)
            fail("Anschluss " + kPort + " ist belegt. Läuft noch ein Debugger?");
        const int log = open(ANDROID_ZIEL "/lldb-server.txt", O_WRONLY | O_CREAT | O_TRUNC | O_CLOEXEC, 0644);
        begin(adbCommand({"shell", "run-as " + kApp + " ./lldb-server gdbserver 127.0.0.1:" + kPort + " --attach " + pid}), log, true);
        for (int i = 0; i < 100; ++i) // bereit, sobald er auf dem Anschluss lauscht (5039 = 13AF)
        {
            if (shell("cat /proc/net/tcp").find(":13AF 00000000:0000 0A") != std::string::npos)
            {
                if (fork() != 0)
                    return;
                setsid(); // läuft weiter, bis CLion fertig ist
                const int nothing = open("/dev/null", O_RDWR);
                for (int f = 0; f < 3; ++f)
                    dup2(nothing, f);
                relay(door, ticket);
            }
            usleep(100'000);
        }
        fail("Der Debugger startet nicht. Näheres: " ANDROID_ZIEL "/lldb-server.txt");
    }
}

int main(int argc, char** argv)
{
    const bool debug = argc > 1 && std::string(argv[1]) == "--debug";
    setenv("JAVA_HOME", ANDROID_JAVA, 1);
    setenv("ANDROID_HOME", ANDROID_SDK, 1);
    if (!fs::exists(kAdb))
        fail("Die Android-Werkzeuge sind neu dazugekommen. Bitte CMake einmal neu laden und noch einmal starten.");
    struct sigaction action{};
    action.sa_handler = [](int) { g_stop = 1; };
    for (const int s : {SIGINT, SIGTERM, SIGHUP})
        sigaction(s, &action, nullptr);

    // Der Dienst läuft weiter und hielte eine Pipe offen, deshalb ohne run()
    const int nothing = open("/dev/null", O_WRONLY | O_CLOEXEC);
    waitpid(begin({kAdb, "start-server"}, nothing), nullptr, 0);
    g_device = findDevice();
    if (g_device.empty())
        startEmulator();
    say("Gerät: " + shell("getprop ro.product.model") + " (" + g_device + ")");

    int code = 0;
    std::string installed;
    for (int i = 0; i < 60 && !g_stop; ++i, sleep(1))
    {
        installed = adb({"install", "-r", ANDROID_ZIEL "/tagwerk.apk"}, &code);
        if (code == 0 || installed.find("still booting") == std::string::npos)
            break;
    }
    if (code != 0)
        fail("Installieren hat nicht geklappt:\n" + installed);
    shell("am force-stop " + kApp);
    shell(std::string("setprop debug.tagwerk.warten ") + (debug ? "1" : "0"));
    const std::string started = shell("input keyevent KEYCODE_WAKEUP; wm dismiss-keyguard; am start -n " + kApp + "/android.app.NativeActivity", &code);
    std::string pid;
    for (int i = 0; i < 50 && pid.empty(); ++i, usleep(100'000))
        pid = shell("pidof " + kApp);
    if (code != 0 || pid.empty())
        fail("Die App startet nicht:\n" + started);

    if (debug)
    {
        prepareDebugger(pid);
        shell("setprop debug.tagwerk.warten 0"); // gilt nur für diesen Start
        say("Die App wartet auf den Debugger.");
        return 0;
    }
    say("Die App läuft. Hier steht, was sie meldet:");
    const pid_t log = begin(adbCommand({"logcat", "--pid=" + pid, "-v", "time", "tagwerk:V", "DEBUG:V", "libc:F", "*:E"}), -1);
    while (!g_stop && shell("pidof " + kApp) == pid)
        sleep(1);
    if (g_stop)
        shell("am force-stop " + kApp);
    else
        say("Die App wurde beendet.");
    kill(log, SIGTERM);
    waitpid(log, nullptr, 0);
    return 0;
}
