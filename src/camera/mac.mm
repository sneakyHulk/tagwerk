#include "camera.h"
#include "clock.h"
#include "log.h"
#include "status.h"

#import <AVFoundation/AVFoundation.h>

#include <algorithm>
#include <format>
#include <functional>

// Liefert nur Bilder. Öffnen und Schließen dauert, deshalb läuft beides in einer eigenen Warteschlange, die Bilder in
// einer zweiten.
namespace tagwerk {
	namespace {
		// Eigene Kopie, denn die Kamera hat nur wenige Puffer und bleibt stehen, wenn zu viele davon benutzt werden
		std::shared_ptr<const CameraImage> copyOf(CVPixelBufferRef pixels, std::uint64_t timestamp) {
			CVPixelBufferLockBaseAddress(pixels, kCVPixelBufferLock_ReadOnly);
			const int w = int(CVPixelBufferGetWidth(pixels)), h = int(CVPixelBufferGetHeight(pixels));
			auto bytes = std::make_unique<std::uint8_t[]>(imageBytes(w, h));
			std::uint8_t* to = bytes.get();
			for (const int part : {1, 2})  // erst die Helligkeit, dann die Farben mit halb so vielen Zeilen
			{
				const auto* row = static_cast<const std::uint8_t*>(CVPixelBufferGetBaseAddressOfPlane(pixels, size_t(part - 1)));
				for (int y = 0; y < h / part; ++y, row += CVPixelBufferGetBytesPerRowOfPlane(pixels, size_t(part - 1))) to = std::copy_n(row, w / part * part, to);  // am Ende der Zeilen sind oft Lücken
			}
			CVPixelBufferUnlockBaseAddress(pixels, kCVPixelBufferLock_ReadOnly);
			const CFTypeRef matrix = CVBufferCopyAttachment(pixels, kCVImageBufferYCbCrMatrixKey, nullptr);
			const ColorMix mix = matrix && CFEqual(matrix, kCVImageBufferYCbCrMatrix_ITU_R_601_4) ? ColorMix::Bt601 : ColorMix::Bt709;
			if (matrix) CFRelease(matrix);
			return std::make_shared<const CameraImage>(CameraImage{w, h, timestamp, mix, std::move(bytes)});
		}
	}  // namespace
}  // namespace tagwerk

@interface TagwerkCamera : NSObject <AVCaptureVideoDataOutputSampleBufferDelegate> {
   @public
	std::function<void(const std::shared_ptr<const tagwerk::CameraImage>&)> onImage;
	tagwerk::CameraStatus status;
	dispatch_queue_t control, images;

   @private
	AVCaptureSession* session;  // nur in control
	int number;                 // zu welchem Start die Bilder gehören, nur in images
	tagwerk::Clock clock;       // auch
}
- (void)open:(NSString*)deviceId number:(int)start;
- (void)close;
@end

@implementation TagwerkCamera
- (void)open:(NSString*)deviceId number:(int)start {
	dispatch_async(control, ^{
	  if (!self->status.current(start))  // schon wieder gestoppt
		  return;
	  AVCaptureDevice* device = deviceId.length ? [AVCaptureDevice deviceWithUniqueID:deviceId] : nil;
	  if (!device) device = [AVCaptureDevice defaultDeviceWithMediaType:AVMediaTypeVideo];
	  AVCaptureDeviceInput* input = device ? [AVCaptureDeviceInput deviceInputWithDevice:device error:nil] : nil;
	  AVCaptureVideoDataOutput* pictures = [AVCaptureVideoDataOutput new];
	  AVCaptureSession* next = [AVCaptureSession new];
	  if (!input || ![next canAddInput:input] || ![next canAddOutput:pictures]) {
		  self->status.set(start, tagwerk::Camera::State::Failed);
		  return tagwerk::logLine("Kamera konnte nicht gestartet werden");
	  }
	  if ([next canSetSessionPreset:AVCaptureSessionPresetHigh]) next.sessionPreset = AVCaptureSessionPresetHigh;
	  [next addInput:input];
	  [next addOutput:pictures];
	  // So liefert es die Kamera von sich aus, nur die Helligkeit wird auf 0 bis 255 gestreckt
	  pictures.videoSettings = @{(id)kCVPixelBufferPixelFormatTypeKey : @(kCVPixelFormatType_420YpCbCr8BiPlanarFullRange)};
	  pictures.alwaysDiscardsLateVideoFrames = YES;
	  [pictures setSampleBufferDelegate:self queue:self->images];
	  dispatch_sync(self->images, ^{
		self->number = start;
		self->clock = {};
	  });
	  self->session = next;
	  [next startRunning];
	});
}

- (void)close {
	status.next(tagwerk::Camera::State::Off);
	dispatch_async(control, ^{
	  [self->session stopRunning];
	  self->session = nil;
	});
}

- (void)captureOutput:(AVCaptureOutput*)from didOutputSampleBuffer:(CMSampleBufferRef)sample fromConnection:(AVCaptureConnection*)connection {
	CVPixelBufferRef pixels = CMSampleBufferGetImageBuffer(sample);
	bool first = false;
	if (!pixels || !status.set(number, tagwerk::Camera::State::Running, &first)) return;
	if (first) tagwerk::logLine(std::format("Kamera läuft, {} x {}", CVPixelBufferGetWidth(pixels), CVPixelBufferGetHeight(pixels)));
	onImage(tagwerk::copyOf(pixels, clock.now()));
}
@end

namespace tagwerk {
	struct Camera::System {
		TagwerkCamera* const camera = [TagwerkCamera new];
	};

	Camera::Camera() : system(std::make_unique<System>()) {
		TagwerkCamera* m = system->camera;
		m->onImage = [this](const std::shared_ptr<const CameraImage>& image) { std::atomic_load(&images_subject)->get_observer().on_next(image); };
		m->control = dispatch_queue_create("tagwerk.kamera", DISPATCH_QUEUE_SERIAL);
		m->images = dispatch_queue_create("tagwerk.bilder", DISPATCH_QUEUE_SERIAL);
	}
	Camera::~Camera() {
		close();  // die Kamera geht im Hintergrund aus, das kann dauern
		dispatch_sync(system->camera->images, ^{
		              });  // nur ein Bild abwarten, das gerade verarbeitet wird, danach nimmt sie keines mehr an
	}

	bool Camera::available() const { return true; }
	Camera::State Camera::state() const { return system->camera->status.state(); }

	std::vector<CameraDevice> CameraDevices::find() {
		NSMutableArray* types = [@[ AVCaptureDeviceTypeBuiltInWideAngleCamera ] mutableCopy];
		if (@available(macOS 14.0, *)) [types addObjectsFromArray:@[ AVCaptureDeviceTypeExternal, AVCaptureDeviceTypeContinuityCamera ]];
		AVCaptureDeviceDiscoverySession* found = [AVCaptureDeviceDiscoverySession discoverySessionWithDeviceTypes:types mediaType:AVMediaTypeVideo position:AVCaptureDevicePositionUnspecified];
		std::vector<CameraDevice> all;
		for (AVCaptureDevice* d in found.devices) all.push_back({d.uniqueID.UTF8String, d.localizedName.UTF8String});
		return all;
	}

	void Camera::open(const std::string& deviceId) {
		TagwerkCamera* camera = system->camera;
		const int number = camera->status.next(State::Asking);
		NSString* device = @(deviceId.c_str());
		[AVCaptureDevice requestAccessForMediaType:AVMediaTypeVideo
		                         completionHandler:^(BOOL granted) {
			                       if (granted) return [camera open:device number:number];
			                       camera->status.set(number, State::Denied);
			                       logLine("Kamera: Zugriff nicht erlaubt");
		                         }];
	}
	void Camera::close() { [system->camera close]; }
}  // namespace tagwerk
