#include "scanner/barcode_page.h"

#include <algorithm>
#include <cstdio>

namespace tagwerk::scanner {
	void BarcodePage::received(const BarcodeProgress& details) {
		if (!details.code.empty()) std::atomic_store(&last_code, std::make_shared<const std::string>(details.code));
	}

	void BarcodePage::renderDetails(const BarcodeProgress& details) {
		// Die Nummer, die er gerade liest. Grün: sicher, gelb: unsicher, rot: geraten
		ImGui::PushFont(nullptr, 32);
		if (details.best.empty()) ImGui::TextDisabled("Kein Code");
		for (std::size_t i = 0; i < details.best.size(); ++i) {
			// Die erste von 13 Ziffern steckt in der Schreibweise der anderen, sie ist so sicher wie die unsicherste
			const std::size_t skipped = details.best.size() - details.sure.size();
			const float sure = details.sure.empty() ? 0 : i < skipped ? *std::ranges::min_element(details.sure) : details.sure[i - skipped];
			if (i) ImGui::SameLine(0, i == 1 || i == 7 ? 8 : 1);
			ImGui::TextColored(!details.code.empty() || sure > .95f ? ImColor(80, 220, 130) : sure > .6f ? ImColor(250, 200, 70) : ImColor(240, 100, 90), "%c", details.best[i]);
		}
		ImGui::PopFont();
		const auto last = std::atomic_load(&last_code);
		ImGui::Text("Zuletzt erkannt: %s", last ? last->c_str() : "noch keiner");
		const auto bar = [](const char* name, float value, float needed) {
			char text[32];
			std::snprintf(text, sizeof text, "%.0f von %.0f", value, needed);
			ImGui::ProgressBar(std::clamp(value / needed, 0.f, 1.f), {200, 0}, text);
			ImGui::SameLine();
			ImGui::TextUnformatted(name);
		};
		bar("Vorsprung vor der zweitbesten Nummer", details.lead, details.needed);
		bar("Linien einig", float(details.lines), float(rules::accept::kLines));
		ImGui::TextDisabled("%d Bilder angesehen, %d davon dafür, %.0f ms je Bild", details.frames, details.supporting, details.took);
	}
}  // namespace tagwerk::scanner
