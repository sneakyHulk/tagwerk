#include "scanner/nutrition_image_viewer.h"

namespace tagwerk {
	void NutritionImageViewer::render() {
		const auto details = std::atomic_load(&current_details);
		CameraImageViewer::render();
		if (!details || !details->width || !std::atomic_load(&current_image)) return;
		const ImVec2 from = ImGui::GetItemRectMin();
		const float scale = ImGui::GetItemRectSize().x / float(details->width);
		for (const NutritionRow& row : details->rows) {
			if (!row.found) continue;
			const auto point = [&](int i) { return ImVec2{from.x + row.found->corners[i].first * scale, from.y + row.found->corners[i].second * scale}; };
			ImGui::GetWindowDrawList()->AddQuad(point(0), point(1), point(2), point(3), row.sure ? IM_COL32(80, 220, 130, 255) : IM_COL32(250, 200, 70, 255), 2);  // grün: sicher, gelb: noch nicht
		}
	}

	void NutritionImageViewer::clear() {
		CameraImageViewer::clear();
		std::atomic_store(&current_details, {});
	}
}  // namespace tagwerk
