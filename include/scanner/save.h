#pragma once

#include <atomic>
#include <chrono>
#include <memory>
#include <optional>
#include <string>
#include <vector>

#include "camera.h"

struct AVCodecContext;
struct AVFormatContext;
struct AVFrame;
struct AVPacket;
struct AVStream;

namespace tagwerk::scanner {
	// Speichert die Bilder einer Aufnahme mit FFmpeg als Video, daneben in serie.json ihre Zeiten. Gepackt wird mit der Hardware, alle Bilder sind gleich groß.
	class Save {
	   public:
		struct Result {
			bool good = false;            // liegt vollständig auf der Platte
			int missing = 0;              // so viele Bilder kamen nicht mehr mit
			std::vector<double> seconds;  // Zeitpunkte der gespeicherten Bilder, ab 0
		};

		Save() : final_length(0), video_done(true) {}  // noch keine Aufnahme
		explicit Save(std::string path) : video_path(std::move(path)) {}
		~Save();
		Save(const Save&) = delete;
		Save& operator=(const Save&) = delete;

		void add(const std::shared_ptr<const CameraImage>& image);
		void finish();                                 // kein Bild mehr, die Datei wird fertig geschrieben
		void end() { final_length = seconds(); }       // die Aufnahme ist zu Ende, gespeichert wird noch
		void wait() const { video_done.wait(false); }  // bis alles gespeichert ist

		const std::string& path() const { return video_path; }  // leer: noch keine Aufnahme
		bool running() const { return !final_length; }          // es kommen noch Bilder dazu
		double seconds() const;                                 // so lang ist die Aufnahme bisher
		bool done() const { return video_done; }                // alles gespeichert
		const Result& result() const { return video_result; }   // erst wenn done()

	   private:
		bool open(const CameraImage& image);  // legt den Film an, passend zum ersten Bild
		bool write();                         // was schon gepackt ist

		const std::chrono::steady_clock::time_point begin_time = std::chrono::steady_clock::now();
		std::optional<double> final_length;  // steht am Ende fest
		// Ab hier nur im eigenen Thread
		const std::string video_path;
		AVFormatContext* video_file = nullptr;
		AVStream* video_track = nullptr;  // gehört video_file
		AVCodecContext* video_codec = nullptr;
		AVFrame* video_frame = nullptr;
		AVPacket* video_packet = nullptr;
		bool video_open = false;
		std::optional<std::uint64_t> first_timestamp;  // timestamp des ersten Bilds
		Result video_result;
		std::atomic<bool> video_done = false;
	};
}  // namespace tagwerk::scanner
