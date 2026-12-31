#pragma once

#include <atomic>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <rpp/rpp.hpp>
#include <span>
#include <string>
#include <utility>
#include <vector>

#include "camera_devices.h"

namespace tagwerk {
	// Fertiges Farbbild, 4 Bytes je Punkt. Wird nur als Zeiger weitergegeben und nach dem Anlegen nicht mehr verändert.
	struct Frame {
		Frame(int w, int h) : width(w), height(h), bgra(std::size_t(w) * std::size_t(h) * 4) {}
		int width, height;
		std::vector<std::uint8_t> bgra;
	};

	// Nach welcher Formel aus Helligkeit, Blau und Rot wieder Farben werden
	enum class ColorMix {
		Bt601,  // wie bei JPEG, so liefert es Android
		Bt709   // wie bei HD-Video, so kann es vom Mac kommen
	};

	// Welche Farbe zuerst liegt. Das Bild bleibt so, wie die Kamera es liefert.
	enum class ColorOrder {
		BlueRed,  // Standard (NV12), so liefert es der Mac
		RedBlue   // so liefern es viele Handys (NV21)
	};

	// Ein Bild, so wie es Kameras am Mac und auf Android von sich aus liefern (YUV), richtig herum und ohne Lücken. Wird nur
	// als std::shared_ptr<const CameraImage> weitergegeben und nie kopiert. Ein Farbbild macht daraus scanner::colorOf.
	struct CameraImage {
		int width = 0, height = 0;
		std::uint64_t timestamp = 0;  // wann es aufgenommen wurde, Unix-Zeit in Mikrosekunden. 0: aus einer Datei
		ColorMix mix = ColorMix::Bt601;
		std::unique_ptr<const std::uint8_t[]> bytes;  // Helligkeit, dann abwechselnd Blau und Rot
		ColorOrder order = ColorOrder::BlueRed;
	};
	constexpr std::size_t lightBytes(int width, int height) { return std::size_t(width) * std::size_t(height); }
	constexpr std::size_t colorBytes(int width, int height) { return 2 * std::size_t(width / 2) * std::size_t(height / 2); }  // je 2 x 2 Punkte einmal Blau und Rot
	constexpr std::size_t imageBytes(int width, int height) { return lightBytes(width, height) + colorBytes(width, height); }

	// Zeigen nur in den Block, kopiert wird nichts. Gelten, solange es das Bild gibt.
	inline std::span<const std::uint8_t> grayOf(const CameraImage& i) { return {i.bytes.get(), lightBytes(i.width, i.height)}; }
	inline std::span<const std::uint8_t> colorsOf(const CameraImage& i) { return {i.bytes.get() + lightBytes(i.width, i.height), colorBytes(i.width, i.height)}; }

	// Liefert nur Bilder, im Thread des Systems. Wie sie arbeitet, steht je System in src/camera: mac.mm, android.cpp, none.cpp.
	class Camera {
	   public:
		enum class State {
			Off,
			Asking,  // das System fragt gerade nach der Erlaubnis
			Running,
			Denied,
			Failed
		};
		Camera();
		~Camera();  // danach ist die Kamera sicher aus
		Camera(const Camera&) = delete;
		Camera& operator=(const Camera&) = delete;

		bool available() const;
		State state() const;

		// Ab jetzt gehen die Bilder an diese Kette. Vorher alle anhängen, während Bilder kommen, verträgt RPP das nicht.
		// Die vorige endet: Jeder arbeitet noch ab, was bei ihm wartet, dann hört sein Thread auf
		void connect(std::shared_ptr<const rpp::subjects::serialized_publish_subject<std::shared_ptr<const CameraImage>>> new_subject) { std::atomic_exchange(&images_subject, std::move(new_subject))->get_observer().on_completed(); }
		void start(const CameraDevice& device) { open(device.id); }
		void stop() {  // die Kette endet auch, ein spätes Bild lässt RPP dann einfach fallen
			close();
			images_subject->get_observer().on_completed();
		}

	   private:
		void open(const std::string& deviceId);  // kehrt gleich zurück. Leer: keine gefunden, dann versucht es das System mit seiner eigenen Wahl
		void close();

		// Hier gibt das System jedes Bild hinein, in seinem Thread
		std::shared_ptr<const rpp::subjects::serialized_publish_subject<std::shared_ptr<const CameraImage>>> images_subject = std::make_shared<const rpp::subjects::serialized_publish_subject<std::shared_ptr<const CameraImage>>>();
		struct System;
		const std::unique_ptr<System> system;
	};
}  // namespace tagwerk
