#pragma once

#include <cstddef>
#include <string>
#include <vector>

namespace tagwerk {
	struct CameraDevice {
		std::string id, name;
	};

	// Welche Kameras es gibt und welche davon ausgewählt ist
	class CameraDevices {
	   public:
		CameraDevices() { refresh(); }

		void refresh() {
			devices = find();
			select(0);
		}
		void select(std::size_t index) { selected_index = index; }

		const std::vector<CameraDevice>& all() const { return devices; }
		std::size_t index() const { return selected_index; }
		CameraDevice selected() const { return selected_index < devices.size() ? devices[selected_index] : CameraDevice{"", "Keine Kamera gefunden"}; }

	   private:
		static std::vector<CameraDevice> find();  // je System in src/camera

		std::vector<CameraDevice> devices;
		std::size_t selected_index = 0;
	};
}  // namespace tagwerk
