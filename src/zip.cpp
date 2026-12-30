#include "zip.h"

#include <zlib.h>

#include <vector>

namespace tagwerk
{
    namespace
    {
        constexpr size_t kMaxSize = 500'000'000; // kaputte Dateien sollen nicht den Speicher füllen

        std::string unpack(std::string_view packed, int windowBits)
        {
            z_stream z{};
            if (packed.empty() || packed.size() > kMaxSize || inflateInit2(&z, windowBits) != Z_OK)
                return {};
            z.next_in = reinterpret_cast<Bytef*>(const_cast<char*>(packed.data()));
            z.avail_in = uInt(packed.size());
            std::string out;
            std::vector<char> part(1 << 16);
            int state = Z_OK;
            while (state == Z_OK && out.size() <= kMaxSize)
            {
                z.next_out = reinterpret_cast<Bytef*>(part.data());
                z.avail_out = uInt(part.size());
                state = inflate(&z, Z_NO_FLUSH);
                out.append(part.data(), part.size() - z.avail_out);
            }
            inflateEnd(&z);
            return state == Z_STREAM_END ? out : std::string();
        }
    }

    std::string inflateRaw(std::string_view packed) { return unpack(packed, -MAX_WBITS); }
    std::string unpackGzip(const std::string& bytes) { return unpack(bytes, MAX_WBITS + 16); }
}
