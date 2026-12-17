#ifndef MERGEALIGN_H
#define MERGEALIGN_H

#include <cstdint>
#include <string>
#include <vector>

#include <opencv2/core.hpp>

/*
    WHETHER A BRACKET'S FRAME MOVED, and putting it back (ImageMerge, HDR).

    The test is greycard's (greycard-engine/src/merge/mod.rs check_moved): a fit on the
    band both frames hold (HdrMerge::fitPlanes), taken only past HdrMerge::kMoved px, and
    believed only where the picture has structure every way (HdrMerge::condition) and
    the move fits clearly better than none (HdrMerge::residual). A still frame of a flat
    horizon otherwise reads motion along it from its noise.

    The fit itself is OpenCV's ECC (findTransformECC) on the log of the planes, in place
    of greycard's own Lucas-Kanade pyramid (greycard-core/src/register.rs): first RIGID
    (MOTION_EUCLIDEAN, shift and turn) at 800 px, which converges over a handheld
    bracket's hundreds of pixels; then a HOMOGRAPHY from there at 800 and 2400 px. A
    camera held by hand tilts as well as shifts, and a tilt is a keystone no shift and
    turn can follow: greycard's rigid test, measured on a 1/100 s handheld ISO bracket
    (2026-12-17), left every frame 50-100 px off at the corners -- ghosted edges where
    Lightroom's merge was sharp. A homography that strays far from the rigid fit (a
    scene too plain to pin perspective) falls back to the rigid one.
*/
namespace MergeAlign {

struct Result {
    bool fitted = false;        // the fit converged
    bool believed = false;      // ... and the move is real: resample by warp
    double moved = 0.0;         // the largest corner displacement, full-res px
    cv::Matx33d warp = cv::Matx33d::eye();   // homography, reference -> frame coords
    std::string note;           // the fit used, or why not believed, for the issue log
};

/* Did frame (interleaved camera RGB, w x h, exposure e relative to the reference)
   move off reference? */
Result checkMoved(const float *reference, const float *frame, int w, int h, double e);

/* rgb (w x h x 3) resampled onto the reference by warp (Lanczos), held to its own range
   so the kernel's ring at a hard edge adds nothing under its darkest or over its
   brightest; outside the frame NaN. mask is rebuilt with HdrMerge::clipMask against
   clip, grown by the kernel's reach as well. */
void resample(std::vector<float> &rgb, std::vector<uint8_t> &mask, int w, int h,
              const cv::Matx33d &warp, const float clip[3]);

} // namespace MergeAlign

#endif // MERGEALIGN_H
