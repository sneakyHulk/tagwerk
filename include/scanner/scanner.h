#pragma once

#include <atomic>
#include <future>

#include "scanner/barcode_image_viewer.h"
#include "scanner/nutrition_image_viewer.h"
#include "scanner/save.h"

namespace tagwerk {
	// Verbindet die Teile zu einer RPP-Kette:
	//
	//   Kamera ──┬── Reader ── details ─────────┬── details_subject      für die Seite
	//            │                              │
	//            ├───────── zip oder latest ────┴── Viewer               Vorschau mit Rahmen
	//            └── Save                                                Video, nur beim Aufnehmen
	//
	// Alle bekommen dasselbe YUV-Bild, jeder in seinem eigenen Thread. Die Kamera gibt den Takt vor: Geht sie an, läuft die
	// Kette, geht sie aus, endet sie. Beim Aufnehmen und danach gibt es je eine neue. Alles nur aus einem Thread aufrufen.
	//
	// Reader ist der BarcodeReader oder der NutritionReader, Details, was er liefert, und Viewer zeigt beides. Ist der Leser
	// langsamer als die Kamera (every_image), nimmt die Vorschau die neuesten Details statt zu warten, der Rahmen hinkt dann etwas hinterher.
	template <typename Reader, typename Details, typename Viewer>
	class Scanner {
	   public:
		explicit Scanner(Viewer& viewer) : viewer(viewer) {}  // zeigt die Vorschau, muss länger leben als der Scanner
		~Scanner();                                           // wartet, bis eine Aufnahme gespeichert ist
		Scanner(const Scanner&) = delete;
		Scanner& operator=(const Scanner&) = delete;

		void start(const CameraDevice& device);
		void stop();
		void record(const std::string& path);  // nur wenn die Kamera läuft und die letzte Aufnahme gespeichert ist
		void stopRecording();                  // die Vorschau läuft weiter, der Rest wird im Hintergrund gespeichert

		Camera camera;
		// Was der Leser zu jedem Bild weiß, über alle Ketten hinweg. Vor dem ersten start() anhängen, kommt aus seinem Thread
		const rpp::subjects::serialized_publish_subject<std::shared_ptr<const Details>> details_subject;
		scanner::Save& save() { return *video_save; }  // die letzte Aufnahme, jede hat ihr eigenes

	   private:
		// Hängen die Teile an eine neue Kette und verbinden sie mit der Kamera
		void buildStart();   // Vorschau und Leser
		void buildRecord();  // dazu das Video

		Viewer& viewer;
		std::atomic<int> chain_number = 0;   // nur die neueste Kette liest
		std::future<void> reading_finished;  // Der Leser der neuesten Kette hat sein letztes Bild fertig
		std::shared_ptr<scanner::Save> video_save = std::make_shared<scanner::Save>();
	};
}  // namespace tagwerk
