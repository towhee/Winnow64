#ifndef HDRMERGE_H
#define HDRMERGE_H

#include <array>
#include <cstddef>
#include <cstdint>
#include <vector>

/*
    THE HDR MERGE OF A BRACKET, in camera space (Tools > Image Merge > HDR...).

    Ported from greycard's merge (greycard-core/src/merge/mod.rs, jessolmstead/greycard,
    GPL-3.0-or-later; see THIRD_PARTY_NOTICES.md). The orchestration -- decode, align,
    write -- is ImageMerge/hdrmergejob.cpp; this file is the arithmetic, Qt-free, so the
    unit test (tests/unit/tst_hdrmerge.cpp) drives it on synthetic brackets.

    Each frame comes in as a camera-native decode (RawFormat::Decode's base: demosaiced
    camera RGB, black subtracted, 1 = the declared white, no white balance, no clamp), so
    a photosite the sensor saturated reads its clip in its own channel. The merge:

      o puts every frame on the REFERENCE's scale by its exposure relative to the
        reference, read from EXIF and then MEASURED from the pixels both frames hold well
        (refineExposure) -- shutters miss their marks by a few percent, and a merge on the
        marks shows it as banding where the weights change hands;
      o drops each frame's clipped samples (clipMask), grown by the demosaic's reach;
      o averages the rest by the inverse of their variance on that scale (Accumulator),
        so a brighter frame's cleaner shadows outweigh a darker frame's by the square of
        the exposure between them;
      o where every frame clipped, takes the darkest frame's own value, after the decode's
        highlight rebuild (Accumulator::fillClipped).

    The merge is a per-pixel sum, so it streams: frames are added one at a time and the
    accumulators are all that grows, a sum and a weight a pixel whatever the count.

    The written file is stored divided by its brightest white-balanced sample (headroom)
    with BaselineExposure saying the stops; noiseProfile says its noise as a DNG
    NoiseProfile.

    Masks are one byte a pixel: 1 = clipped (or outside a resampled frame), 0 = usable.
*/
namespace HdrMerge {

/* A sample at or over this fraction of its channel's clip, in any channel, is clipped:
   the demosaic softens a saturated photosite's neighbors a little under it. */
constexpr float kClip = 0.97f;
/* How far a clipped pixel's mask is grown: the demosaic's reach around a saturated
   photosite. */
constexpr int kGrow = 2;
/* The band the exposure is measured over: pixels both frames hold above this fraction
   of clip (out of the read noise) ... */
constexpr float kLow = 0.01f;
/* ... and under this one (below the knee where a sensor's response bends). */
constexpr float kKnee = 0.7f;
/* Fewer pixels than this in the band and the exposure is not measured. */
constexpr std::size_t kMinSamples = 1000;
/* A frame that moved more than this many pixels (at a corner) is resampled onto the
   reference; less is left as it is. */
constexpr double kMoved = 0.1;
/* Below this ratio of a plane's structure-tensor eigenvalues its structure runs one way
   (a horizon) and a translation along it is not to be read from it. */
constexpr double kMinCondition = 0.05;
/* A move a fit finds is taken only when it leaves at most this share of the identity's
   residual. */
constexpr double kBetter = 0.9;

/* A frame's EXIF exposure: shutter times ISO over the f-number squared, in arbitrary
   units only a ratio means anything in. A missing ISO or f-number counts as the same
   for every frame; 0 (none) without a shutter. */
double exifExposure(double exposureTime, double iso, double fNumber);

/* The frame a bracket is merged onto: the middle exposure (a frame with none, 0, counts
   as the darkest); of an even count, the darker of the middle two, which clips less. */
int middle(const std::vector<double> &exposures);

/* Camera luminance, the mosaic's weighting: green counted twice. */
inline float luma(const float *p) { return 0.25f * p[0] + 0.5f * p[1] + 0.25f * p[2]; }

/* The pixels of rgb (interleaved camera RGB, w x h) with any channel at or over kClip of
   its channel's clip (clip[c], 1 = the declared white), or not finite (outside a
   resampled frame), grown by kGrow + extraGrow. */
std::vector<uint8_t> clipMask(const float *rgb, int w, int h, const float clip[3],
                              int extraGrow = 0);

/* mask grown by r pixels each way, a square: rows first, then columns. */
std::vector<uint8_t> grow(const std::vector<uint8_t> &mask, int w, int h, int r);

/* An exposure measured from the pixels: the frame's over the reference's. */
struct Measured {
    bool valid = false;
    double ratio = 1.0;
    std::size_t samples = 0;
};

/* The exposure of frame relative to reference (n pixels each, interleaved RGB, with
   their clip masks): the median ratio of their luminances over the pixels neither
   clipped and both hold between kLow and kKnee. Invalid with fewer than kMinSamples. */
Measured refineExposure(const float *reference, const uint8_t *referenceMask,
                        const float *frame, const uint8_t *frameMask, std::size_t n);

/* The two luminance planes a fit of frame onto reference reads: the frame's divided by
   its exposure e onto the reference's scale, and both held to the band both frames hold
   well, from kLow of the darker frame's clip to kKnee of the brighter's. A clip's edge
   then falls at the same light in both, and the darker frame's shadows, mostly noise,
   are flat in both. */
void fitPlanes(const float *reference, const float *frame, std::size_t n, double e,
               std::vector<float> &a, std::vector<float> &b);

/* How well a translation is posed on plane (w x h, linear, positive): the smaller over
   the larger eigenvalue of the structure tensor of its log, read at an eighth of its
   size. Near 1 for structure every way, near 0 for structure one way. */
double condition(const std::vector<float> &plane, int w, int h);

/* The RMS difference of the logs of a and b, their mean difference taken out, over the
   pixels both hold (finite, positive): what a fit's move is judged by. */
double residual(const std::vector<float> &a, const std::vector<float> &b);

/* A frame's noise as the weights read it, in its own sensor units: variance
   shot * level + read. */
struct Noise {
    float shot = 2e-5f;
    float read = 6e-8f;

    /* What a frame with no noise measured is taken to have: a sensor of about 50,000
       electrons at clip and a read noise near 2^-12 of it. Only the ratio between frames
       moves the weights, and a bracket's frames share their sensor. */
    static Noise assumed() { return Noise{2e-5f, 6e-8f}; }
    /* One step of a 14-bit sensor, squared, in units of its clip: no sensor reads with
       less, and under it a black sample's weight pins its pixel to black. */
    static constexpr float kReadFloor = 1.0f / (16384.0f * 16384.0f);

    /* This noise for a frame shot at r times the ISO: the shot term grows with the gain,
       the read term (the same in electrons) with its square. */
    Noise atIso(float r) const { return Noise{shot * r, read * r * r}; }
    float variance(float level) const;
};

/*
    What pairs of frames say of the sensor's noise: a frame divided by its exposure less
    the reference cancels the scene and leaves their two noises, so its variance at each
    level, unlike one frame's own estimate, does not read an edge as noise. fit() reads
    one shot and read term, in the reference's units, from every pair.
*/
class PairNoise {
public:
    /* The pair of frame (exposure e relative to the reference, shot at r times its ISO)
       and reference, both camera RGB with their clip masks, n pixels. */
    void add(const float *reference, const uint8_t *referenceMask, const float *frame,
             const uint8_t *frameMask, std::size_t n, double e, double r);
    /* False with too few levels, or no fit with a positive shot term. */
    bool fit(Noise &out) const;

private:
    struct Point { double u, v, var; };
    std::vector<Point> points;
};

/* One frame as the accumulator takes it. */
struct Frame {
    const float *rgb = nullptr;         // w x h x 3, the frame's own sensor units
    const uint8_t *mask = nullptr;      // w x h
    double exposure = 1.0;              // relative to the reference
    Noise noise;
};

/*
    The merge's running sums: each channel's weighted sum on the reference's scale and the
    weight, one a pixel. A weight below zero marks a pixel every frame clipped, its value
    set whole by fillClipped.
*/
class Accumulator {
public:
    Accumulator(int w, int h);
    int width() const { return w; }
    int height() const { return h; }
    std::size_t bytes() const { return (sum.size() + weight.size()) * sizeof(float); }

    /* frame added: each sample it holds unclipped divided by its exposure onto the
       reference's scale, weighted by the inverse of its variance there,
       e^2 / (shot * l + read) at its own luminance l. One weight a pixel for all three
       channels, so a pixel's color comes from the same frames as its brightness. */
    void add(const Frame &frame);
    /* Where no frame added so far held the pixel, darkest's own value on the reference's
       scale, set whole: called once every frame is in. Returns how many pixels it set. */
    std::size_t fillClipped(const Frame &darkest);
    /* The merge, each pixel's weighted mean on the reference's scale. Empties this. */
    std::vector<float> finish();
    /* Each frame added: its exposure and noise, for the noise profile. */
    const std::vector<std::pair<double, Noise>> &frames() const { return added; }

private:
    int w, h;
    std::vector<float> sum;
    std::vector<float> weight;
    std::vector<std::pair<double, Noise>> added;
};

/* The brightest finite sample of rgb, never under 1. */
float brightest(const std::vector<float> &rgb);

/* rgb's samples over bound held to it; returns how many were. A merged sample is a
   weighted mean of unclipped samples or the darkest frame's own value, so none can be
   over the darkest frame's brightest over its exposure; one that is was made by the
   arithmetic, and would set the headroom the whole file is divided by. */
std::size_t holdTo(std::vector<float> &rgb, float bound);

/* The headroom the merge needs so neither the writer's white level nor the develop's
   clip after the gains bites: its brightest white-balanced sample, never under 1. */
float headroom(const std::vector<float> &rgb, const float gains[3]);

/* The merge's variance at level on the reference's scale: the inverse of the summed
   inverse variances of the frames that hold it unclipped there, or the darkest frame's
   alone where none does. */
double varianceAt(const std::vector<std::pair<double, Noise>> &frames, double level);

/* A DNG NoiseProfile (S, O) for the merge stored divided by headroom: the line S*y + O
   whose largest ratio to the merge's variance, either way, is smallest over the stored
   levels from 2^-14 up to the reference's clip, a quarter stop apart. */
std::array<double, 2> noiseProfile(const std::vector<std::pair<double, Noise>> &frames,
                                   float headroom);

} // namespace HdrMerge

#endif // HDRMERGE_H
