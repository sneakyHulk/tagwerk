#pragma once

#include <tuple>

#include "barcode.h"
#include "camera_image_viewer.h"

namespace tagwerk {
	// Zeigt das Kamerabild und darauf den Rahmen um den Barcode
	class BarcodeImageViewer : public CameraImageViewer {
	   public:
		// Empfänger für Bild und Details, mit zip zusammengefügt
		auto receiver() {
			return [this](const std::tuple<std::shared_ptr<const CameraImage>, std::shared_ptr<const BarcodeProgress>>& next) {
				std::atomic_store(&current_image, std::get<0>(next));
				std::atomic_store(&current_details, std::get<1>(next));
			};
		}

		void render() override;
		void clear() override;

	   private:
		std::shared_ptr<const BarcodeProgress> current_details;  // kommt aus einem anderen Thread
	};
}  // namespace tagwerk
