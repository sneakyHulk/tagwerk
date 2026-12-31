#pragma once

#include <imgui.h>

#include <set>

#include "recipes.h"

namespace tagwerk {
	// Zeichnet das Ablaufdiagramm von oben nach unten. Ein Klick auf einen Knoten hakt ihn ab.
	void drawFlowchart(const Flow& recipe, std::set<int>& done, ImFont* bold);
}  // namespace tagwerk
