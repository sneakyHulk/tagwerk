#include "scanner/nutrition_page.h"

#include <algorithm>
#include <cstdio>

namespace tagwerk::scanner {
	void NutritionPage::render() {
		if (canReadText())
			CameraPage::render();
		else
			ImGui::TextWrapped("Text lesen geht auf diesem Gerät noch nicht.");
	}

	void NutritionPage::received(const NutritionProgress& details) {
		if (details.nutrition) std::atomic_store(&last_nutrition, std::make_shared<const Nutrition>(*details.nutrition));
	}

	void NutritionPage::renderDetails(const NutritionProgress& details) {
		const auto last = std::atomic_load(&last_nutrition);
		ImGui::PushFont(nullptr, 32);
		if (last)
			ImGui::Text("%.0f kcal, %.1f g Eiweiß", last->kcal, last->protein);
		else
			ImGui::TextDisabled("Noch keine Nährwerte");
		ImGui::PopFont();
		if (ImGui::BeginTable("tabelle", 3, ImGuiTableFlags_SizingFixedFit)) {
			for (std::size_t i = 0; i < kNutrients; ++i) {
				const NutritionRow& row = details.rows[i];
				const char* unit = unitOf(Nutrient(i));
				ImGui::TableNextColumn();
				ImGui::TextUnformatted(nameOf(Nutrient(i)));
				ImGui::TableNextColumn();
				if (row.value)
					ImGui::TextColored(row.sure ? ImColor(80, 220, 130) : ImColor(250, 200, 70), "%g %s", *row.value, unit);  // grün: sicher, gelb: noch nicht
				else
					ImGui::TextDisabled("- %s", unit);
				ImGui::TableNextColumn();
				char text[32];
				std::snprintf(text, sizeof text, "%d von %d", row.supporting, rules::table::kPictures);
				ImGui::ProgressBar(std::clamp(float(row.supporting) / float(rules::table::kPictures), 0.f, 1.f), {200, ImGui::GetTextLineHeight()}, text);
			}
			ImGui::EndTable();
		}
		ImGui::Text("kJ passt zu kcal: %s. Nährwerte ergeben die Kalorien: %s", details.energyFits ? "ja" : "noch nicht", details.sumFits ? "ja" : "noch nicht");
		ImGui::TextDisabled("Werte je 100 g oder 100 ml. %d Bilder gelesen, %.0f ms je Bild", details.frames, details.took);
	}
}  // namespace tagwerk::scanner
