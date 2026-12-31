#include "scanner/barcode_image_viewer.h"

namespace tagwerk {
	void BarcodeImageViewer::render() {
		const auto details = std::atomic_load(&current_details);  // vor dem Bild, so gehört beides zusammen
		CameraImageViewer::render();
		if (!details || !details->found) return;
		const ImVec2 from = ImGui::GetItemRectMin();
		const float scale = ImGui::GetItemRectSize().x / float(details->width);
		const auto point = [&](int i) { return ImVec2{from.x + details->corners[i].first * scale, from.y + details->corners[i].second * scale}; };
		const ImU32 color = details->legible || !details->code.empty() ? IM_COL32(80, 220, 130, 255) : IM_COL32(250, 200, 70, 255);  // grün: Ziffern gelesen, gelb: noch zu unscharf
		ImGui::GetWindowDrawList()->AddQuad(point(0), point(1), point(2), point(3), color, 3);
	}

	void BarcodeImageViewer::clear() {
		CameraImageViewer::clear();
		std::atomic_store(&current_details, {});
	}
}  // namespace tagwerk
