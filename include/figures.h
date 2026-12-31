#pragma once

#include <imgui.h>

namespace tagwerk {
	// Zeichnet die Übung mit dem Index aus exercises() animiert an die aktuelle Cursorposition.
	void drawExercise(int index, double seconds, float width, bool labels = true);
	float exerciseHeight(float width);  // passende Höhe dazu
}  // namespace tagwerk
