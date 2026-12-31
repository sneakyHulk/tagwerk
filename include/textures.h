#pragma once

#include <imgui.h>

#include "camera.h"

// Bilder auf der Grafikkarte, auf Mac und Android derselbe Code
namespace tagwerk {
	unsigned newTexture();  // leer
	// Fertiges Farbbild. old: diese Textur weiter benutzen, 0: eine neue anlegen
	ImTextureID textureOf(const Frame& frame, ImTextureID old = 0);
}  // namespace tagwerk
