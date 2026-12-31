#include "images.h"

#include <algorithm>

namespace tagwerk {
	std::vector<std::uint8_t> encodeFrame(const std::shared_ptr<const Frame>& frame, int maxSide) {
		if (!frame || frame->width <= 0 || frame->height <= 0) return {};
		// nie vergrößern, das macht Bilder nur größer und nicht schärfer
		return encodeJpeg(frame, std::min(maxSide, std::max(frame->width, frame->height)));
	}

	std::vector<std::uint8_t> encodeSquare(const std::shared_ptr<const Frame>& frame) {
		if (!frame) return {};
		const int side = std::min(frame->width, frame->height);
		if (side <= 0) return {};
		const auto square = std::make_shared<Frame>(side, side);
		for (int y = 0; y < side; ++y) {
			const size_t from = (size_t((frame->height - side) / 2 + y) * size_t(frame->width) + size_t((frame->width - side) / 2)) * 4;
			std::copy_n(frame->bgra.begin() + std::ptrdiff_t(from), size_t(side) * 4, square->bgra.begin() + std::ptrdiff_t(size_t(y) * size_t(side) * 4));
		}
		return encodeJpeg(square, 400);
	}
}  // namespace tagwerk
