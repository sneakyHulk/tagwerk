// Texterkennung von Apple. Sie läuft auf dem Mac, nichts geht ins Netz.
#import <CoreVideo/CoreVideo.h>
#import <Vision/Vision.h>

#include "log.h"
#include "text.h"

namespace tagwerk {
	bool canReadText() { return true; }

	std::vector<TextBox> readText(const CameraImage& image) {
		std::vector<TextBox> out;
		@autoreleasepool {
			// Nur die Helligkeit, ohne sie zu kopieren
			CVPixelBufferRef pixels = nullptr;
			CVPixelBufferCreateWithBytes(
			    nullptr, std::size_t(image.width), std::size_t(image.height), kCVPixelFormatType_OneComponent8, const_cast<std::uint8_t*>(grayOf(image).data()), std::size_t(image.width), nullptr, nullptr, nullptr, &pixels);
			if (!pixels) return out;
			VNRecognizeTextRequest* request = [VNRecognizeTextRequest new];
			request.recognitionLevel = VNRequestTextRecognitionLevelAccurate;
			request.recognitionLanguages = @[ @"de-DE", @"en-US" ];
			// Mit den Wörtern der Nährwerttabelle liest sie auf echten Packungen mehr
			request.usesLanguageCorrection = YES;
			request.customWords = @[ @"Energie", @"Brennwert", @"Fett", @"davon", @"gesättigte", @"Fettsäuren", @"Kohlenhydrate", @"Zucker", @"mehrwertige", @"Alkohole", @"Ballaststoffe", @"Eiweiß", @"EIWEISS", @"Salz", @"kJ", @"kcal" ];
			NSError* error = nil;
			if (![[[VNImageRequestHandler alloc] initWithCVPixelBuffer:pixels options:@{}] performRequests:@[ request ] error:&error]) logLine(std::string("Texterkennung: ") + (error.localizedDescription.UTF8String ?: "?"));
			for (VNRecognizedTextObservation* found in request.results) {
				VNRecognizedText* best = [found topCandidates:1].firstObject;
				if (!best) continue;
				const auto point = [&](CGPoint p) { return std::pair{float(p.x) * float(image.width), float(1 - p.y) * float(image.height)}; };  // dort ist unten 0
				out.push_back({best.string.UTF8String, {point(found.topLeft), point(found.topRight), point(found.bottomRight), point(found.bottomLeft)}});
			}
			CVPixelBufferRelease(pixels);
		}
		return out;
	}
}  // namespace tagwerk
