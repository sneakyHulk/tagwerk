// Ersatz für Systeme, die hier keine eigene Datei haben: keine Kamera
#include "camera.h"

namespace tagwerk {
	std::vector<CameraDevice> CameraDevices::find() { return {}; }

	struct Camera::System {};

	Camera::Camera() = default;
	Camera::~Camera() = default;
	bool Camera::available() const { return false; }
	Camera::State Camera::state() const { return State::Off; }
	void Camera::open(const std::string&) {}
	void Camera::close() {}
}  // namespace tagwerk
