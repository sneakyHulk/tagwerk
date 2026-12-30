#include "../providers.h"
#include "log.h"

#import <AVFoundation/AVFoundation.h>
#import <ImageIO/ImageIO.h>
#import <Vision/Vision.h>

#include <atomic>
#include <format>
#include <mutex>

namespace tagwerk::provider
{
    namespace
    {
        Scan runVision(VNImageRequestHandler* handler, bool receipt)
        {
            auto* barcodes = [VNDetectBarcodesRequest new];
            barcodes.symbologies =
                @[ VNBarcodeSymbologyEAN13, VNBarcodeSymbologyEAN8, VNBarcodeSymbologyUPCE ];
            auto* text = [VNRecognizeTextRequest new];
            text.recognitionLevel = VNRequestTextRecognitionLevelAccurate;
            text.recognitionLanguages = @[ @"de-DE", @"en-US" ];
            if (receipt)
            {
                text.usesLanguageCorrection = NO;
                text.minimumTextHeight = 0.008f;
            }
            auto* classify = [VNClassifyImageRequest new];
            Scan scan;
            // Einzeln ausführen: Fällt eine Erkennung aus, laufen die anderen weiter.
            for (VNRequest* request in receipt ? @[ text ] : @[ barcodes, text, classify ])
            {
                NSError* error = nil;
                if (![handler performRequests:@[ request ] error:&error])
                    logLine(std::string("Erkennung fehlgeschlagen: ") + (error.localizedDescription.UTF8String ?: "?"));
            }
            for (VNBarcodeObservation* b in barcodes.results)
                // Mehrere Treffer: der längste, kurze sind eher Lesefehler
                if (b.payloadStringValue && b.payloadStringValue.length > scan.barcode.size())
                    scan.barcode = b.payloadStringValue.UTF8String;
            for (VNRecognizedTextObservation* t in text.results)
            {
                VNRecognizedText* best = [t topCandidates:1].firstObject;
                const CGRect r = t.boundingBox; // Ursprung unten links
                if (best)
                    scan.text.push_back({best.string.UTF8String, float(r.origin.x),
                                         float(1 - r.origin.y - r.size.height), float(r.size.width),
                                         float(r.size.height),
                                         t.topRight.x > t.topLeft.x ? float((t.topLeft.y - t.topRight.y) /
                                                                            (t.topRight.x - t.topLeft.x))
                                                                    : 0.f});
            }
            for (VNClassificationObservation* c in classify.results)
                if (c.confidence > .35f)
                    scan.labels.push_back(c.identifier.UTF8String);
            return scan;
        }
    }

    class MacCamera : public Camera
    {
    public:
        MacCamera();
        ~MacCamera() override;
        bool available() const override { return true; }
        std::vector<CameraDevice> devices() override;
        void start(const std::string& deviceId) override;
        void stop() override;
        void setReceiptMode(bool on) override;
        State state() const override;
        bool takeFrame(Frame& out) override;
        bool takeScan(Scan& out, Frame* picture) override;

    private:
        struct Impl;
        std::shared_ptr<Impl> m;
    };

    struct MacCamera::Impl
    {
        std::mutex mutex;
        State state = State::Off;
        int generation = 0; // stop() macht spätere Rückmeldungen ungültig
        Frame frame;
        bool newFrame = false;
        Scan scan;
        bool newScan = false;
        Frame scanFrame; // Bild zum letzten Scan
        std::atomic<bool> scanning = false;
        std::atomic<bool> receipt = false;
        CFAbsoluteTime lastScan = 0;
        AVCaptureSession* session = nil;
        id delegate = nil;
        dispatch_queue_t sessionQueue = dispatch_queue_create("tagwerk.kamera", DISPATCH_QUEUE_SERIAL);
        dispatch_queue_t frameQueue = dispatch_queue_create("tagwerk.bilder", DISPATCH_QUEUE_SERIAL);
        dispatch_queue_t visionQueue = dispatch_queue_create("tagwerk.erkennung", DISPATCH_QUEUE_SERIAL);

        // self bewusst als Kopie: Blöcke halten C++-Referenzen nicht am Leben, sie würden später ins Leere zeigen.
        void onFrame(CVPixelBufferRef pixels, std::shared_ptr<Impl> self, int gen);
        void open(NSString* deviceId, std::shared_ptr<Impl> self, int gen);
    };
}

@interface TagwerkKameraDelegate : NSObject <AVCaptureVideoDataOutputSampleBufferDelegate>
{
@public
    std::function<void(CVPixelBufferRef)> onFrame;
}
@end
@implementation TagwerkKameraDelegate
- (void)captureOutput:(AVCaptureOutput*)output
    didOutputSampleBuffer:(CMSampleBufferRef)sample
           fromConnection:(AVCaptureConnection*)connection
{
    if (CVPixelBufferRef pixels = CMSampleBufferGetImageBuffer(sample))
        onFrame(pixels);
}
@end

namespace tagwerk::provider
{
    void MacCamera::Impl::onFrame(CVPixelBufferRef pixels, std::shared_ptr<Impl> self, int gen)
    {
        // Für die Vorschau reicht die halbe Auflösung, die Erkennung bekommt das volle Bild.
        CVPixelBufferLockBaseAddress(pixels, kCVPixelBufferLock_ReadOnly);
        const int width = int(CVPixelBufferGetWidth(pixels)), height = int(CVPixelBufferGetHeight(pixels));
        const int step = width > 1000 ? 2 : 1;
        const size_t stride = CVPixelBufferGetBytesPerRow(pixels);
        const auto* base = static_cast<const std::uint8_t*>(CVPixelBufferGetBaseAddress(pixels));
        Frame f{width / step, height / step, {}};
        f.bgra.resize(size_t(f.width) * size_t(f.height) * 4);
        auto* out = reinterpret_cast<std::uint32_t*>(f.bgra.data());
        for (int y = 0; y < f.height; ++y)
        {
            const auto* row = reinterpret_cast<const std::uint32_t*>(base + size_t(y * step) * stride);
            for (int x = 0; x < f.width; ++x)
                *out++ = row[x * step];
        }
        CVPixelBufferUnlockBaseAddress(pixels, kCVPixelBufferLock_ReadOnly);
        const CFAbsoluteTime now = CFAbsoluteTimeGetCurrent();
        const bool scanThis = !scanning && now - lastScan >= .4;
        const auto copy = scanThis ? std::make_shared<Frame>(f) : nullptr;
        {
            std::lock_guard lock(mutex);
            if (gen != generation)
                return;
            if (state != State::Running)
                logLine(std::format("Kamera läuft, {} x {}", width, height));
            frame = std::move(f);
            newFrame = true;
            state = State::Running;
        }

        if (!scanThis)
            return;
        scanning = true;
        lastScan = now;
        CVPixelBufferRetain(pixels);
        dispatch_async(visionQueue, ^{
          @autoreleasepool
          {
              Scan s = runVision([[VNImageRequestHandler alloc] initWithCVPixelBuffer:pixels options:@{}],
                               self->receipt);
              CVPixelBufferRelease(pixels);
              std::lock_guard lock(self->mutex);
              if (gen == self->generation)
              {
                  self->scan = std::move(s);
                  self->scanFrame = std::move(*copy);
                  self->newScan = true;
              }
              self->scanning = false;
          }
        });
    }

    void MacCamera::Impl::open(NSString* deviceId, std::shared_ptr<Impl> self, int gen)
    {
        dispatch_async(sessionQueue, ^{
          const auto fail = [&]
          {
              std::lock_guard lock(self->mutex);
              if (gen == self->generation)
                  self->state = State::Failed;
              logLine("Kamera konnte nicht gestartet werden");
          };
          {
              std::lock_guard lock(self->mutex);
              if (gen != self->generation)
                  return;
          }
          AVCaptureDevice* device = deviceId.length ? [AVCaptureDevice deviceWithUniqueID:deviceId] : nil;
          if (!device)
              device = [AVCaptureDevice defaultDeviceWithMediaType:AVMediaTypeVideo];
          AVCaptureDeviceInput* input = device ? [AVCaptureDeviceInput deviceInputWithDevice:device error:nil] : nil;
          AVCaptureSession* s = [AVCaptureSession new];
          if (!input || ![s canAddInput:input])
              return fail();
          if ([s canSetSessionPreset:AVCaptureSessionPresetHigh])
              s.sessionPreset = AVCaptureSessionPresetHigh;
          [s addInput:input];
          AVCaptureVideoDataOutput* output = [AVCaptureVideoDataOutput new];
          output.videoSettings = @{(id)kCVPixelBufferPixelFormatTypeKey : @(kCVPixelFormatType_32BGRA)};
          output.alwaysDiscardsLateVideoFrames = YES;
          if (![s canAddOutput:output])
              return fail();
          [s addOutput:output];
          TagwerkKameraDelegate* d = [TagwerkKameraDelegate new];
          std::weak_ptr<Impl> weak = self;
          d->onFrame = [weak, gen](CVPixelBufferRef p)
          {
              if (const auto me = weak.lock())
                  me->onFrame(p, me, gen);
          };
          [output setSampleBufferDelegate:d queue:self->frameQueue];
          self->delegate = d;
          self->session = s;
          [s startRunning];
        });
    }

    MacCamera::MacCamera() : m(std::make_shared<Impl>()) {}
    MacCamera::~MacCamera()
    {
        stop();
        // Vor dem Beenden warten, bis die Kamera wirklich aus ist.
        dispatch_sync(m->sessionQueue, ^{});
    }

    std::vector<CameraDevice> MacCamera::devices()
    {
        NSMutableArray* types = [@[ AVCaptureDeviceTypeBuiltInWideAngleCamera ] mutableCopy];
        if (@available(macOS 14.0, *))
            [types addObjectsFromArray:@[ AVCaptureDeviceTypeExternal, AVCaptureDeviceTypeContinuityCamera ]];
        AVCaptureDeviceDiscoverySession* found =
            [AVCaptureDeviceDiscoverySession discoverySessionWithDeviceTypes:types
                                                                   mediaType:AVMediaTypeVideo
                                                                    position:AVCaptureDevicePositionUnspecified];
        std::vector<CameraDevice> out;
        for (AVCaptureDevice* d in found.devices)
            out.push_back({d.uniqueID.UTF8String, d.localizedName.UTF8String});
        return out;
    }

    void MacCamera::start(const std::string& deviceId)
    {
        stop();
        int gen = 0;
        {
            std::lock_guard lock(m->mutex);
            m->state = State::Asking;
            gen = m->generation;
        }
        NSString* device = [NSString stringWithUTF8String:deviceId.c_str()];
        const auto self = m;
        [AVCaptureDevice requestAccessForMediaType:AVMediaTypeVideo
                                 completionHandler:^(BOOL granted) {
                                   if (granted)
                                       return self->open(device, self, gen);
                                   std::lock_guard lock(self->mutex);
                                   if (gen == self->generation)
                                       self->state = State::Denied;
                                   logLine("Kamera: Zugriff nicht erlaubt");
                                 }];
    }

    void MacCamera::stop()
    {
        {
            std::lock_guard lock(m->mutex);
            ++m->generation;
            m->state = State::Off;
            m->newFrame = m->newScan = false;
        }
        const auto self = m;
        dispatch_async(m->sessionQueue, ^{
          [self->session stopRunning];
          self->session = nil;
          self->delegate = nil;
        });
    }

    void MacCamera::setReceiptMode(bool on) { m->receipt = on; }

    MacCamera::State MacCamera::state() const
    {
        std::lock_guard lock(m->mutex);
        return m->state;
    }

    bool MacCamera::takeFrame(Frame& out)
    {
        std::lock_guard lock(m->mutex);
        if (!m->newFrame)
            return false;
        std::swap(out, m->frame);
        m->newFrame = false;
        return true;
    }

    bool MacCamera::takeScan(Scan& out, Frame* picture)
    {
        std::lock_guard lock(m->mutex);
        if (!m->newScan)
            return false;
        out = std::move(m->scan);
        if (picture)
            *picture = std::move(m->scanFrame);
        m->newScan = false;
        return true;
    }

    std::unique_ptr<Camera> camera() { return std::make_unique<MacCamera>(); }

    Scan scanImageFile(const std::string& path, bool receipt)
    {
        @autoreleasepool
        {
            NSURL* url = [NSURL fileURLWithPath:[NSString stringWithUTF8String:path.c_str()]];
            return runVision([[VNImageRequestHandler alloc] initWithURL:url options:@{}], receipt);
        }
    }
}
