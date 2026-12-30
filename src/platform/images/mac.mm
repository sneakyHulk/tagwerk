#include "../providers.h"

#import <Foundation/Foundation.h>
#import <ImageIO/ImageIO.h>

namespace tagwerk::provider
{
    Frame decodeImage(const std::vector<std::uint8_t>& bytes, int maxSide)
    {
        @autoreleasepool
        {
            NSData* data = [NSData dataWithBytes:bytes.data() length:bytes.size()];
            CGImageSourceRef source = CGImageSourceCreateWithData((__bridge CFDataRef)data, nullptr);
            if (!source)
                return {};
            NSDictionary* options = @{
                (id)kCGImageSourceCreateThumbnailFromImageAlways : @YES,
                (id)kCGImageSourceCreateThumbnailWithTransform : @YES,
                (id)kCGImageSourceThumbnailMaxPixelSize : @(maxSide)
            };
            CGImageRef image = CGImageSourceCreateThumbnailAtIndex(source, 0, (__bridge CFDictionaryRef)options);
            CFRelease(source);
            if (!image)
                return {};
            Frame f{int(CGImageGetWidth(image)), int(CGImageGetHeight(image)), {}};
            f.bgra.assign(size_t(f.width) * size_t(f.height) * 4, 255);
            CGColorSpaceRef colors = CGColorSpaceCreateDeviceRGB();
            CGContextRef context = CGBitmapContextCreate(
                f.bgra.data(), size_t(f.width), size_t(f.height), 8, size_t(f.width) * 4, colors,
                uint32_t(kCGImageAlphaPremultipliedFirst) | uint32_t(kCGBitmapByteOrder32Little));
            CGContextDrawImage(context, CGRectMake(0, 0, f.width, f.height), image);
            CGContextRelease(context);
            CGColorSpaceRelease(colors);
            CGImageRelease(image);
            return f;
        }
    }

    std::vector<std::uint8_t> encodeJpeg(const Frame& frame, int maxSide)
    {
        @autoreleasepool
        {
            std::vector<std::uint8_t> pixels = frame.bgra; // Core Graphics will die Daten beschreibbar
            CGColorSpaceRef colors = CGColorSpaceCreateDeviceRGB();
            CGContextRef context = CGBitmapContextCreate(
                pixels.data(), size_t(frame.width), size_t(frame.height), 8, size_t(frame.width) * 4, colors,
                uint32_t(kCGImageAlphaNoneSkipFirst) | uint32_t(kCGBitmapByteOrder32Little));
            CGImageRef image = CGBitmapContextCreateImage(context);
            NSMutableData* out = [NSMutableData data];
            CGImageDestinationRef target =
                CGImageDestinationCreateWithData((__bridge CFMutableDataRef)out, CFSTR("public.jpeg"), 1, nullptr);
            CGImageDestinationAddImage(target, image,
                                       (__bridge CFDictionaryRef) @{
                                           (id)kCGImageDestinationLossyCompressionQuality : @0.8,
                                           (id)kCGImageDestinationImageMaxPixelSize : @(maxSide)
                                       });
            const bool ok = CGImageDestinationFinalize(target);
            CFRelease(target);
            CGImageRelease(image);
            CGContextRelease(context);
            CGColorSpaceRelease(colors);
            const auto* p = static_cast<const std::uint8_t*>(out.bytes);
            return ok ? std::vector<std::uint8_t>(p, p + out.length) : std::vector<std::uint8_t>();
        }
    }
}
