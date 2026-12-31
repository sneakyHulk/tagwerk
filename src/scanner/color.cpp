#include "scanner/color.h"

#include <algorithm>
#include <cmath>

namespace tagwerk::scanner {
	std::shared_ptr<const Frame> colorOf(const CameraImage& image) {
		const int w = image.width, h = image.height;
		const auto out = std::make_shared<Frame>(w, h);
		// Mal 1024, mit ganzen Zahlen geht es schneller
		const auto whole = [](float part) { return int(std::lround(part * 1024)); };
		const Mixing m = mixingOf(image.mix);
		const int toRed = whole(m.red), blueToGreen = whole(m.blueToGreen), redToGreen = whole(m.redToGreen), toBlue = whole(m.blue);
		const int blue = image.order == ColorOrder::BlueRed ? 0 : 1, red = 1 - blue;
		const auto limit = [](int value) { return std::uint8_t(std::clamp(value >> 10, 0, 255)); };
		std::uint8_t* p = out->bgra.data();
		for (int y = 0; y < h; ++y) {
			const int cy = std::min(y / 2, h / 2 - 1);
			const std::uint8_t* light = grayOf(image).data() + std::ptrdiff_t(y) * w;
			const std::uint8_t* colors = colorsOf(image).data() + std::ptrdiff_t(cy) * (w / 2) * 2;
			for (int x = 0; x < w; ++x, p += 4) {
				const int cx = std::min(x / 2, w / 2 - 1);
				const int l = light[x] << 10, cb = colors[2 * cx + blue] - 128, cr = colors[2 * cx + red] - 128;
				p[0] = limit(l + toBlue * cb);
				p[1] = limit(l - blueToGreen * cb - redToGreen * cr);
				p[2] = limit(l + toRed * cr);
				p[3] = 255;
			}
		}
		return out;
	}
}  // namespace tagwerk::scanner
