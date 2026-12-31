#pragma once

#include "camera.h"

namespace tagwerk::scanner {
	// Wie stark Blau und Rot in die fertige Farbe eingehen
	struct Mixing {
		float red, blueToGreen, redToGreen, blue;
	};
	constexpr Mixing mixingOf(ColorMix mix) { return mix == ColorMix::Bt709 ? Mixing{1.5748f, .1873f, .4681f, 1.8556f} : Mixing{1.402f, .34414f, .71414f, 1.772f}; }

	// Macht aus dem Kamerabild (YUV) ein fertiges Farbbild, für JPEG. Die Vorschau braucht das nicht, siehe CameraImageViewer
	std::shared_ptr<const Frame> colorOf(const CameraImage& image);
}  // namespace tagwerk::scanner
