#include "scanner/camera_page.h"

#include <algorithm>
#include <cstdio>
#include <ctime>
#include <utility>

namespace tagwerk::scanner {
	namespace {
#ifdef __ANDROID__
		constexpr const char* kDenied = "Kein Zugriff auf die Kamera. Erlauben unter: Einstellungen, Apps, diese App, Berechtigungen, Kamera.";
#else
		constexpr const char* kDenied =
		    "Kein Zugriff auf die Kamera. Erlauben unter: Systemeinstellungen, Datenschutz & Sicherheit, Kamera. "
		    "Danach die App neu starten.";
#endif
	}  // namespace

	template <typename Reader, typename Details, typename Viewer>
	CameraPage<Reader, Details, Viewer>::CameraPage(std::filesystem::path folder) : video_folder(std::move(folder)) {
		scanner.details_subject.get_observable() | rpp::operators::subscribe([this](const std::shared_ptr<const Details>& details) {
			std::atomic_store(&current_details, details);
			received(*details);
		});
	}

	template <typename Reader, typename Details, typename Viewer>
	void CameraPage<Reader, Details, Viewer>::start() {
		scanner.stop();  // danach kommt nichts mehr vom vorigen Mal
		std::atomic_store(&current_details, std::make_shared<const Details>());
		forget();
		scanner.start(devices.selected());
	}

	template <typename Reader, typename Details, typename Viewer>
	void CameraPage<Reader, Details, Viewer>::stop() {
		scanner.stop();
	}

	template <typename Reader, typename Details, typename Viewer>
	void CameraPage<Reader, Details, Viewer>::render() {
		const Camera::State state = scanner.camera.state();
		const bool on = state == Camera::State::Asking || state == Camera::State::Running;

		ImGui::BeginDisabled(on);
		if (ImGui::Button("Aktualisieren")) devices.refresh();
		ImGui::SameLine();
		ImGui::SetNextItemWidth(std::min(320.f, ImGui::GetContentRegionAvail().x));
		if (ImGui::BeginCombo("##kamera", devices.selected().name.c_str())) {
			for (std::size_t i = 0; i < devices.all().size(); ++i)
				if (ImGui::Selectable((devices.all()[i].name + "##" + devices.all()[i].id).c_str(), i == devices.index())) devices.select(i);
			ImGui::EndCombo();
		}
		ImGui::EndDisabled();

		if (ImGui::Button(on ? "Stopp" : "Los", {120, 0})) on ? stop() : start();
		switch (state) {
			case Camera::State::Asking: ImGui::TextWrapped("Kamera startet. Falls eine Frage kommt, bitte den Zugriff erlauben."); break;
			case Camera::State::Denied: ImGui::TextWrapped("%s", kDenied); break;
			case Camera::State::Failed: ImGui::TextWrapped("Die Kamera konnte nicht gestartet werden."); break;
			default: break;
		}
		if (!video_folder.empty()) {
			renderDetails(*std::atomic_load(&current_details));

			// Aufnehmen
			Save& save = scanner.save();
			if (save.running()) {
				if (ImGui::Button("Stopp und speichern") || save.seconds() >= rules::record::kSeconds) scanner.stopRecording();
				ImGui::SameLine();
				ImGui::Text("%.0f von höchstens %.0f s", save.seconds(), double(rules::record::kSeconds));
			} else if (!save.done())
				ImGui::TextUnformatted("Speichert den Rest ...");
			else {
				ImGui::BeginDisabled(state != Camera::State::Running);
				if (ImGui::Button("Aufnehmen")) record();
				ImGui::EndDisabled();
				ImGui::SameLine();
				const Save& last = scanner.save();
				if (last.done() && !last.path().empty())
					ImGui::TextUnformatted(last.result().good ? ("Gespeichert: " + last.path()).c_str() : "Das Speichern hat nicht geklappt.");
				else
					ImGui::NewLine();
			}
		}

		viewer.render();
	}

	template <typename Reader, typename Details, typename Viewer>
	void CameraPage<Reader, Details, Viewer>::record() {
		char name[32];
		const std::time_t now = std::time(nullptr);
		std::strftime(name, sizeof name, "%Y-%m-%d_%H-%M-%S", std::localtime(&now));
		const std::filesystem::path folder = video_folder / name;
		std::error_code ec;
		std::filesystem::create_directories(folder, ec);
		scanner.record((folder / "film.mp4").string());
	}

	template class CameraPage<BarcodeReader, BarcodeProgress, BarcodeImageViewer>;
	template class CameraPage<NutritionReader, NutritionProgress, NutritionImageViewer>;
}  // namespace tagwerk::scanner
