#include "platform.h"

#include <algorithm>

namespace fett
{
    std::vector<std::uint8_t> Platform::encodeFrame(const Frame& frame, int maxSide)
    {
        if (frame.width <= 0 || frame.height <= 0 || frame.bgra.size() < size_t(frame.width) * size_t(frame.height) * 4)
            return {};
        return encodeJpeg(frame, maxSide);
    }

    std::vector<std::uint8_t> Platform::encodeSquare(const Frame& frame)
    {
        const int side = std::min(frame.width, frame.height);
        if (side <= 0 || frame.bgra.size() < size_t(frame.width) * size_t(frame.height) * 4)
            return {};
        Frame square{side, side, std::vector<std::uint8_t>(size_t(side) * size_t(side) * 4)};
        for (int y = 0; y < side; ++y)
        {
            const size_t from =
                (size_t((frame.height - side) / 2 + y) * size_t(frame.width) + size_t((frame.width - side) / 2)) * 4;
            std::copy_n(frame.bgra.begin() + std::ptrdiff_t(from), size_t(side) * 4,
                        square.bgra.begin() + std::ptrdiff_t(size_t(y) * size_t(side) * 4));
        }
        return encodeJpeg(square, 400);
    }

    CloudHooks cloudHooks(const std::shared_ptr<Platform>& platform)
    {
        CloudHooks h;
        h.http = platform->http();
        h.device = platform->device();
        h.openBrowser = [platform](const std::string& url) { platform->openBrowser(url); };
        h.saveSecret = [platform](const std::string& key, const std::string& secret) { return platform->saveSecret(key, secret); };
        h.loadSecret = [platform](const std::string& key) { return platform->loadSecret(key); };
        h.removeSecret = [platform](const std::string& key) { platform->removeSecret(key); };
        return h;
    }
}
