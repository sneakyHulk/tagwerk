#include "scanner/save.h"

#include "barcode.h"
#include "log.h"
#include "rules.h"

extern "C" {
#include <libavcodec/avcodec.h>
#include <libavformat/avformat.h>
}

#include <algorithm>
#include <cmath>
#include <filesystem>
#include <fstream>
#include <nlohmann/json.hpp>
#include <utility>

namespace tagwerk::scanner {
	namespace {
		constexpr int kTicks = 1000000;  // Zeiten in Mikrosekunden, wie timestamp
		constexpr int kRate = 30;        // ungefähr so viele Bilder je Sekunde

		// Die Hardware packt nur den Standard. Liegt Rot zuerst, wird es dafür getauscht.
		std::shared_ptr<const CameraImage> blueFirst(const std::shared_ptr<const CameraImage>& image) {
			if (image->order == ColorOrder::BlueRed) return image;
			auto bytes = std::make_unique<std::uint8_t[]>(imageBytes(image->width, image->height));
			std::uint8_t* to = std::ranges::copy(grayOf(*image), bytes.get()).out;
			const auto colors = colorsOf(*image);
			for (std::size_t i = 0; i < colors.size(); i += 2) {
				*to++ = colors[i + 1];
				*to++ = colors[i];
			}
			return std::make_shared<const CameraImage>(CameraImage{image->width, image->height, image->timestamp, image->mix, std::move(bytes)});
		}
	}  // namespace

	Save::~Save() {
		av_packet_free(&video_packet);
		av_frame_free(&video_frame);
		avcodec_free_context(&video_codec);
		if (video_file) avio_closep(&video_file->pb);
		avformat_free_context(video_file);
	}

	void Save::add(const std::shared_ptr<const CameraImage>& image) {
		if (!first_timestamp) {
			first_timestamp = image->timestamp;
			video_open = open(*image);
		}
		bool good = video_open && image->width == video_codec->width && image->height == video_codec->height;
		if (good) {
			// Kopiert nichts: FFmpeg liest direkt aus dem Bild und gibt es frei, wenn es fertig ist
			auto* owner = new std::shared_ptr<const CameraImage>(blueFirst(image));
			video_frame->width = image->width;
			video_frame->height = image->height;
			video_frame->format = AV_PIX_FMT_NV12;        // genau unser Format
			video_frame->color_range = AVCOL_RANGE_JPEG;  // volle Helligkeit, 0 bis 255
			video_frame->data[0] = const_cast<std::uint8_t*>(grayOf(**owner).data());
			video_frame->data[1] = const_cast<std::uint8_t*>(colorsOf(**owner).data());
			video_frame->linesize[0] = image->width;
			video_frame->linesize[1] = image->width / 2 * 2;
			video_frame->buf[0] = av_buffer_create(video_frame->data[0], imageBytes(image->width, image->height), [](void* p, std::uint8_t*) { delete static_cast<std::shared_ptr<const CameraImage>*>(p); }, owner, AV_BUFFER_FLAG_READONLY);
			video_frame->pts = std::int64_t(image->timestamp - *first_timestamp);
			good = avcodec_send_frame(video_codec, video_frame) == 0 && write();
			av_frame_unref(video_frame);
		}
		if (good)
			video_result.seconds.push_back(secondsBetween(*first_timestamp, image->timestamp));
		else
			++video_result.missing;
	}

	void Save::finish() {
		video_result.good = video_open && avcodec_send_frame(video_codec, nullptr) == 0 && write() && av_write_trailer(video_file) == 0 && !video_result.seconds.empty();
		if (video_file) avio_closep(&video_file->pb);  // erst jetzt liegt alles auf der Platte
		if (video_result.good) {
			std::ofstream out(std::filesystem::path(video_path).parent_path() / "serie.json");  // die richtige Nummer kann man später von Hand eintragen
			out << nlohmann::ordered_json{{"nummer", ""}, {"sekunden", video_result.seconds}}.dump(2) << "\n";
			out.close();
			video_result.good = bool(out);
		}
		video_done = true;
		video_done.notify_all();
	}

	bool Save::open(const CameraImage& image) {
		video_frame = av_frame_alloc();
		video_packet = av_packet_alloc();
		// Mac, Android, und Geräte ohne HEVC. Der erste, der hier geht, wird genommen.
		bool ready = false;
		const AVCodec* codec = nullptr;
		for (const char* encoder : {"hevc_videotoolbox", "hevc_mediacodec", "h264_mediacodec"}) {
			codec = avcodec_find_encoder_by_name(encoder);
			if (!codec) continue;
			avcodec_free_context(&video_codec);
			video_codec = avcodec_alloc_context3(codec);
			video_codec->width = image.width;
			video_codec->height = image.height;
			video_codec->pix_fmt = AV_PIX_FMT_NV12;
			video_codec->color_range = AVCOL_RANGE_JPEG;
			video_codec->colorspace = image.mix == ColorMix::Bt709 ? AVCOL_SPC_BT709 : AVCOL_SPC_SMPTE170M;
			video_codec->time_base = {1, kTicks};
			video_codec->framerate = {kRate, 1};
			video_codec->gop_size = kRate;  // jede Sekunde ein volles Bild
			video_codec->max_b_frames = 0;
			if (codec->id == AV_CODEC_ID_HEVC) video_codec->codec_tag = MKTAG('h', 'v', 'c', '1');  // sonst öffnet QuickTime den Film nicht
			video_codec->flags |= AV_CODEC_FLAG_QSCALE | AV_CODEC_FLAG_GLOBAL_HEADER;
			video_codec->global_quality = int(std::lround(rules::record::kQuality * 100 * FF_QP2LAMBDA));     // danach richtet sich der Mac
			video_codec->bit_rate = std::llround(rules::record::kBits * image.width * image.height * kRate);  // und danach Android
			ready = avcodec_open2(video_codec, codec, nullptr) >= 0;
			if (ready) break;
		}
		ready = ready && avformat_alloc_output_context2(&video_file, nullptr, "mp4", video_path.c_str()) >= 0;
		if (ready) {
			video_track = avformat_new_stream(video_file, codec);
			video_track->time_base = video_codec->time_base;
			ready = avcodec_parameters_from_context(video_track->codecpar, video_codec) >= 0 && avio_open(&video_file->pb, video_path.c_str(), AVIO_FLAG_WRITE) >= 0 && avformat_write_header(video_file, nullptr) >= 0;
		}
		logLine(ready ? std::string("Video: ") + codec->name : "Video: FFmpeg konnte den Film nicht anlegen");
		return ready;
	}

	bool Save::write() {
		int state = 0;
		while ((state = avcodec_receive_packet(video_codec, video_packet)) == 0) {
			if (!video_packet->duration) video_packet->duration = kTicks / kRate;  // ohne Dauer fiele das letzte Bild beim Abspielen weg
			av_packet_rescale_ts(video_packet, video_codec->time_base, video_track->time_base);
			video_packet->stream_index = video_track->index;
			if (av_interleaved_write_frame(video_file, video_packet) < 0) return false;
		}
		return state == AVERROR(EAGAIN) || state == AVERROR_EOF;
	}

	double Save::seconds() const { return final_length ? *final_length : std::chrono::duration<double>(std::chrono::steady_clock::now() - begin_time).count(); }
}  // namespace tagwerk::scanner
