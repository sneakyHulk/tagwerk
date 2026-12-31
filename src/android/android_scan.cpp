// Scan-Test als Android-App, das Gegenstück zu main_scan.cpp. Die Serien holt das Startprogramm am Mac aus dem geteilten Ordner.
#include "android_app.h"
#include "scanner/main_page.h"

namespace tagwerk::android {
	namespace {
		class ScanTest : public App {
		   public:
			explicit ScanTest(const Start& s) : m_page(std::make_unique<scanner::MainPage>(s.shared + "/scantest")) {}
			void draw() override {
				const ImGuiViewport* view = ImGui::GetMainViewport();
				ImGui::SetNextWindowPos(view->WorkPos);
				ImGui::SetNextWindowSize(view->WorkSize);
				ImGui::Begin("Scan-Test", nullptr, ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_NoMove);
				m_page->render();
				ImGui::End();
			}
			bool animating() const override { return true; }
			void pause() override { m_page->stop(); }
			void finish() override { m_page.reset(); }

		   private:
			std::unique_ptr<scanner::MainPage> m_page;
		};
	}  // namespace

	std::unique_ptr<App> openApp(Start start) { return std::make_unique<ScanTest>(start); }
}  // namespace tagwerk::android
