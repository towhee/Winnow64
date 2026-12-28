#ifndef DEMOSAIC_H
#define DEMOSAIC_H

#include <vector>
#include <functional>
#include <QAtomicInt>
#include "ImageFormats/Raw/rawimage.h"

/*
    Reconstructs a full-color image from a single-channel CFA mosaic. The demosaicer
    is deliberately camera-agnostic: it sees only the mosaic and its CFA pattern
    (RawImage), never a vendor or file format. This lets it be unit tested on synthetic
    mosaics and shared by every RawFormat subclass.

    Output is an interleaved float RGB buffer (size width*height*3, range 0..1 relative
    to the white level) which RawColor then converts to a display QImage.
*/
class Demosaic
{
public:
    /*
        Bayer algorithms. A Bayer mosaic smaller than 4x4 always takes Bilinear (PPG / AHD
        read two photosites out). Fuji X-Trans has no H/V structure for PPG or AHD to use:
        Bilinear gives XTransWindow there, Ppg / Ahd give XTransDirectional, and the
        float algorithms (Rcd .. DualAmaze) give Markesteijn (below).

        Bilinear  3x3 same-color average. Fast and soft; zips color along edges.
        Ppg       Patterned Pixel Grouping (Chuan-kai Lin): green from the flattest of four
                  directions, red/blue by color difference. ~Bilinear's cost, far sharper.
        Ahd       Adaptive Homogeneity-Directed (Hirakawa & Parks, IEEE TIP 2005):
                  horizontal and vertical candidates chosen per pixel by CIELab
                  homogeneity. What the decode uses for Faster. Works white balanced
                  and divides the balance back out, as the float algorithms below do.

        From greycard (trial A1, adopted 2026-11-30). The decode uses DualAmaze for
        Better (RawRender::Quality); the others are kept, selected by nothing:
        Rcd       Ratio Corrected Demosaicing (Luis Sanz Rodriguez): green by ratio-
                  corrected, gradient-weighted estimates blended by a directional
                  statistic. darktable's default. Sharp, clean on round edges and point
                  lights; can maze in flat noise.
        Vng4      dcraw's Variable Number of Gradients, the two greens kept apart
                  (RawTherapee). Never mazes; soft. The flat half of Dual.
        Amaze     Aliasing Minimization and Zipper Elimination (Emil Martinec,
                  RawTherapee): Hamilton-Adams and adaptive color ratios per axis, a
                  Nyquist-texture test with area statistics, diagonal chroma. The
                  sharpest on fine regular detail; can maze in flat noise.
        Dual      RCD where there is detail, VNG4 where flat, by a blurred sigmoid mask
                  in local L* contrast, the threshold from the frame's noise model
                  (setNoiseModel) or its flattest mid-tone tile (RawTherapee's dual).
        DualAmaze The same with AMaZE as the detail half: greycard's default.
        Markesteijn1, Markesteijn3
                  X-Trans only: Frank Markesteijn's (dcraw, RawTherapee), green in four
                  directions from the hexagon of greens round each site, then red and
                  blue as color differences, the directions averaged where YPbPr
                  homogeneity picks them. Three passes refine green in four more
                  directions: the sharper, and what every float algorithm above
                  gives on X-Trans, as greycard resolves a Bayer method on an X-Trans
                  frame to its X-Trans default. On Bayer they give Ahd.
        These run on a WHITE-BALANCED float copy of the mosaic, as their references
        assume, and divide the balance back out (demosaicfloat.h). Ported from greycard
        (GPL-3.0-or-later): demosaicrcd.cpp, demosaicamaze.cpp, demosaicdual.cpp,
        demosaicmarkesteijn.cpp.

        PPG and AHD are ported from LightCraft (crates/raw/src/demosaic/{ppg,ahd}.rs, MIT,
        see THIRD_PARTY_NOTICES.md), which implemented them from the published papers;
        XTransDirectional from its xtrans.rs, LightCraft's own design.
        Every algorithm reproduces a constant-color mosaic exactly and keeps each
        photosite's own channel as measured (Markesteijn: as measured to a rounding, after
        the balance; its border is a 3x3 weighted mean).
    */
    enum Algorithm {
        Bilinear,
        Ppg,
        Ahd,
        Rcd,
        Vng4,
        Dual,
        Amaze,
        DualAmaze,
        Markesteijn1,
        Markesteijn3
    };
    static bool IsDual(Algorithm a) { return a == Dual || a == DualAmaze; }

    static const char *Name(Algorithm a);

    Demosaic() = default;

    /* Demosaic raw.cfa into interleaved RGB floats. Returns false for unsupported
       patterns (e.g. XTrans), an invalid RawImage, or if abort is signalled mid-run.
       progress (when set) is called periodically as (rowsDone, totalRows) for the
       status bar -- the demosaic is a visible slice of a "Denoise raw" decode. */
    bool Run(const RawImage &raw,
             std::vector<float> &rgb,
             Algorithm algo = Ahd,
             const QAtomicInt *abort = nullptr,
             const std::function<void(int, int)> &progress = {});

    /* Dual's noise model (LearnedDenoise::Measure: variance = a * level + b per
       channel, white = 1, before the white balance). Set before Run; without one Dual
       falls back to RawTherapee's tile search for its threshold. */
    void setNoiseModel(const float a[3], const float b[3]);
    void clearNoiseModel() { haveNoise = false; }
    /* What the last Dual run decided (logging): its threshold at mid grey (0 = RCD
       alone), whether it came from the noise model, and the share taken from VNG4. */
    struct DualInfo { float threshold = 0.0f; bool fromNoise = false; float flatShare = 0.0f; };
    DualInfo lastDual() const { return dualInfo; }

    /* Color of photosite (row,col) for a Bayer pattern: 0=R, 1=G, 2=B. */
    static int BayerColorAt(CfaPattern pattern, int row, int col);

private:
    bool haveNoise = false;
    float noiseA[3] = {0, 0, 0}, noiseB[3] = {0, 0, 0};
    DualInfo dualInfo;

    bool PpgBayer(const RawImage &raw, std::vector<float> &rgb,
             const QAtomicInt *abort,
             const std::function<void(int, int)> &progress);

    bool AhdBayer(const RawImage &raw, std::vector<float> &rgb,
             const QAtomicInt *abort,
             const std::function<void(int, int)> &progress);

    bool Bilinear3x3(const RawImage &raw, std::vector<float> &rgb,
                     const QAtomicInt *abort,
                     const std::function<void(int, int)> &progress);

    /* Fuji X-Trans: LightCraft's edge-weighted color-difference interpolation (see the
       definition). The shipping X-Trans path. */
    bool XTransDirectional(const RawImage &raw, std::vector<float> &rgb,
                           const QAtomicInt *abort,
                           const std::function<void(int, int)> &progress);

    /* Fuji X-Trans: per-pixel average of same-color photosites in a 5x5 window (the 6x6
       pattern guarantees all three colors in that window), native color kept exact. */
    bool XTransWindow(const RawImage &raw, std::vector<float> &rgb,
                      const QAtomicInt *abort,
                      const std::function<void(int, int)> &progress);

};

#endif // DEMOSAIC_H
