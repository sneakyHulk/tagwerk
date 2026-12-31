#pragma once

#include <algorithm>
#include <cstddef>
#include <cstdint>

namespace tagwerk {
	// Kopiert eine Ebene eines Kamerabilds ohne Lücken und dreht sie dabei im Uhrzeigersinn um 0, 90, 180 oder 270 Grad.
	// row, step: so viele Bytes sind es bis zur nächsten Zeile und zum nächsten Punkt. gap: so weit liegen die Punkte im Ziel auseinander.
	// Liefert, wo es nach dem Geschriebenen weitergeht.
	inline std::uint8_t* turned(const std::uint8_t* from, int w, int h, int row, int step, int turn, std::uint8_t* to, int gap = 1) {
		// Wohin der erste Punkt kommt, und wie weit es im Ziel nach rechts und nach unten ist
		std::ptrdiff_t first = 0, right = 1, down = w;
		switch (turn) {
			case 90:
				first = h - 1;
				right = h;
				down = -1;
				break;
			case 180:
				first = std::ptrdiff_t(w) * h - 1;
				right = -1;
				down = -w;
				break;
			case 270:
				first = std::ptrdiff_t(w - 1) * h;
				right = -h;
				down = 1;
				break;
			default: break;
		}
		// In kleinen Kacheln, sonst springt es beim Drehen für jeden Punkt weit durch den Speicher
		constexpr int kTile = 32;
		for (int top = 0; top < h; top += kTile)
			for (int left = 0; left < w; left += kTile)
				for (int y = top; y < std::min(h, top + kTile); ++y) {
					const std::uint8_t* p = from + std::ptrdiff_t(y) * row + std::ptrdiff_t(left) * step;
					std::ptrdiff_t at = first + y * down + left * right;
					for (int x = left; x < std::min(w, left + kTile); ++x, p += step, at += right) to[at * gap] = *p;
				}
		return to + std::ptrdiff_t(w) * h * gap;
	}
}  // namespace tagwerk
