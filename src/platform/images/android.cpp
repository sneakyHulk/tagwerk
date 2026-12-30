#include "../providers.h"

#include <android/bitmap.h>
#include <android/data_space.h>
#include <android/imagedecoder.h>

#include <algorithm>
#include <cmath>

namespace tagwerk::provider
{
    namespace
    {
        void swapRedBlue(std::vector<std::uint8_t>& pixels)
        {
            for (size_t i = 0; i + 3 < pixels.size(); i += 4)
                std::swap(pixels[i], pixels[i + 2]);
        }
    }

    Frame decodeImage(const std::vector<std::uint8_t>& bytes, int maxSide)
    {
        AImageDecoder* decoder = nullptr;
        if (bytes.empty() || AImageDecoder_createFromBuffer(bytes.data(), bytes.size(), &decoder) != ANDROID_IMAGE_DECODER_SUCCESS)
            return {};
        const AImageDecoderHeaderInfo* info = AImageDecoder_getHeaderInfo(decoder);
        const int w = AImageDecoderHeaderInfo_getWidth(info), h = AImageDecoderHeaderInfo_getHeight(info);
        const double scale = std::min(1.0, double(maxSide) / std::max({w, h, 1}));
        Frame f{std::max(1, int(std::lround(w * scale))), std::max(1, int(std::lround(h * scale))), {}};
        f.bgra.resize(size_t(f.width) * size_t(f.height) * 4);
        const bool ok = AImageDecoder_setAndroidBitmapFormat(decoder, ANDROID_BITMAP_FORMAT_RGBA_8888) == ANDROID_IMAGE_DECODER_SUCCESS &&
                        AImageDecoder_setTargetSize(decoder, f.width, f.height) == ANDROID_IMAGE_DECODER_SUCCESS &&
                        AImageDecoder_decodeImage(decoder, f.bgra.data(), size_t(f.width) * 4, f.bgra.size()) == ANDROID_IMAGE_DECODER_SUCCESS;
        AImageDecoder_delete(decoder);
        if (!ok)
            return {};
        swapRedBlue(f.bgra);
        return f;
    }

    std::vector<std::uint8_t> encodeJpeg(const Frame& frame, int maxSide)
    {
        // Verkleinern durch Mitteln, Android kann hier nur packen
        const double scale = std::min(1.0, double(maxSide) / std::max(frame.width, frame.height));
        const int w = std::max(1, int(std::lround(frame.width * scale))), h = std::max(1, int(std::lround(frame.height * scale)));
        std::vector<std::uint8_t> small(size_t(w) * size_t(h) * 4);
        for (int y = 0; y < h; ++y)
            for (int x = 0; x < w; ++x)
            {
                const int x0 = int(std::int64_t(x) * frame.width / w), x1 = std::max(x0 + 1, int(std::int64_t(x + 1) * frame.width / w));
                const int y0 = int(std::int64_t(y) * frame.height / h), y1 = std::max(y0 + 1, int(std::int64_t(y + 1) * frame.height / h));
                std::uint32_t sum[3]{};
                for (int yy = y0; yy < y1; ++yy)
                    for (int xx = x0; xx < x1; ++xx)
                        for (int c = 0; c < 3; ++c)
                            sum[c] += frame.bgra[(size_t(yy) * size_t(frame.width) + size_t(xx)) * 4 + size_t(c)];
                const std::uint32_t n = std::uint32_t((x1 - x0) * (y1 - y0));
                std::uint8_t* p = &small[(size_t(y) * size_t(w) + size_t(x)) * 4];
                p[0] = std::uint8_t(sum[2] / n);
                p[1] = std::uint8_t(sum[1] / n);
                p[2] = std::uint8_t(sum[0] / n);
                p[3] = 255;
            }
        AndroidBitmapInfo info{};
        info.width = std::uint32_t(w);
        info.height = std::uint32_t(h);
        info.stride = std::uint32_t(w) * 4;
        info.format = ANDROID_BITMAP_FORMAT_RGBA_8888;
        info.flags = ANDROID_BITMAP_FLAGS_ALPHA_OPAQUE;
        std::vector<std::uint8_t> out;
        const auto write = [](void* to, const void* data, size_t size)
        {
            const auto* p = static_cast<const std::uint8_t*>(data);
            static_cast<std::vector<std::uint8_t>*>(to)->insert(static_cast<std::vector<std::uint8_t>*>(to)->end(), p, p + size);
            return true;
        };
        if (AndroidBitmap_compress(&info, ADATASPACE_SRGB, small.data(), ANDROID_BITMAP_COMPRESS_FORMAT_JPEG, 80, &out, write) !=
            ANDROID_BITMAP_RESULT_SUCCESS)
            return {};
        return out;
    }
}
