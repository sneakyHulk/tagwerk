#pragma once

#include <array>
#include <atomic>
#include <cstdint>
#include <deque>
#include <optional>
#include <string>
#include <utility>
#include <vector>

#include "camera.h"
#include "core.h"
#include "text.h"

namespace tagwerk {
	enum class Nutrient { Kilojoule, Kcal, Fat, Saturated, Carbs, Sugar, Polyols, Fiber, Protein, Salt };
	constexpr std::size_t kNutrients = 10;
	const char* nameOf(Nutrient n);
	const char* unitOf(Nutrient n);

	// Ein Wert aus der Tabelle, je 100 g oder 100 ml, und wo er im Bild steht
	struct NutritionValue {
		double value = 0;         // wie gelesen
		bool comma_lost = false;  // ohne Komma gelesen, "81 g" kann also auch 8,1 g sein
		std::array<std::pair<float, float>, 4> corners;
	};
	// Was in einem einzelnen Bild steht. Leer: nicht gefunden
	std::array<std::optional<NutritionValue>, kNutrients> readTable(const std::vector<TextBox>& text);

	// Wie sicher ein Wert über die letzten Bilder ist
	struct NutritionRow {
		std::optional<double> value;          // der wahrscheinlichste, leer: noch keiner
		int supporting = 0;                   // so viele Bilder passen dazu
		bool sure = false;                    // genug, und nichts anderes kommt in Frage
		std::optional<NutritionValue> found;  // im zuletzt gelesenen Bild
	};

	// Was der Leser über die Tabelle weiß, für die Anzeige
	struct NutritionProgress {
		int width = 0, height = 0;    // vom Bild
		std::uint64_t timestamp = 0;  // vom zuletzt gelesenen Bild
		double took = 0;              // Rechenzeit in Millisekunden
		int frames = 0;               // so viele Bilder gelesen
		std::array<NutritionRow, kNutrients> rows;
		bool energyFits = false;             // kJ und kcal sind dasselbe
		bool sumFits = false;                // alle zusammen ergeben die Kalorien
		std::optional<Nutrition> nutrition;  // in diesem Bild erkannt, meistens leer
	};

	// Liest die Nährwerttabelle von der Packung über mehrere Bilder. Nur aus einem Thread benutzen.
	class NutritionReader {
	   public:
		static constexpr bool every_image = false;  // Text lesen dauert länger, als ein Kamerabild zu sehen ist

		// Nimmt das nächste Bild dazu und liefert, was er danach weiß. Bilder, die während des Lesens kamen, überspringt er.
		// timestamp: wann es aufgenommen wurde, Unix-Zeit in Mikrosekunden
		NutritionProgress add(const CameraImage& image, std::uint64_t timestamp);
		void finish() {  // es kommt kein Bild mehr
			finished = true;
			finished.notify_all();
		}

		// Aus jedem Thread
		void end() { ended = true; }                 // ab jetzt nichts mehr lesen, add() kehrt dann gleich zurück
		void wait() const { finished.wait(false); }  // bis finish()

	   private:
		struct Reading {
			std::uint64_t timestamp;
			std::array<std::optional<NutritionValue>, kNutrients> values;
		};
		// Welche Werte für eine Zeile in Frage kommen und wie viele Bilder dazu passen, die besten zuerst
		std::vector<std::pair<double, int>> candidates(Nutrient n) const;

		std::atomic<bool> ended = false, finished = false;
		std::deque<Reading> readings;  // die letzten Sekunden
		std::uint64_t next_read = 0;   // Bilder davor überspringen
		NutritionProgress progress;
	};
}  // namespace tagwerk
