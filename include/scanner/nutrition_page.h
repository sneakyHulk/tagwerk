#pragma once

#include "scanner/camera_page.h"

namespace tagwerk::scanner {
	// Liest die Nährwerttabelle von der Packung
	class NutritionPage : public CameraPage<NutritionReader, NutritionProgress, NutritionImageViewer> {
	   public:
		using CameraPage::CameraPage;
		~NutritionPage() override { stop(); }
		void render();

		std::shared_ptr<const Nutrition> last_nutrition;  // zuletzt erkannt, leer: noch nichts. Kommt aus einem anderen Thread, darum immer mit std::atomic_load lesen

	   private:
		void received(const NutritionProgress& details) override;
		void renderDetails(const NutritionProgress& details) override;
		void forget() override { std::atomic_store(&last_nutrition, {}); }
	};
}  // namespace tagwerk::scanner
