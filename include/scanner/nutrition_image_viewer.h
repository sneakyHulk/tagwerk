#pragma once

#include <tuple>

#include "camera_image_viewer.h"
#include "nutrition_reader.h"

namespace tagwerk {
	// Zeigt das Kamerabild und darauf um jeden gefundenen Nährwert einen Rahmen
	class NutritionImageViewer : public CameraImageViewer {
	   public:
		// Empfänger für das neueste Bild und die neuesten Details. Sie gehören nicht genau zusammen, weil Text lesen dauert
		auto receiver() {
			return [this](const std::tuple<std::shared_ptr<const CameraImage>, std::shared_ptr<const NutritionProgress>>& next) {
				std::atomic_store(&current_image, std::get<0>(next));
				std::atomic_store(&current_details, std::get<1>(next));
			};
		}

		void render() override;
		void clear() override;

	   private:
		std::shared_ptr<const NutritionProgress> current_details;  // kommt aus einem anderen Thread
	};
}  // namespace tagwerk
