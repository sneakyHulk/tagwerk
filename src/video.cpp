#include "video.h"

extern "C" {
#include <libavcodec/avcodec.h>
#include <libavformat/avformat.h>
}

#include <algorithm>
#include <cstddef>
#include <utility>

namespace tagwerk {
	namespace {
		struct Free {
			void operator()(AVCodecContext* p) const { avcodec_free_context(&p); }
			void operator()(AVFrame* p) const { av_frame_free(&p); }
			void operator()(AVPacket* p) const { av_packet_free(&p); }
		};

		// Als unser Bild, ohne Lücken. Leer: ein Format, das hier nie aufgenommen wird
		std::shared_ptr<const CameraImage> imageOf(const AVFrame& f) {
			if (f.format != AV_PIX_FMT_YUV420P && f.format != AV_PIX_FMT_YUVJ420P) return nullptr;
			auto bytes = std::make_unique<std::uint8_t[]>(imageBytes(f.width, f.height));
			const bool full = f.color_range == AVCOL_RANGE_JPEG || f.format == AV_PIX_FMT_YUVJ420P;
			// Manche Filme nutzen nur 16 bis 235 (Farben bis 240)
			const auto light = [&](int v) { return std::uint8_t(full ? v : std::clamp((v - 16) * 255 / 219, 0, 255)); };
			const auto color = [&](int v) { return std::uint8_t(full ? v : std::clamp(128 + (v - 128) * 255 / 224, 0, 255)); };
			std::uint8_t* to = bytes.get();
			for (int y = 0; y < f.height; ++y) to = std::transform(f.data[0] + std::ptrdiff_t(y) * f.linesize[0], f.data[0] + std::ptrdiff_t(y) * f.linesize[0] + f.width, to, light);
			for (int y = 0; y < f.height / 2; ++y)
				for (int x = 0; x < f.width / 2; ++x)
					for (const int part : {1, 2}) *to++ = color(f.data[part][std::ptrdiff_t(y) * f.linesize[part] + x]);
			return std::make_shared<const CameraImage>(CameraImage{f.width, f.height, 0, f.colorspace == AVCOL_SPC_BT709 ? ColorMix::Bt709 : ColorMix::Bt601, std::move(bytes)});
		}
	}  // namespace

	bool readVideo(const std::string& path, const std::function<bool(const std::shared_ptr<const CameraImage>&)>& each) {
		AVFormatContext* opened = nullptr;
		if (avformat_open_input(&opened, path.c_str(), nullptr, nullptr) < 0) return false;
		const auto close = [](AVFormatContext* p) { avformat_close_input(&p); };
		const std::unique_ptr<AVFormatContext, decltype(close)> file(opened, close);
		const AVCodec* codec = nullptr;
		const int stream = avformat_find_stream_info(file.get(), nullptr) < 0 ? -1 : av_find_best_stream(file.get(), AVMEDIA_TYPE_VIDEO, -1, -1, &codec, 0);
		if (stream < 0) return false;
		const std::unique_ptr<AVCodecContext, Free> decoder(avcodec_alloc_context3(codec));
		avcodec_parameters_to_context(decoder.get(), file->streams[stream]->codecpar);
		decoder->thread_count = 0;  // so viele, wie der Rechner hat
		if (avcodec_open2(decoder.get(), codec, nullptr) < 0) return false;
		const std::unique_ptr<AVPacket, Free> packet(av_packet_alloc());
		const std::unique_ptr<AVFrame, Free> frame(av_frame_alloc());
		for (bool more = true; more;) {
			more = av_read_frame(file.get(), packet.get()) >= 0;
			if (more && packet->stream_index != stream) {
				av_packet_unref(packet.get());
				continue;
			}
			const int sent = avcodec_send_packet(decoder.get(), more ? packet.get() : nullptr);  // am Ende noch den Rest holen
			av_packet_unref(packet.get());
			if (sent < 0) return false;
			while (avcodec_receive_frame(decoder.get(), frame.get()) == 0) {
				const auto image = imageOf(*frame);
				if (!image) return false;
				if (!each(image)) return true;
			}
		}
		return true;
	}
}  // namespace tagwerk
