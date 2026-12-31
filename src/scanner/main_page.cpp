#include "scanner/main_page.h"

namespace tagwerk::scanner {
	void MainPage::render() {
		if (!ImGui::BeginTabBar("seiten")) return;
		if (ImGui::BeginTabItem("Barcode")) {
			if (nutrition.scanner.camera.state() != Camera::State::Off) nutrition.stop();  // nur der offene Tab benutzt die Kamera
			barcode.render();
			ImGui::EndTabItem();
		}
		if (ImGui::BeginTabItem("Nährwerte")) {
			if (barcode.scanner.camera.state() != Camera::State::Off) barcode.stop();
			nutrition.render();
			ImGui::EndTabItem();
		}
		ImGui::EndTabBar();
	}

	void MainPage::stop() {
		if (barcode.scanner.camera.state() != Camera::State::Off) barcode.stop();
		if (nutrition.scanner.camera.state() != Camera::State::Off) nutrition.stop();
	}
}  // namespace tagwerk::scanner
