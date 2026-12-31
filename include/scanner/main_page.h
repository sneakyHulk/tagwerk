#pragma once

#include "scanner/barcode_page.h"
#include "scanner/nutrition_page.h"

namespace tagwerk::scanner {
	// Ein Tab je Seite. Tagwerk und Scan-Test zeigen dieselbe
	class MainPage {
	   public:
		explicit MainPage(const std::filesystem::path& folder = {}) : barcode(folder), nutrition(folder.empty() ? folder : folder / "naehrwerte") {}  // für die Aufnahmen, leer: keine

		void render();
		void stop();  // Kameras aus, falls eine an ist

		BarcodePage barcode;
		NutritionPage nutrition;
	};
}  // namespace tagwerk::scanner
