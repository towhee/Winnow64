#ifndef GREYCARDDENOISE_H
#define GREYCARDDENOISE_H

#include "ImageFormats/Raw/rawimage.h"
#include <QAtomicInt>
#include <QString>
#include <QVector>
#include <functional>
#include <vector>

namespace ModelStore { enum class Model; }

/*
    GREYCARD TRIAL A3 -- GREYCARD'S LEARNED RAW DENOISE (Develop/greycard.h,
    notes/GreycardPlan.md A3).

    Ported from greycard (github.com/jessolmstead/greycard @6986f89, Copyright Jess
    Olmstead, GPL-3.0-or-later): the tiling and the checks of
    crates/greycard-ai/src/denoise.rs, the variance-stabilizing transform (Vst) of
    crates/greycard-core/src/develop/denoise.rs, and the frame noise estimate (the Bayer
    half of estimate_noise, its block rows and its Line::Mosaic fit) of
    crates/greycard-core/src/develop/noise.rs. The networks are greycard's own three
    Bayer tiers (tools/denoise, weights GPL-3.0, huggingface.co/jessolmstead/
    greycard-denoise @0b468a8): fast v19 (1.2 M parameters), balanced v15 (2.3 M), best
    v20 (5.3 M). X-Trans (greycard @b79fa10a): run_xtrans and XMirror of denoise.rs, the
    X-Trans half of estimate_noise with planar_weights of develop/sites.rs, and the
    three X-Trans tiers (@39bced6: xtrans-fast-1, -balanced-1, -best-1, the Bayer
    tiers' shapes warm-started from them). See THIRD_PARTY_NOTICES.md.

    WHAT IT IS. One network that denoises AND demosaics: it replaces PMRID and the AHD
    demosaic together, so it runs where they do, on the in-house engine's "Denoise raw"
    base (RawFormat::Decode, makeDenoised). The user's Denoise raw amounts still blend
    that base toward the clean one (Develop::BlendRawDenoise), as for PMRID.

    THE CONTRACT (greycard's, unchanged). Bayer:
      in   "packed" [1, 4, h, w] float32: the mosaic, black-subtracted, white = 1, nothing
           below 0, WHITE-BALANCED (each photosite times its channel's gain, green = 1),
           packed R, G1, G2, B at half resolution, and each plane run through the Vst of
           its channel's noise model.
      out  "rgb" [1, 3, 2h, 2w] float32: RGB in the same stabilized space, per channel,
           at the mosaic's resolution. Taken out with the Vst's algebraic inverse (the
           network estimates the transform of the CLEAN signal).
    X-Trans:
      in   "mosaic" [1, 1, h, w] float32: the same samples at full resolution, each through
           its own color's Vst, sample (0, 0) at the CANONICAL phase (greycard's
           CfaPattern::xtrans(), kCanonicalXTrans); h and w whole multiples of 48 (the 6x6
           period times the network's 16). The network packs the plane itself.
      out  "rgb" [1, 3, h, w] float32, as Bayer's.

    THE NOISE MODEL. Variance a x + b per channel at level x (white = 1, before the white
    balance), measured from the frame itself (EstimateNoise, greycard's estimator: 16x16
    blocks, each photosite against the mean of its four same-color neighbors two away,
    the quietest quarter of each level bin, a weighted line). On X-Trans, whose sites of
    a color sit at no one offset, against every same-color site in its 5x5 weighted to
    be exact on a plane (PlanarWeights), each squared residual over its own 1 + sum w^2
    (EstimateNoiseXTrans). The gains then move it:
    y = g x has variance g a y + g^2 b (NoiseModel::afterGains). Measured on the mosaic
    BEFORE the opposed highlight rebuild, as greycard measures it; the network then sees
    the rebuilt mosaic, as greycard's does.

    TILES. 1024 photosites a side plus a 96 margin each way, so every session runs one
    shape, 608 x 608 packed (FixedDims h, w: CoreML compiles one static graph). The tile
    origins sit where the pattern reads RGGB and the edges are mirrored about the edge
    photosite, which keeps the Bayer phase. X-Trans: 1008 plus 96 (whole 48s), 1200 a
    side, the origins where the pattern reads canonical, mirrored about the sites nearest
    each edge whose canonical coordinate is 1 mod 3 (the pattern's axes), which keeps the
    X-Trans phase (XMirror). Each tile's answer is checked against its input
    (Implausible): a failed GPU allocation answers with garbage, not an error.

    WHAT COMES BACK. Interleaved camera RGB, width x height x 3, the white balance divided
    back out, white = 1, clamped at 0 below: exactly what Demosaic::Run hands
    RawColor::ToCameraNative, so nothing after it changes.

    Bayer (RGGB, BGGR, GRBG, GBRG) and X-Trans, each tier a network for each
    (ModelsFor). Not ported: greycard's fp16 files, its tile from free GPU memory.
*/
namespace GreycardDenoise {

/* In G::Greycard::DenoiseTier order: the value IS the enum's. */
enum class Tier { Off = 0, Fast = 1, Balanced = 2, Best = 3 };

const char *TierName(Tier t);       // "fast", "balanced", "best" ("off")

/* A tier's two networks, Bayer then X-Trans: what choosing the tier downloads. */
QVector<ModelStore::Model> ModelsFor(Tier t);

/* greycard's CfaPattern::xtrans() (0 R, 1 G, 2 B): what an X-Trans network reads. */
extern const uint8_t kCanonicalXTrans[6][6];

/* The offset within the 6x6 period at which xt (a RawImage's map at the mosaic origin)
   reads canonical: xt[(y + dy) % 6][(x + dx) % 6] == kCanonicalXTrans[y][x], the first
   of the two. False when xt is no shift of X-Trans. */
bool XTransOffset(const uint8_t xt[6][6], int &dx, int &dy);

/* The weights of least sum of squares that make a weighted sum of the samples at
   offsets (dy, dx) exact on a plane: they sum to 1, both first moments 0. False when
   the sites do not span a plane. greycard's planar_weights. */
bool PlanarWeights(const std::vector<std::pair<int, int>> &offsets, std::vector<float> &w);

/* Variance as a straight line in level, per channel R, G, B. */
struct NoiseModel {
    float a[3] = {0, 0, 0};         // shot noise: variance per unit of level
    float b[3] = {0, 0, 0};         // read noise: variance at level 0
    /* The model after each channel is multiplied by gains[c]. */
    NoiseModel afterGains(const float gains[3]) const;
};

struct NoiseEstimate {
    NoiseModel model;
    int blocks[3] = {0, 0, 0};      // unclipped blocks in each channel's line
    int bins[3] = {0, 0, 0};        // level bins with enough blocks to vote
};

/* Greycard's estimate of a Bayer mosaic's noise. samples: width x height levels, white
   = 1, before the white balance; (dx, dy) is where the pattern reads RGGB. A frame with
   no unclipped blocks gives a silent model (all zero). */
NoiseEstimate EstimateNoise(const float *samples, int width, int height, int dx, int dy);

/* The same of an X-Trans mosaic; xt is its 6x6 map at the samples' origin. */
NoiseEstimate EstimateNoiseXTrans(const float *samples, int width, int height,
                                  const uint8_t xt[6][6]);

/* The generalized Anscombe transform of one channel, greycard's closed forms. */
struct Vst {
    float a = 0.0f;
    float s0 = 0.0f;
    Vst() = default;
    Vst(float a, float b);
    float forward(float x) const;
    float inverseClean(float d) const;  // a d^2 / 4 + d s0, the clean signal's inverse
};

struct Tiling {
    int tile = 1024;                // photosites a side, before the margin
    int margin = 96;                // photosites of margin on every side
    int side() const { return tile + 2 * margin; }      // photosites
    int packedSide() const { return side() / 2; }       // the network's h and w
    /* X-Trans: the tile to the nearest whole number of 48s (one at least), the margin
       up to whole 24s, so every side is whole 48s and starts at the phase. The
       default's 1024 + 96 is 1008 + 96, 1200 a side: an X-Trans network's h and w. */
    static constexpr int kXTransStep = 48;
    void xtrans(int &tileOut, int &marginOut) const;
    int xtransSide() const;
};

/* One network pass: packed is 4 x half x half, rgb comes back 3 x 2half x 2half. False
   when the run failed. A seam so the tiling can be tested without a model. */
using Network = std::function<bool(const std::vector<float> &packed, int half,
                                   std::vector<float> &rgb)>;
using ProgressFn = std::function<void(int done, int total)>;

/* The tile loop of greycard's run_bayer. balanced: width x height white-balanced
   samples (white = 1); vst: per channel, from the model after the gains. out: width x
   height x 3, in the samples' (balanced) units, unclamped. False on a failed or
   implausible tile (why says which), or abort. */
bool RunTiles(const float *balanced, int width, int height, int dx, int dy,
              const Vst vst[3], const Tiling &tiling, const Network &net,
              std::vector<float> &out, const QAtomicInt *abort = nullptr,
              const ProgressFn &progress = {}, QString *why = nullptr);

/* Greycard's check of one tile's answer: a value that is not finite, or a core sitting
   further from its input on average than any denoiser moves it (3 stabilized units plus
   a twentieth of the tile's own range). Empty when plausible. */
QString Implausible(const std::vector<float> &packed, const float *rgb, int side,
                    int margin);

/* Tiles a mosaic of width x height takes at this tiling (for progress and timing). */
int TileCount(int width, int height, int dx, int dy, const Tiling &tiling);

/* The tile loop of greycard's run_xtrans. (dx, dy): XTransOffset. net is handed the
   stabilized mosaic, side x side at the canonical phase, and its side, and answers 3 x
   side x side. Otherwise as RunTiles. */
bool RunTilesXTrans(const float *balanced, int width, int height, int dx, int dy,
                    const Vst vst[3], const Tiling &tiling, const Network &net,
                    std::vector<float> &out, const QAtomicInt *abort = nullptr,
                    const ProgressFn &progress = {}, QString *why = nullptr);

/* Implausible for an X-Trans tile: mosaic is its stabilized input, side x side. */
QString ImplausibleXTrans(const std::vector<float> &mosaic, const float *rgb, int side,
                          int margin);

int TileCountXTrans(int width, int height, int dx, int dy, const Tiling &tiling);

struct Stats {
    QString backend;                // the session's ("CoreML", "CPU", ...)
    NoiseModel model;               // before the gains
    int tiles = 0;
    double noiseMs = 0.0, sessionMs = 0.0, runMs = 0.0, totalMs = 0.0;
    QString Summary() const;        // one line, for the log
};

/* Can this tier run here on a Bayer (or an X-Trans) mosaic: an inference backend is
   compiled in and that network's file is downloaded? Cheap: no session load. */
bool IsSupportedBuild(Tier t, bool xtrans = false);

/* Measure the noise of raw (black-subtracted, white = raw.white): call it BEFORE the
   opposed rebuild rewrites the clipped photosites. False for a mosaic neither Bayer nor
   X-Trans. */
bool Measure(const RawImage &raw, NoiseModel &model, double *ms = nullptr);

/* Denoise and demosaic raw (black-subtracted; after any mosaic highlight rebuild) with
   tier's network: rgb gets Demosaic::Run's layout and units (see the top). asShotMul:
   the decode's as-shot multipliers (CameraColor::asShotMul), normalized here to green =
   1. model: Measure's. False when the tier cannot run (no backend, no model file for
   the mosaic, neither Bayer nor X-Trans) or a tile failed; the reason is in why. */
bool Apply(const RawImage &raw, const float asShotMul[3], const NoiseModel &model, Tier t,
           std::vector<float> &rgb, const QAtomicInt *abort = nullptr,
           const ProgressFn &progress = {}, Stats *stats = nullptr, QString *why = nullptr);

} // namespace GreycardDenoise

#endif // GREYCARDDENOISE_H
