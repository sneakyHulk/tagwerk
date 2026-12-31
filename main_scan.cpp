// Scan-Test: kleine App zum Testen der Leser für Barcodes und Nährwerte am Mac. Alles, was zu sehen ist, steht in scanner::MainPage.
#include <hello_imgui/hello_imgui.h>

#include "scanner/main_page.h"
#include "style.h"

int main() {
	std::unique_ptr<tagwerk::scanner::MainPage> page;

	HelloImGui::RunnerParams params;
	params.appWindowParams.windowTitle = "Scan-Test";
	params.appWindowParams.windowGeometry.size = {900, 800};
	params.fpsIdling.enableIdling = false;
	params.iniDisable = true;

	params.callbacks.LoadAdditionalFonts = [] { ImGui::GetIO().Fonts->AddFontFromFileTTF("/System/Library/Fonts/Supplemental/Arial.ttf", 16); };
	params.callbacks.SetupImGuiStyle = tagwerk::applyStyle;
	params.callbacks.PostInit = [&] { page = std::make_unique<tagwerk::scanner::MainPage>(SCANTEST_DIR); };
	params.callbacks.ShowGui = [&] { page->render(); };
	params.callbacks.BeforeExit = [&] { page.reset(); };  // speichert eine laufende Aufnahme fertig

	HelloImGui::Run(params);
	return 0;
}
