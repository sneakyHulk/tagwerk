// Tagwerk als Android-App
#include "android_app.h"
#include "download.h"
#include "ui.h"

namespace tagwerk::android {
	namespace {
		class Tagwerk : public App {
		   public:
			explicit Tagwerk(const Start& s) : m_store(s.folder, todayLocal()) {
				const std::string message = m_store.load();
				m_store.save(true);
				m_ui = std::make_unique<Ui>(m_store, Fonts{s.regular, s.bold}, message);
				m_ui->useCloud(cloudHooks("Android"));
				m_ui->onSound(playSound);
			}
			void draw() override { m_ui->draw(); }
			bool animating() const override { return m_ui->animating(); }
			void pause() override { m_ui->pauseCamera(); }
			void finish() override {
				m_ui->finishCloud();
				m_ui.reset();
				finishDownloads();
			}

		   private:
			Store m_store;
			std::unique_ptr<Ui> m_ui;
		};
	}  // namespace

	std::unique_ptr<App> openApp(Start start) { return std::make_unique<Tagwerk>(start); }
}  // namespace tagwerk::android
