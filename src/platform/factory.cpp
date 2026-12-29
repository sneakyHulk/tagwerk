// Setzt die Umsetzungen, die CMake ausgesucht hat, zu einer Plattform zusammen.
#include "providers.h"

namespace fett
{
    namespace
    {
        class System : public Platform
        {
        public:
            std::string device() const override { return provider::device(); }
            Http http() override { return provider::http(); }
            void openBrowser(const std::string& url) override { provider::openBrowser(url); }
            bool saveSecret(const std::string& key, const std::string& secret) override { return provider::saveSecret(key, secret); }
            std::optional<std::string> loadSecret(const std::string& key) override { return provider::loadSecret(key); }
            void removeSecret(const std::string& key) override { provider::removeSecret(key); }
            std::unique_ptr<Camera> camera() override { return provider::camera(); }
            Scan scanImageFile(const std::string& path, bool receipt) override { return provider::scanImageFile(path, receipt); }
            bool playSound(Sound sound) override { return provider::playSound(sound); }
            Frame decodeImage(const std::vector<std::uint8_t>& bytes, int maxSide) override { return provider::decodeImage(bytes, maxSide); }

        protected:
            std::vector<std::uint8_t> encodeJpeg(const Frame& frame, int maxSide) override { return provider::encodeJpeg(frame, maxSide); }
        };
    }

    std::shared_ptr<Platform> createPlatform() { return std::make_shared<System>(); }
}
