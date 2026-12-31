#pragma once

#include <functional>
#include <memory>
#include <string>

#include "camera.h"

namespace tagwerk {
	// Liest einen Film mit FFmpeg. Ruft each für jedes Bild auf, bis es false liefert. timestamp ist dabei 0. false: Der Film ist nicht zu lesen
	bool readVideo(const std::string& path, const std::function<bool(const std::shared_ptr<const CameraImage>&)>& each);
}  // namespace tagwerk
