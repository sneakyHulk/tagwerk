#pragma once

#include "scanner/camera_page.h"

namespace tagwerk::scanner {
	// Liest Barcodes. Tagwerk und Scan-Test zeigen dieselbe Seite.
	class BarcodePage : public CameraPage<BarcodeReader, BarcodeProgress, BarcodeImageViewer> {
	   public:
		using CameraPage::CameraPage;
		~BarcodePage() override { stop(); }

		std::shared_ptr<const std::string> last_code;  // zuletzt erkannte Nummer, leer: noch keine. Kommt aus einem anderen Thread, darum immer mit std::atomic_load lesen

	   private:
		void received(const BarcodeProgress& details) override;
		void renderDetails(const BarcodeProgress& details) override;
		void forget() override { std::atomic_store(&last_code, {}); }
	};
}  // namespace tagwerk::scanner
