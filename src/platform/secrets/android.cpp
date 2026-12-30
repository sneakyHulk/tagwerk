// Zugangsdaten liegen im privaten Bereich der App. Andere Apps kommen dort nicht hin, und
// das Manifest schließt sie von Sicherungskopien aus.
#include "../providers.h"
#include "../system/android.h"

#include <fcntl.h>
#include <unistd.h>

#include <filesystem>
#include <format>
#include <fstream>
#include <iterator>

namespace tagwerk::provider
{
    namespace
    {
        std::string pathOf(const std::string& key)
        {
            std::string name;
            for (const unsigned char c : key)
                name += std::format("{:02x}", c);
            return std::string(android::activity->internalDataPath) + "/zugang/" + name;
        }
    }

    bool saveSecret(const std::string& key, const std::string& secret)
    {
        const std::string path = pathOf(key);
        std::error_code ec;
        std::filesystem::create_directories(std::filesystem::path(path).parent_path(), ec);
        const int file = open(path.c_str(), O_WRONLY | O_CREAT | O_TRUNC | O_CLOEXEC, 0600);
        if (file < 0)
            return false;
        const bool ok = write(file, secret.data(), secret.size()) == ssize_t(secret.size());
        return close(file) == 0 && ok;
    }

    std::optional<std::string> loadSecret(const std::string& key)
    {
        std::ifstream in(pathOf(key), std::ios::binary);
        if (!in)
            return std::nullopt;
        return std::string{std::istreambuf_iterator<char>(in), {}};
    }

    void removeSecret(const std::string& key)
    {
        std::error_code ec;
        std::filesystem::remove(pathOf(key), ec);
    }
}
