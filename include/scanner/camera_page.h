#pragma once

#include <filesystem>

#include "scanner/scanner.h"

namespace tagwerk::scanner {
	// Was alle Kamera-Seiten gemeinsam haben: Auswahl der Kamera, „Los“ und „Stopp“, Aufnehmen und das Bild
	template <typename Reader, typename Details, typename Viewer>
	class CameraPage {
	   public:
		explicit CameraPage(std::filesystem::path folder = {});  // für die Aufnahmen, leer: keine
		virtual ~CameraPage() { stop(); }

		void render();  // füllt den Platz, der da ist. Mit Ordner auch die Details und Aufnehmen
		void stop();    // Kamera aus, danach kommen keine Details mehr. An geht sie nur mit „Los“

		Viewer viewer;
		Scanner<Reader, Details, Viewer> scanner{viewer};

	   protected:
		virtual void received(const Details& details) = 0;  // im Thread des Lesers. Wer erbt, ruft in seinem Destruktor stop() auf
		virtual void renderDetails(const Details& details) = 0;
		virtual void forget() = 0;  // vor jedem „Los“

	   private:
		void start();
		void record();

		CameraDevices devices;
		const std::filesystem::path video_folder;
		std::shared_ptr<const Details> current_details = std::make_shared<const Details>();  // zum neuesten Bild, kommt aus einem anderen Thread
	};
}  // namespace tagwerk::scanner
