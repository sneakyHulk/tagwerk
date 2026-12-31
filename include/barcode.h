#pragma once

#include <algorithm>
#include <array>
#include <atomic>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <string>
#include <utility>
#include <vector>

#include "camera.h"
#include "rules.h"

namespace tagwerk {
	// Eine Richtung im Bild als Vektor der Länge 1. Gerechnet wird überall damit, nie mit Winkeln.
	struct Direction {
		float x = 1, y = 0;

		static Direction of(float x, float y) {
			const float length = std::hypot(x, y);
			return length > 0 ? Direction{x / length, y / length} : Direction{};
		}
		Direction turned(float slope) const { return of(x - slope * y, y + slope * x); }  // ein Schritt voraus und slope zur Seite
		Direction halved() const { return x > -1 ? of(1 + x, y) : Direction{0, 1}; }      // die Mitte zwischen hier und (1, 0)
		float alike(const Direction& o) const { return x * o.x + y * o.y; }               // 1: gleich, 0: quer dazu, -1: entgegengesetzt
	};

	// Wo der Code im Bild ist: von der Mitte seines ersten Streifens zur Mitte des letzten
	struct BarcodePlace {
		float x1 = 0, y1 = 0, x2 = 0, y2 = 0;

		float x() const { return (x1 + x2) / 2; }
		float y() const { return (y1 + y2) / 2; }
		float length() const { return std::hypot(x2 - x1, y2 - y1); }
		Direction direction() const { return Direction::of(x2 - x1, y2 - y1); }
		BarcodePlace moved(float dx, float dy) const { return {x1 + dx, y1 + dy, x2 + dx, y2 + dy}; }
		BarcodePlace operator*(float f) const { return {x1 * f, y1 * f, x2 * f, y2 * f}; }
		BarcodePlace& operator+=(const BarcodePlace& o) {
			x1 += o.x1, y1 += o.y1, x2 += o.x2, y2 += o.y2;
			return *this;
		}
		// Wie weit die andere Stelle weg ist, gemessen an der Länge des Codes. Vorwärts und rückwärts gelesen ist dieselbe Stelle.
		float step(const BarcodePlace& o) const {
			const auto far = [&](float ax, float ay, float bx, float by) { return std::max(std::hypot(ax - x1, ay - y1), std::hypot(bx - x2, by - y2)); };
			return std::min(far(o.x1, o.y1, o.x2, o.y2), far(o.x2, o.y2, o.x1, o.y1)) / std::max(1.f, length());
		}
	};

	// Was der Leser nach einem Bild weiß
	struct BarcodeProgress {
		int width = 0, height = 0;                       // vom Bild
		std::uint64_t timestamp = 0;                     // vom Bild
		double took = 0;                                 // Rechenzeit in Millisekunden
		std::string code;                                // in diesem Bild erkannte Nummer, meistens leer
		std::string best;                                // wahrscheinlichste Nummer bisher, leer: noch keine
		std::vector<float> sure;                         // Wahrscheinlichkeit je Ziffer. Bei 13 Ziffern ohne die erste, sie folgt aus den anderen.
		float lead = 0, needed = rules::accept::kLead;   // Vorsprung vor der zweitbesten Nummer, und wie viel es sein muss
		int frames = 0;                                  // so viele Bilder angesehen
		int supporting = 0;                              // so viele davon sprechen für best
		int lines = 0;                                   // auf so vielen Linien der drei besten Bilder steht sie schon ganz
		bool found = false;                              // im letzten Bild war ein Code zu sehen
		bool tracked = false;                            // er war dort, wo er erwartet wurde
		bool legible = false;                            // und seine Ziffern waren schon in diesem Bild zu lesen
		std::array<std::pair<float, float>, 4> corners;  // Rahmen um den Code, x und y in Bildpunkten, nur wenn found
	};

	// Zwei timestamps in Mikrosekunden. Negativ, wenn to vor from liegt.
	inline double secondsBetween(std::uint64_t from, std::uint64_t to) { return double(std::int64_t(to - from)) / 1e6; }

	// Liest den Strichcode einer Packung (EAN-13, EAN-8, UPC) aus einem einzelnen Graubild, auf allen Systemen gleich.
	// Leer, wenn keiner sicher zu lesen ist. Der Code darf beliebig gedreht sein.
	std::string readBarcode(const std::uint8_t* gray, int width, int height, int stride);

	// Dasselbe für die laufende Kamera: verfolgt den Code und wertet mehrere Bilder gemeinsam aus. Auch wenn jedes für sich
	// zu unscharf ist, ergibt sich zusammen oft eine Nummer, und ein einzelner Lesefehler setzt sich nicht durch.
	class BarcodeReader {
	   public:
		static constexpr bool every_image = true;  // schnell genug für jedes Kamerabild

		BarcodeReader();
		~BarcodeReader();
		// Nimmt das nächste Bild dazu und liefert, was er danach weiß. Steht code darin, ist die Nummer erkannt, frühestens beim zweiten Bild.
		// timestamp: wann es aufgenommen wurde, Unix-Zeit in Mikrosekunden
		BarcodeProgress add(const CameraImage& image, std::uint64_t timestamp);
		void reset();
		void finish() {  // es kommt kein Bild mehr
			finished = true;
			finished.notify_all();
		}

		// Aus jedem Thread
		void end() { ended = true; }                 // ab jetzt nichts mehr lesen, add() kehrt dann gleich zurück
		void wait() const { finished.wait(false); }  // bis finish()

	   private:
		std::string read(const CameraImage& image, std::uint64_t timestamp);

		std::atomic<bool> ended = false, finished = false;
		struct Memory;
		std::unique_ptr<Memory> memory;
	};
}  // namespace tagwerk
