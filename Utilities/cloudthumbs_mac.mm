// Compiled only on macOS. MRC, like the rest of Winnow's Objective-C++.
//
// The provider's thumbnail for a cloud placeholder, without downloading it. See
// Utilities/cloudthumbs.h for what was measured.

#include "Utilities/cloudthumbs.h"

#include <QString>

#import <Foundation/Foundation.h>
#import <QuickLookThumbnailing/QuickLookThumbnailing.h>
#include <CoreGraphics/CoreGraphics.h>

namespace {

QImage toQImage(CGImageRef cg)
{
    if (!cg) return QImage();
    const size_t w = CGImageGetWidth(cg);
    const size_t h = CGImageGetHeight(cg);
    if (w == 0 || h == 0) return QImage();
    QImage img(int(w), int(h), QImage::Format_ARGB32_Premultiplied);
    if (img.isNull()) return QImage();
    img.fill(Qt::transparent);
    CGColorSpaceRef cs = CGColorSpaceCreateDeviceRGB();
    if (!cs) return QImage();
    CGContextRef ctx = CGBitmapContextCreate(img.bits(), size_t(img.width()),
                                             size_t(img.height()), 8,
                                             size_t(img.bytesPerLine()), cs,
                                             uint32_t(kCGImageAlphaPremultipliedFirst)
                                                 | uint32_t(kCGBitmapByteOrder32Little));
    CGColorSpaceRelease(cs);
    if (!ctx) return QImage();
    CGContextSetBlendMode(ctx, kCGBlendModeCopy);
    CGContextDrawImage(ctx, CGRectMake(0, 0, w, h), cg);
    CGContextRelease(ctx);
    return img;
}

} // namespace

bool CloudThumbsPlatform::request(const QString &path, int size,
                                  std::function<void(QImage)> done)
{
    @autoreleasepool {
        NSURL *url = [NSURL fileURLWithPath:path.toNSString()];
        /*  LowQualityThumbnail ONLY. That is the provider's (or the system cache's)
            picture; Thumbnail would let a local generator open the file, which for a
            placeholder is the download this exists to avoid. */
        QLThumbnailGenerationRequest *rq = [[QLThumbnailGenerationRequest alloc]
            initWithFileAtURL:url
                         size:CGSizeMake(size, size)
                        scale:1
          representationTypes:QLThumbnailGenerationRequestRepresentationTypeLowQualityThumbnail];
        // Heap copy: the block outlives this frame, and a C++ object captured by value
        // in an MRC block is copied when the block is.
        auto *cb = new std::function<void(QImage)>(std::move(done));
        [[QLThumbnailGenerator sharedGenerator]
            generateBestRepresentationForRequest:rq
                               completionHandler:^(QLThumbnailRepresentation *r, NSError *) {
            QImage im;
            if (r && r.type != QLThumbnailRepresentationTypeIcon) im = toQImage(r.CGImage);
            (*cb)(im);
            delete cb;
        }];
        [rq release];
    }
    return true;
}
