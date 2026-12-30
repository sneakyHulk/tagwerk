#include "uuid.h"

#include <array>
#include <bit>
#include <cstdint>
#include <format>
#include <random>
#include <span>

namespace tagwerk
{
    namespace
    {
        using Bytes = std::array<std::uint8_t, 16>;

        std::string write(Bytes b, int version)
        {
            b[6] = std::uint8_t((b[6] & 0x0F) | version << 4);
            b[8] = std::uint8_t((b[8] & 0x3F) | 0x80);
            std::string out;
            for (size_t i = 0; i < b.size(); ++i)
                out += (i == 4 || i == 6 || i == 8 || i == 10 ? "-" : "") + std::format("{:02x}", b[i]);
            return out;
        }

        // SHA-1 schreibt die Norm für Version 5 vor. Hier geht es nur um gleiche Kennungen, nicht um Sicherheit.
        std::array<std::uint32_t, 5> sha1(std::string data)
        {
            std::array<std::uint32_t, 5> h{0x67452301, 0xEFCDAB89, 0x98BADCFE, 0x10325476, 0xC3D2E1F0};
            const std::uint64_t bits = data.size() * 8;
            data += char(0x80);
            while (data.size() % 64 != 56)
                data += '\0';
            for (int i = 7; i >= 0; --i)
                data += char(bits >> (8 * i) & 0xFF);
            for (size_t block = 0; block < data.size(); block += 64)
            {
                std::array<std::uint32_t, 80> w{};
                for (size_t i = 0; i < 64; ++i)
                    w[i / 4] = w[i / 4] << 8 | std::uint8_t(data[block + i]);
                for (size_t i = 16; i < 80; ++i)
                    w[i] = std::rotl(w[i - 3] ^ w[i - 8] ^ w[i - 14] ^ w[i - 16], 1);
                auto [a, b, c, d, e] = h;
                for (size_t i = 0; i < 80; ++i)
                {
                    const std::uint32_t f = i < 20 ? (b & c) | (~b & d) : i < 40 ? b ^ c ^ d : i < 60 ? (b & c) | (b & d) | (c & d) : b ^ c ^ d;
                    const std::uint32_t k = i < 20 ? 0x5A827999 : i < 40 ? 0x6ED9EBA1 : i < 60 ? 0x8F1BBCDC : 0xCA62C1D6;
                    const std::uint32_t next = std::rotl(a, 5) + f + e + k + w[i];
                    e = d;
                    d = c;
                    c = std::rotl(b, 30);
                    b = a;
                    a = next;
                }
                h = {h[0] + a, h[1] + b, h[2] + c, h[3] + d, h[4] + e};
            }
            return h;
        }
    }

    std::string newUuid()
    {
        std::random_device random;
        Bytes b;
        for (std::uint8_t& x : b)
            x = std::uint8_t(random());
        return write(b, 4);
    }

    std::string uuidFor(const std::string& text)
    {
        // Eigener Namensraum der App, darf sich nie ändern
        static constexpr Bytes space{0x8d, 0x1f, 0x6a, 0x52, 0x3c, 0x7b, 0x4e, 0x90, 0xa6, 0x15, 0xfe, 0x77, 0x02, 0xb4, 0xd9, 0x3e};
        const auto h = sha1(std::string(space.begin(), space.end()) + text);
        Bytes b;
        for (size_t i = 0; i < b.size(); ++i)
            b[i] = std::uint8_t(h[i / 4] >> (24 - 8 * (i % 4)));
        return write(b, 5);
    }
}
