// Liest alle Aufnahmen aus Scan-Test noch einmal und zeigt, wie viele Bilder der Barcode-Leser gebraucht hat
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <filesystem>
#include <format>
#include <fstream>
#include <functional>
#include <iterator>
#include <nlohmann/json.hpp>
#include <set>

#include "barcode.h"
#include "images.h"
#include "video.h"

using namespace tagwerk;
namespace fs = std::filesystem;

namespace {
	// Alle Bilder der Reihe nach, bis each false liefert
	void eachPicture(const fs::path& folder, const std::vector<double>& seconds, const std::function<bool(const std::shared_ptr<const CameraImage>&, std::uint64_t)>& each) {
		const auto timestamp = [&](size_t i) { return std::uint64_t(std::llround(seconds[i] * 1e6)); };
		for (const char* film : {"film.mp4", "film.mov"})  // die ersten vom Mac heißen noch .mov
			if (fs::exists(folder / film)) {
				size_t next = 0;
				readVideo((folder / film).string(), [&](const std::shared_ptr<const CameraImage>& image) { return next < seconds.size() && each(image, timestamp(next++)); });
				return;
			}
		for (size_t i = 0; i < seconds.size(); ++i) {
			const std::string name = std::format("bild-{:02}", i + 1);
			std::ifstream in(folder / (name + (fs::exists(folder / (name + ".png")) ? ".png" : ".jpg")), std::ios::binary);
			const std::shared_ptr<const Frame> f = decodeImage({std::istreambuf_iterator<char>(in), {}}, 1920);  // die ersten Serien sind vergrößert
			if (!f) continue;
			auto bytes = std::make_unique<std::uint8_t[]>(imageBytes(f->width, f->height));
			std::fill_n(bytes.get(), imageBytes(f->width, f->height), std::uint8_t(128));  // 128: keine Farbe
			for (size_t k = 0; k < lightBytes(f->width, f->height); ++k) bytes[k] = f->bgra[k * 4 + 1];
			if (!each(std::make_shared<const CameraImage>(CameraImage{f->width, f->height, 0, ColorMix::Bt601, std::move(bytes)}), timestamp(i))) return;
		}
	}
}  // namespace

int main() {
	std::set<fs::path> all;
	std::error_code ec;
	for (const auto& entry : fs::directory_iterator(SCANTEST_DIR, ec)) all.insert(entry.path());
	int count = 0, read = 0, wrong = 0;
	for (const fs::path& folder : all) {
		std::ifstream in(folder / "serie.json");
		const nlohmann::json j = nlohmann::json::parse(in, nullptr, false);
		if (!j.is_object() || !j.contains("sekunden")) continue;
		const std::string wanted = j.value("nummer", "");
		const auto seconds = j["sekunden"].get<std::vector<double>>();
		BarcodeReader reader;
		std::string code;
		int needed = 0;
		eachPicture(folder, seconds, [&](const std::shared_ptr<const CameraImage>& image, std::uint64_t timestamp) {
			code = reader.add(*image, timestamp).code;
			++needed;
			return code.empty();
		});
		const bool bad = !code.empty() && !wanted.empty() && code != wanted;
		++count;
		read += !code.empty();
		wrong += bad;
		std::printf("%s  %-13s  %3d von %3zu Bildern%s\n", folder.filename().c_str(), code.empty() ? "nicht erkannt" : code.c_str(), needed, seconds.size(), bad ? "  FALSCH" : "");
	}
	std::printf("%d Serien, %d erkannt, davon %d falsch\n", count, read, wrong);
	return wrong != 0;
}
