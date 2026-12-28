#ifndef DEMOSAICFLOAT_H
#define DEMOSAICFLOAT_H

#include <QAtomicInt>
#include <opencv2/core.hpp>
#include <algorithm>
#include <atomic>
#include <functional>
#include <mutex>
#include <vector>
#include "ImageFormats/Raw/rawimage.h"

/*
    INTERNAL to the float-mosaic demosaics (demosaicrcd.cpp, demosaicdual.cpp,
    demosaicamaze.cpp, demosaicmarkesteijn.cpp): RCD, VNG4, AMaZE, the dual blend and,
    on X-Trans, Markesteijn, ported from greycard (GPL-3.0-or-later; see
    THIRD_PARTY_NOTICES.md). Not for use outside ImageFormats/Raw.

    WHITE BALANCED, THEN UNDONE. Those three are written, like their references in
    RawTherapee and darktable, for a mosaic with the white balance already applied:
    RCD's low-pass ratio and VNG's color differences mix the channels, and they assume
    a grey surface reads the same in all three. Winnow's decode stays camera-native (no
    white balance until Develop; see rawcolor.h), so Plane scales the mosaic by the
    file's as-shot multipliers, green = 1, and Unscale divides them back out of the
    result. A photosite's own channel therefore comes back as measured, to a rounding.
*/
namespace DemosaicFloat {

/* The mosaic as floats, white-normalised and white balanced. color is the Bayer color
   (0 R, 1 G, 2 B) by phase [y & 1][x & 1]; on an X-Trans plane (xtrans) the 6x6 map at
   the mosaic's origin is xt instead, and fc does not apply. */
struct Plane
{
    std::vector<float> s;
    int W = 0, H = 0;
    int color[2][2] = {{0, 1}, {1, 2}};
    bool xtrans = false;
    uint8_t xt[6][6] = {};
    float mul[3] = {1.0f, 1.0f, 1.0f};
    float ceiling = 1.0f;           // max(1, largest sample): the clamp the ports use

    int fc(int y, int x) const { return color[y & 1][x & 1]; }
    float at(int y, int x) const { return s[static_cast<size_t>(y) * W + x]; }
};

/* The file's as-shot multipliers, green = 1. A file that states none (or nonsense) is left
   unbalanced (1, 1, 1): the algorithms still run, only less well on strong casts. AHD
   (demosaic.cpp) works under the same balance. */
void BalanceMul(const RawImage &raw, float mul[3]);

/* Build the plane. False for an invalid mosaic, and for a non-Bayer one unless
   allowXTrans (then an X-Trans mosaic makes an X-Trans plane, for Markesteijn). */
bool MakePlane(const RawImage &raw, Plane &p, bool allowXTrans = false);

/* Divide the white balance back out of interleaved RGB (camera-native again). */
void Unscale(std::vector<float> &rgb, const float mul[3]);

/* One pixel of a 3x3 same-color mean (the sample itself for its own color), edges
   using the neighbours that exist: greycard's bilinear_pixel, the border fill of every
   port here. */
void BilinearPixel(const Plane &p, int y, int x, float out[3]);

/*
    Rows 0..n-1 in parallel on OpenCV's pool (as demosaic.cpp's ParallelRows, and for
    the same reason: these run on ImageCache and developRenderPool threads). fn(y0, y1)
    does a half-open range of rows; ranges are handed out in blocks of `grain` rows.
    abort is polled per block; progress (when set) gets (done, total) in the caller's
    units, mapped from this pass by base + span * fraction. Returns false on abort.
*/
struct Progress
{
    std::function<void(int, int)> fn;
    int total = 1000;
    /* Call with this pass's share of the bar. */
    void report(int base, int span, int done, int of) const
    {
        if (fn && of > 0) fn(base + static_cast<int>(static_cast<long long>(span) * done / of),
                             total);
    }
};

template <class Fn>
bool ParallelBlocks(int n, int grain, const QAtomicInt *abort, const Progress *prog,
                    int base, int span, Fn fn)
{
    if (n <= 0) return true;
    const int blocks = (n + grain - 1) / grain;
    std::atomic<bool> stop{false};
    std::atomic<int> done{0};
    std::mutex progressMutex;
    cv::parallel_for_(cv::Range(0, blocks), [&](const cv::Range &r) {
        for (int b = r.start; b < r.end; ++b) {
            if (stop.load(std::memory_order_relaxed)) return;
            if (abort && abort->loadAcquire()) {
                stop.store(true, std::memory_order_relaxed);
                return;
            }
            const int y0 = b * grain;
            fn(y0, std::min(n, y0 + grain));
            const int d = done.fetch_add(1, std::memory_order_relaxed) + 1;
            if (prog && prog->fn && progressMutex.try_lock()) {
                prog->report(base, span, d, blocks);
                progressMutex.unlock();
            }
        }
    });
    return !stop.load();
}

/* RCD (demosaicrcd.cpp). rgb is interleaved, white-balanced like the plane. */
bool Rcd(const Plane &p, std::vector<float> &rgb, const QAtomicInt *abort,
         const Progress *prog, int base, int span);

/* VNG4 over rows y0..y1 into out (exactly those rows of interleaved RGB). Set up once
   per frame (the terms per CFA phase), run per band: the dual blend consumes it band by
   band so the soft half is never a second frame. */
class Vng4
{
public:
    explicit Vng4(const Plane &p);
    void Rows(int y0, int y1, float *out) const;
    static constexpr int kBand = 64;

private:
    struct Term { int dy1, dx1, dy2, dx2; float weight; float grads[8]; };
    const Plane &p;
    int color4[2][2];               // dcraw's four colors: R 0, G on R rows 1, B 2, G 3
    std::vector<Term> terms[2][2];
    bool tooSmall = false;
    int fc4(int y, int x) const { return color4[y & 1][x & 1]; }
    float plane(int c, int y, int x) const;
    float green(int y, int x, const float *cache, int W) const;
    void greens(int g0, int g1, float *gout, float *cache) const;
};

bool Vng4Run(const Plane &p, std::vector<float> &rgb, const QAtomicInt *abort,
             const Progress *prog, int base, int span);

/*
    AMaZE (demosaicamaze.cpp): RawTherapee's, on 160 px tiles with 16 px reflected
    margins, each tile on its own scratch (about 2.7 MB), the outer 3 px bilinear.
*/
bool Amaze(const Plane &p, std::vector<float> &rgb, const QAtomicInt *abort,
           const Progress *prog, int base, int span);

/*
    Markesteijn (demosaicmarkesteijn.cpp): Fujifilm X-Trans, dcraw's and RawTherapee's,
    on 114 px tiles stepping by 98, a band of tiles a thread. passes 1 (four directions)
    or 3 (eight, the sharper: greycard's X-Trans default). p must be an X-Trans plane
    (MakePlane with allowXTrans); the outer 8 px (3 passes) or 11 px (1) are a 3x3
    weighted mean. The result is clamped to 0..p.ceiling.
*/
bool Markesteijn(const Plane &p, int passes, std::vector<float> &rgb,
                 const QAtomicInt *abort, const Progress *prog, int base, int span);

/* The detail half of a dual demosaic. */
enum class Detail { Rcd, Amaze };

/* What a dual demosaic decided. */
struct DualStats
{
    float threshold = 0.0f;         // the contrast threshold (at mid grey); 0 = RCD alone
    bool fromNoise = false;         // from the noise model, else the tile search
    float flatShare = 0.0f;         // the share of the frame that came from VNG4
};

/*
    Dual: `detail` (RCD or AMaZE) where there is detail, VNG4 where flat
    (demosaicdual.cpp). noiseA / noiseB
    (both or neither): the mosaic's noise model BEFORE the white balance, variance =
    a * level + b per channel at white = 1 (LearnedDenoise::Measure). With it the
    threshold follows the noise per lightness (greycard's DualContrast::Noise, what its
    pipeline uses); without it RawTherapee's tile search, which gives up -- RCD alone --
    on a frame too noisy to hold a flat tile.
*/
bool Dual(const Plane &p, std::vector<float> &rgb, const QAtomicInt *abort,
          const Progress *prog, const float *noiseA = nullptr,
          const float *noiseB = nullptr, DualStats *stats = nullptr,
          Detail detail = Detail::Rcd);

} // namespace DemosaicFloat

#endif // DEMOSAICFLOAT_H
