#pragma once

#include "scanner/barcode_page.h"
#include "scanner/nutrition_page.h"

namespace tagwerk::scanner {
	// Alles, was in Scan-Test zu sehen ist: ein Tab je Seite
	class MainPage {
	   public:
		explicit MainPage(const std::filesystem::path& folder) : barcode(folder), nutrition(folder / "naehrwerte") {}  // für die Aufnahmen

		void render();
		void stop();  // Kameras aus

		BarcodePage barcode;
		NutritionPage nutrition;
	};
}  // namespace tagwerk::scanner
