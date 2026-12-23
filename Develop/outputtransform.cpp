#include "Develop/outputtransform.h"
#include "Develop/outputlook.h"
#include "Develop/gamutop.h"
#include "Main/global.h"
#include <QtConcurrent>
#include <QThreadPool>
#include <QFuture>
#include <QVector>
#include <QtGlobal>
#include <QMutex>
#include <cmath>
#include <memory>
#include <utility>
#include <vector>
#include <array>

namespace {

inline float Clamp01(float v) { return v < 0.0f ? 0.0f : (v > 1.0f ? 1.0f : v); }

/* Linear -> sRGB transfer (IEC 61966-2-1). */
inline float SrgbGamma(float v)
{
    v = Clamp01(v);
    return v <= 0.0031308f ? 12.92f * v
                           : 1.055f * std::pow(v, 1.0f / 2.4f) - 0.055f;
}

/* Adobe RGB (1998) transfer: a pure power curve, gamma 563/256 = 2.19921875 exactly (the
   spec's odd number, not 2.2 -- the difference is visible in a gradient). */
constexpr float kAdobeGammaInv = 256.0f / 563.0f;

/*
    The working space -> linear output primaries, row major. Both are the product of
    source->XYZ and XYZ->target with matching D65 white, so no chromatic adaptation is
    involved and each row sums to 1 (white -> white).

    Adobe RGB shares sRGB's red and blue primaries and differs only in green, which is why
    its matrix is mostly identity when the source is sRGB -- red borrows from green, and
    blue borrows a little green back.
*/
struct Encoding {
    float m[9];         // primaries matrix; unused when identity
    bool  identity;     // source primaries == output primaries: skip the matrix entirely
    float gammaInv;     // 0 => sRGB piecewise transfer, else a pure power curve
};

/* The linear space an output space's primaries correspond to. */
ColorSpaceMath::ColorSpace LinearOf(OutputTransform::Space space)
{
    using CS = ColorSpaceMath::ColorSpace;
    switch (space) {
    case OutputTransform::Space::DisplayP3: return CS::LinearP3;
    case OutputTransform::Space::AdobeRGB:  return CS::LinearAdobeRGB;
    case OutputTransform::Space::Rec2020:
    case OutputTransform::Space::Layer:
    case OutputTransform::Space::LayerBeforeLook: return CS::LinearRec2020;
    case OutputTransform::Space::sRGB:      break;
    }
    return CS::LinearSRGB;
}

/*
    The primaries matrix is DERIVED from the source space rather than tabulated, because
    the source is no longer always sRGB: it is whatever ColorSpaceMath::kWorking is. The
    hardcoded sRGB->P3 and sRGB->AdobeRGB matrices this replaces are what
    matrix(LinearSRGB, ...) produces, so nothing changes while the working space is sRGB
    -- but the day it widens, these follow instead of silently mis-converting.
*/
Encoding EncodingFor(OutputTransform::Space space, ColorSpaceMath::ColorSpace from)
{
    const ColorSpaceMath::ColorSpace to = LinearOf(space);
    const float gammaInv =
        (space == OutputTransform::Space::AdobeRGB) ? kAdobeGammaInv : 0.0f;

    Encoding e{};
    e.identity = (from == to);
    e.gammaInv = gammaInv;
    if (!e.identity) {
        float m[3][3];
        ColorSpaceMath::matrixF(from, to, m);
        for (int i = 0; i < 3; ++i)
            for (int j = 0; j < 3; ++j) e.m[i * 3 + j] = m[i][j];
    } else {
        e.m[0] = e.m[4] = e.m[8] = 1.0f;
    }
    return e;
}

/* Primaries conversion, in LINEAR -- before the transfer function, after the tone curve.
   Values above 1 are left alone here; the transfer clamps. */
inline void ToPrimaries(const float m[9], float &r, float &g, float &b)
{
    const float R = m[0]*r + m[1]*g + m[2]*b;
    const float G = m[3]*r + m[4]*g + m[5]*b;
    const float B = m[6]*r + m[7]*g + m[8]*b;
    r = R; g = G; b = B;
}

/* Linear -> the output space's transfer function. */
inline float Transfer(float v, float gammaInv)
{
    return gammaInv > 0.0f ? std::pow(Clamp01(v), gammaInv) : SrgbGamma(v);
}

/*
    THE FILMIC VIEW TRANSFORM (labelled "Standard roll-off"): a fixed exposure lift
    followed by the ACES (Narkowicz) shoulder, applied in linear before the transfer
    function. A raw render is scene-linear and otherwise lands dark and flat; this lifts
    the midtones and rolls highlights off smoothly instead of hard-clipping.

    REFITTED 2026-10-04 AGAINST FIVE LIGHTROOM EXPORTS, and it is now three fitted
    numbers -- the lift (kBaselineExposure) and the two toe terms (b, e) of the Narkowicz
    rational -- with the shoulder terms (a, c, d) unchanged, so the curve keeps its shape
    and its smooth roll-off.

    WHY THE OLD SINGLE-NUMBER FIT FAILED. It was a lift alone (1.191, after an earlier
    1.6), fitted on one well-exposed frame each time. Two things were missing. (1)
    Adobe's per-camera BaselineExposure (+0.15 EV on an ILCE-1, +0.35 on an A9 II or a
    D7200), which Winnow did not apply, so each fit absorbed ONE camera's value -- that
    is most of the "unexplained" 0.43 EV between the 1.6 (A9 II) and 1.191 (ILCE-1)
    fits. It is now applied per body at
    stage 0 (Develop/baselineexposure.h), BEFORE this curve, so the lift no longer carries
    it. (2) The Narkowicz toe: its slope at black is b/e = 0.21, which crushed low-key
    frames -- a dim indoor portrait rendered 0.5-0.9 EV darker than Lightroom through the
    shadows, and per-channel curves in that steep region also oversaturated skin, which
    read as "redder".

    THE FIT. Lightroom Classic 15.5 exports (Adobe Standard, defaults, lens corrections
    off, 16-bit sRGB) of three ILCE-1 frames (low-key portrait, indoor, bright outdoor),
    an ILCE-1M2 frame with a near-clipped highlight, and a D7200 frame held out. Winnow's
    scene-linear luminance (Adobe Standard, after stage 0) was quantile-matched to
    Lightroom's -- a histogram fit, so framing differences do not matter -- which recovers
    Lightroom's tone curve per image. The four Sony frames collapse onto ONE curve within
    ~1 level once BaselineExposure is applied, so there is one curve to fit. RMS error in
    levels of 255 (ILCE-1 x3 / ILCE-1M2 / D7200 held out):

        old lift-only curve       7.4  12.5  12.8 / 14.4 / 13.9
        refitted (these numbers)  0.8   1.5   1.5 /  2.4 /  2.4

    (The first refit, the same morning, fed Sony pixels scaled x1.069 on the mistaken
    belief that Winnow normalised ARWs to the SR2 WhiteLevel 15360; it uses 16383, the
    raw IFD's value, deliberately -- libraw and Adobe's own DNG of the file agree. That
    put every Sony render 0.1 EV dark against the fit; the lift moved 2.685 -> 2.869.)

    A fit with ALL six constants free does better on paper (0.5-1.9) but reaches white at
    sensor white -- no roll-off above it, so any push clips. Rejected: the roll-off is the
    point of this transform. The refit still reaches white only at 2.48x sensor white
    (the old one at 6.08x); with these constants 2.32x; the ILCE-1M2's near-white wing matches Lightroom to 4 levels.
    Harness: libraw camera-native pixels fed through Winnow's own Characterise / Develop /
    OutputTransform (notes/Documentation.txt, "Standard roll-off refit").

    This WAS the pipeline's only look, applied unconditionally to scene-referred data. It
    is now one value of OutputTransform::ViewTransform, and it is the default.
    Display-referred input still skips it -- see the header: a JPEG already carries its
    camera's tone curve.
*/
constexpr float kBaselineExposure = 2.869f;     // the lift; see the fit above
constexpr float kFilmicToeB = 0.2166f;          // toe terms, refitted (were 0.03, 0.14)
constexpr float kFilmicToeE = 1.0550f;

inline float FilmicTone(float v)
{
    v *= kBaselineExposure;
    if (v < 0.0f) v = 0.0f;
    const float a = 2.51f, b = kFilmicToeB, c = 2.43f, d = 0.59f, e = kFilmicToeE;
    return Clamp01((v * (a * v + b)) / (v * (c * v + d) + e));
}

/*
    AgX -- a wide-latitude view transform whose point is HIGHLIGHT HUE INTEGRITY.

    THE PROBLEM IT SOLVES. A per-channel filmic curve (Filmic above) compresses each
    channel independently, so a saturated color loses its channels one at a time as it
    brightens: a saturated red marches to orange, a blue to purple. That is where the
    "notorious six" skews come from, and it is also why a brightened radial mask clips to
    a flat patch -- the falloff calibrated in maskfalloff.h becomes invisible in the core.
    HighlightRolloff was reaching for the same thing, but only above 1.0 and only as a
    threshold hack (and on the Filmic path it is dead code, because Filmic clamps first).

    THE SHAPE. Inset the primaries toward the achromatic axis, apply the curve in that
    compressed space over a wide log2 window, then outset back. Because the curve runs in
    a space where the primaries are pulled together, a bright saturated color desaturates
    smoothly toward white over many stops instead of clipping channel by channel.

        working -> sRGB primaries -> INSET -> log2 window -> sigmoid -> OUTSET -> working

    The matrices fold into their neighbours (see ViewMatrices) so the hot loop stays at
    matrix, table, matrix.

    PROVENANCE. The inset matrix and the log2 window are AgX's published constants. THE
    SIGMOID IS OURS -- a two-sided power curve pinned through the mid-grey pivot, written
    here rather than ported, so nothing in this file carries a third-party licence. That
    makes this AgX's structure and behaviour rather than a bit-exact reproduction of any
    particular AgX build; it will not match a reference render pixel for pixel, and it is
    not meant to.
*/
constexpr float kAgxMinEv = -12.47393f;      // published AgX log2 window
constexpr float kAgxMaxEv =   4.026069f;
constexpr float kAgxEvRange = kAgxMaxEv - kAgxMinEv;      // 16.5 stops

/* AgX inset: sRGB/Rec.709 primaries -> the compressed space the curve runs in. Rows sum
   to 1, so white maps to white and the transform cannot tint a neutral. */
constexpr float kAgxInset[9] = {
    0.842479062253094f, 0.078433599999999f, 0.079223745147764f,
    0.042328242261012f, 0.878468636469772f, 0.079166127460543f,
    0.042375654905705f, 0.078433600000000f, 0.879142973793104f
};

/*
    OUR SIGMOID. Two power segments meeting at the mid-grey pivot, which is what pins the
    thing that matters perceptually: 18% scene grey must come out as 18% display grey, or
    every exposure the user has dialled changes meaning.

    In the normalised log window, 0.18 linear sits at
        x = (log2(0.18) - kAgxMinEv) / kAgxEvRange = 10.0 / 16.5 = 0.60606
    and it must map to display-encoded 0.18^(1/2.2) = 0.4626, which the curve then raises
    to display-LINEAR by ^2.2 on the way out (this stage owes the caller linear light --
    the transfer function is applied later, by Transfer()).

    Both segments pass exactly through (0,0), (pivot), (1,1) and share the same slope at
    the pivot, so the curve is C1 and MONOTONIC BY CONSTRUCTION -- no overshoot, which in
    a tone curve would be a locally inverted tone. kAgxSlope > 1.364 is what makes it an S
    rather than a bulge; 2.4 is a contrast close to AgX's own.
*/
constexpr float kAgxPivotX = 0.60606061f;    // where 0.18 linear lands in the log window
constexpr float kAgxPivotY = 0.45865637f;    // 0.18^(1/2.2), i.e. mid grey out
constexpr float kAgxSlope  = 2.4f;

/*
    The inset with its ROWS NORMALISED TO SUM TO 1. The published constants are rounded
    and their rows sum to 1 +/- 1.4e-4, which is a 0.014% tint on every neutral -- small,
    but it is exactly the error that has no upper bound once other stages compound it,
    and neutrals staying neutral is the one property this matrix must not break. Same
    discipline as Calibrate::buildMatrix, which normalises for the same reason.
*/
const float *AgxInsetNormalised()
{
    static const std::array<float, 9> m = []{
        std::array<float, 9> t{};
        for (int i = 0; i < 3; ++i) {
            const float sum = kAgxInset[i*3] + kAgxInset[i*3+1] + kAgxInset[i*3+2];
            const float k = (std::fabs(sum) > 1e-9f) ? 1.0f / sum : 1.0f;
            for (int j = 0; j < 3; ++j) t[i*3+j] = kAgxInset[i*3+j] * k;
        }
        return t;
    }();
    return m.data();
}

inline float AgxSigmoid(float x)
{
    if (x <= 0.0f) return 0.0f;
    if (x >= 1.0f) return 1.0f;
    if (x < kAgxPivotX) {
        const float a = kAgxSlope * kAgxPivotX / kAgxPivotY;
        return kAgxPivotY * std::pow(x / kAgxPivotX, a);
    }
    const float b = kAgxSlope * (1.0f - kAgxPivotX) / (1.0f - kAgxPivotY);
    return 1.0f - (1.0f - kAgxPivotY) * std::pow((1.0f - x) / (1.0f - kAgxPivotX), b);
}

/* Scene-linear (already in the inset space) -> display-linear 0..1. */
inline float AgxCurve(float v)
{
    if (!(v > 0.0f)) return 0.0f;            // negated: catches NaN as well as <= 0
    const float x = (std::log2(v) - kAgxMinEv) / kAgxEvRange;
    const float s = AgxSigmoid(x < 0.0f ? 0.0f : (x > 1.0f ? 1.0f : x));
    return std::pow(s, 2.2f);                // display-encoded -> display-linear
}

/*
    The view transform's per-channel curve: scene-linear in, display-linear 0..1 out.

    PER-CHANNEL IS THE POINT. Every stage of the output chain is either a 3x3 or a
    function of one channel, which is what lets the whole thing collapse into matrices
    plus 1-D tables (see the LUT note below) instead of needing a 3-D LUT and its
    interpolation error.
*/
inline float ViewCurve(OutputTransform::ViewTransform vt, float v)
{
    switch (vt) {
    /* FilmicHue applies this same curve, hue-preservingly, on the camera path; per
       channel is the right stand-in here, where only a tone's POSITION is asked. */
    case OutputTransform::ViewTransform::Filmic:
    case OutputTransform::ViewTransform::FilmicHue: return FilmicTone(v);
    case OutputTransform::ViewTransform::AgX:    return AgxCurve(v);
    /* The camera curves are image-specific (maker, profile) and applied hue-preservingly
       by the camera path in ToImage, never through here. This per-channel stand-in --
       the GENERIC camera curve -- serves only DisplayPosition, which places the tone
       region handles and has no image to ask; the maker curves sit within a few levels
       of it. */
    case OutputTransform::ViewTransform::CameraContrast:
    case OutputTransform::ViewTransform::ProfileCurve:
        return CameraCurve::Generic().eval(v);
    case OutputTransform::ViewTransform::None:   break;
    }
    return v;
}

/* Does this transform compress everything to <= 1.0? When it does, HighlightRolloff
   provably cannot fire downstream, which is what lets the fused fast path skip its
   per-pixel over-range test. Filmic Clamp01s its own output; None does not. */
inline bool ViewClampsToWhite(OutputTransform::ViewTransform vt)
{
    return vt == OutputTransform::ViewTransform::Filmic
        || vt == OutputTransform::ViewTransform::FilmicHue
        || vt == OutputTransform::ViewTransform::AgX
        || vt == OutputTransform::ViewTransform::CameraContrast
        || vt == OutputTransform::ViewTransform::ProfileCurve;
}

/*
    The transform actually applied. Four rules, one place:

      display-referred input   forced to None: the camera baked its own curve in before
                               Winnow saw it, and a second would tone-map twice.
      decoder tone-mapped      forced to None for the same reason: the Apple engine kept
                               Apple's own rendering of an iPhone ProRAW
                               (WorkingImage::decoderToneMapped).
      Auto                     the image's default: Profile curve (or None) when the file's
                               gain table map has already tone-mapped it, Profile curve
                               for a Camera Match profile, else Filmic.
      Profile curve, no curve  the selected profile carries no ProfileToneCurve (Adobe
                               Standard, a Camera Base, Winnow's own matrix), so there is
                               nothing to apply; it renders as Standard roll-off, the
                               default, rather than as unmapped scene-linear data.

    A profile's curve is no longer applied upstream, so it can never stack with a view
    transform: it IS one of the view transforms now (ProfileCurve).
*/
inline OutputTransform::ViewTransform EffectiveView(OutputTransform::ViewTransform vt,
                                                    const WorkingImage &img)
{
    if (!img.sceneReferred) return OutputTransform::ViewTransform::None;
    if (img.decoderToneMapped) return OutputTransform::ViewTransform::None;
    const bool hasCurve = img.look && img.look->hasProfileCurve();
    if (vt == OutputTransform::ViewTransform::Auto) {
        /* A gain table map has already fitted the range (BaselineExposure lifts, the map
           pulls back); Standard roll-off on top lifts it again -- measured on an iPhone
           17 Pro DNG, median 0.80 vs the file's own preview 0.53. The DNG chain finishes
           with the profile's curve, or with nothing when the profile has none. */
        if (img.cam.gainMap)
            return hasCurve ? OutputTransform::ViewTransform::ProfileCurve
                            : OutputTransform::ViewTransform::None;
        /* A Camera Match profile carries the camera's tone in its curve:
           OutputLook::autoProfileCurve. */
        if (hasCurve && img.look->autoProfileCurve)
            return OutputTransform::ViewTransform::ProfileCurve;
        return OutputTransform::ViewTransform::Filmic;
    }
    if (vt == OutputTransform::ViewTransform::ProfileCurve && !hasCurve)
        return OutputTransform::ViewTransform::Filmic;
    return vt;
}


/* The camera curves: applied hue-preservingly (CameraCurve::ApplyRGBTone) per pixel, so
   they leave the 1-D table paths and take the camera path in ToImage / ToImage16. */
inline bool IsCameraCurve(OutputTransform::ViewTransform vt)
{
    return vt == OutputTransform::ViewTransform::CameraContrast
        || vt == OutputTransform::ViewTransform::ProfileCurve
        || vt == OutputTransform::ViewTransform::FilmicHue;
}

/*
    THE VIEW TRANSFORM'S OWN COLOR SPACE.

    A per-channel curve is not the whole story for the interesting transforms. AgX and
    its relatives are: pull the primaries toward the achromatic axis (an INSET matrix),
    apply the curve in that compressed space -- which is what makes highlights desaturate
    toward white smoothly instead of channels clipping one at a time and marching the hue
    round -- then restore some purity with an OUTSET matrix.

    So the general shape of the output stage is MATRIX -> 1-D CURVE -> MATRIX, and this
    struct carries the two matrices. None and Filmic are per-channel and set both to
    identity, which collapses the chain back to a single curve at no cost.

    The OUTSET FOLDS FORWARD. Nothing per-channel sits between it and the output-primaries
    matrix, so the two multiply into one 3x3 built once per render (see ToImage). That is
    what keeps the hot loop at "matrix, table, matrix, table" no matter how many
    conceptual stages the transform has.
*/
/* dst = a . b, both row-major 3x3 -- the fold that keeps a matrix run at one matrix. */
inline void Mul3x3(const float a[9], const float b[9], float dst[9])
{
    for (int i = 0; i < 3; ++i)
        for (int j = 0; j < 3; ++j) {
            float s = 0.0f;
            for (int k = 0; k < 3; ++k) s += a[i * 3 + k] * b[k * 3 + j];
            dst[i * 3 + j] = s;
        }
}

struct ViewMatrices {
    float pre[9]  = {1,0,0, 0,1,0, 0,0,1};
    float post[9] = {1,0,0, 0,1,0, 0,0,1};
    bool  preIdentity  = true;
    bool  postIdentity = true;
};

ViewMatrices ViewMatricesFor(OutputTransform::ViewTransform vt,
                             ColorSpaceMath::ColorSpace working)
{
    switch (vt) {
    /* Per-channel (or, for the camera curves, applied without a space of their own):
       no matrices. */
    case OutputTransform::ViewTransform::None:
    case OutputTransform::ViewTransform::Filmic:
    case OutputTransform::ViewTransform::CameraContrast:
    case OutputTransform::ViewTransform::ProfileCurve:
    case OutputTransform::ViewTransform::FilmicHue:
        break;

    case OutputTransform::ViewTransform::AgX: {
        /* AgX's inset is defined against sRGB/Rec.709 primaries, so compose the
           working->sRGB hop into it rather than assuming the working space IS sRGB. That
           is what lets the working space widen without silently mis-insetting. */
        float toSrgb[3][3], fromSrgb[3][3];
        ColorSpaceMath::matrixF(working, ColorSpaceMath::ColorSpace::LinearSRGB, toSrgb);
        ColorSpaceMath::matrixF(ColorSpaceMath::ColorSpace::LinearSRGB, working, fromSrgb);
        float toSrgb9[9], fromSrgb9[9];
        for (int i = 0; i < 3; ++i)
            for (int j = 0; j < 3; ++j) {
                toSrgb9[i * 3 + j]   = toSrgb[i][j];
                fromSrgb9[i * 3 + j] = fromSrgb[i][j];
            }

        const float *inset = AgxInsetNormalised();
        ViewMatrices vm;
        Mul3x3(inset, toSrgb9, vm.pre);
        vm.preIdentity = false;

        /* The outset is the inset's inverse: the curve runs in the compressed space and
           the result is brought back out of it. Inverted numerically so the two can never
           drift apart the way two hand-tabulated matrices would. */
        double in[3][3], inv[3][3];
        for (int i = 0; i < 3; ++i)
            for (int j = 0; j < 3; ++j) in[i][j] = inset[i * 3 + j];
        float outset9[9] = {1,0,0, 0,1,0, 0,0,1};
        if (ColorSpaceMath::invert3x3(in, inv))
            for (int i = 0; i < 3; ++i)
                for (int j = 0; j < 3; ++j)
                    outset9[i * 3 + j] = static_cast<float>(inv[i][j]);
        Mul3x3(fromSrgb9, outset9, vm.post);
        vm.postIdentity = false;
        return vm;
    }
    }
    return ViewMatrices{};
}


/*
    Highlight rolloff: applied to every render in LINEAR, in the OUTPUT primaries (after
    the matrix, before the transfer) -- that is the space the clip actually happens in.

    Without it the only thing standing between an over-range value and the file is the
    transfer function's Clamp01 -- a hard per-channel clip. That is what makes a
    brightened radial mask look wrong: the core of the mask clips flat, so the smooth
    smootherstep falloff is invisible there and re-appears with a derivative kink at the
    radius where the channel drops back under 1.0 (a Mach-band ring), and because the
    channels clip one at a time the hue swings on the way out.

    Instead the energy the peak channel loses to the clip is bled into the other two, so
    an over-range color desaturates toward white the way Lightroom's does: pushing a
    saturated green past white lifts red and blue instead of pinning green at 255 and
    freezing the pixel. Measured on the green test frame that puts the mask core at
    ~(154,255,151) against Lightroom's ~(172,255,164), and it removes the flat plateau --
    brightness keeps rising smoothly through the region where green alone is clipped.

    Everything at or below white is left BIT-EXACT: nothing but the over-range part of a
    render can change, so an unedited image (and every export of one) is untouched. That
    rules out a compressive shoulder here -- any curve with a soft knee below 1.0 would
    have to darken existing whites to make room.
*/
inline void HighlightRolloff(float &r, float &g, float &b)
{
    const float mx = qMax(r, qMax(g, b));
    if (mx <= 1.0f) return;                     // in range: the common case, untouched
    const float bleed = mx - 1.0f;              // the part that would have been clipped
    r = qMin(1.0f, r + bleed);
    g = qMin(1.0f, g + bleed);
    b = qMin(1.0f, b + bleed);
}

/*
    GamutClip: the output step for iPhone ProRAW's embedded curve (CameraPath::perChannel)
    in place of HighlightRolloff. That curve is applied per channel and tops out below
    white, so nothing reaching here is OVER-EXPOSED -- a channel over 1.0 means a color
    more saturated than the output gamut, and the bleed then lifts the other two channels
    toward white as if it were light. On IMG_1106 (2026-11-09, candle-lit pumpkins) that
    drew a pink-white halo round every cut-out: 4.8% of pixels went over 1.0 in sRGB and
    99.6% of those had a NEGATIVE channel, the mark of out-of-gamut, not of brightness.
    Pumpkin hue / luma against Apple's render (11.4 deg / 0.339):
        bleed (HighlightRolloff)          7.0 / 0.377   face |error| 0.063  the halo
        per-channel clip                  8.0 / 0.322                0.016
        this: luma-held desaturate, clip 11.9 / 0.350                0.023
    So: pull the color toward the grey of its own luminance (output primaries) just far
    enough to lift the negative channel to 0, then clip. Hue and brightness hold; only
    the part of the saturation the output cannot show is given up, as Apple's renderer
    does. The bleed stays everywhere else: it was matched to Lightroom on Winnow's own
    curves.
*/
inline void GamutClip(const ColorSpaceMath::Luma &lw, float &r, float &g, float &b)
{
    const float mn = qMin(r, qMin(g, b));
    if (mn < 0.0f) {
        const float y = lw.r * r + lw.g * g + lw.b * b;
        if (y <= 0.0f) { r = g = b = 0.0f; return; }
        const float k = y / (y - mn);
        r = y + (r - y) * k;
        g = y + (g - y) * k;
        b = y + (b - y) * k;
    }
    r = qBound(0.0f, r, 1.0f);
    g = qBound(0.0f, g, 1.0f);
    b = qBound(0.0f, b, 1.0f);
}

/*
    DisplayGamutClip: the output step for a DISPLAY-REFERRED image (a JPEG / TIFF / HEIC,
    a raw's embedded preview, Apple's ProRAW rendering) in place of HighlightRolloff
    (2026-11-12). Its Exposure is a curve that tops out at white (develop.cpp,
    buildExposureCurve), so a channel over 1.0 after a push is mostly a color the output
    cannot show, not light, and the bleed lifted it toward white: a pink dress pushed
    +1.75 EV rendered G 194 where Lightroom's export reads 149.

    GamutClip's rule at BOTH ends: hold the luminance (output primaries) and pull the
    color toward the grey of it just far enough that no channel is under 0 or over 1.
    Luminance itself at or over 1 (Whites +, a white-balance push) can only be white,
    which is what the bleed gave there too; it gets there continuously, with no hue swing
    from channels clipping one at a time. Against the Lightroom exposure exports (Rec.2020
    RGBTone model, RMS levels whole frame / saturated pixels, EV +1 / +1.75 / +2 / +3 / +4):

        bleed (HighlightRolloff)        4.6/7.6  6.1/9.8  6.2/9.7  6.8/11.5  6.8/10.6
        per-channel clip (GamutClip)    2.4/2.8  3.6/3.8  3.7/3.9  2.9/3.3   3.3/3.1
        this                            2.3/2.4  3.5/3.4  3.7/3.6  3.3/4.3   4.0/4.8

    A tie with clipping, which Lightroom's export does; this one was chosen because it
    also treats brightness over range without the clip's hue swing. Scene-referred data
    keeps the bleed, ProRAW's embedded curve keeps GamutClip.
*/
inline void DisplayGamutClip(const ColorSpaceMath::Luma &lw, float &r, float &g, float &b)
{
    const float mn = qMin(r, qMin(g, b));
    const float mx = qMax(r, qMax(g, b));
    if (mn >= 0.0f && mx <= 1.0f) return;           // in gamut: the common case
    const float y = lw.r * r + lw.g * g + lw.b * b;
    if (y >= 1.0f) { r = g = b = 1.0f; return; }
    if (y <= 0.0f) { r = g = b = 0.0f; return; }
    float k = 1.0f;
    if (mn < 0.0f) k = qMin(k, y / (y - mn));
    if (mx > 1.0f) k = qMin(k, (1.0f - y) / (mx - y));
    r = qBound(0.0f, y + (r - y) * k, 1.0f);
    g = qBound(0.0f, y + (g - y) * k, 1.0f);
    b = qBound(0.0f, y + (b - y) * k, 1.0f);
}

/* Does this image take DisplayGamutClip? The test Develop and Auto tone use. */
inline bool ClipsGamut(const WorkingImage &img)
{
    return !img.sceneReferred || img.decoderToneMapped;
}

/*
    TRANSFER LUT (8-bit sRGB output only).

    For the sRGB path the per-channel chain collapses to a pure 1-D function of the
    channel value: the primaries matrix is identity (skipped), and the only cross-channel
    step, HighlightRolloff, cannot fire when the baseline tone curve ran -- BaselineTone
    Clamp01s its own output, so nothing reaches the rolloff above 1.0. That leaves
    SrgbGamma(BaselineTone(v)) (or SrgbGamma(v) for display-referred input), which a table
    plus linear interpolation evaluates ~4.8x faster than the pow it replaces. Measured:
    toImage was ~90% of an interactive Develop tick, 35 ms of 38 ms on a 5.9 MP proxy.

    NOT BIT-EXACT, deliberately and with the difference bounded: about 0.001% of inputs
    (1 in 90,000) land one level of 255 away from the pow, always by exactly 1, at values
    that fall on a rounding boundary. A denser table does not remove them -- the residue
    is float rounding, and an alternative formulation using exact per-level thresholds was
    measured with the same residue and only 2.9x -- so this is the faster of two equally
    approximate options, not a shortcut past an exact one. It is used for BOTH the preview
    and 8-bit export so the two always agree; ToImage16 keeps the exact maths, since 16-bit
    output is where precision is the point.

    kToneDomainMax is where FilmicTone saturates, and it is DERIVED FROM ITS CONSTANTS --
    they move together and the clamp below is only correct because of it. Solving f(u)=1
    for the refitted rational gives u=6.650, so with u = kBaselineExposure * v the curve
    reaches white at v = 6.650 / 2.869 = 2.318. Past the table's end the function is flat
    at white, so clamping to the last entry is exact THERE AND ONLY THERE. (It was 6.1 for
    the 2026-09-17 constants, whose curve reached white at v = 6.081.)

    SO A LIFT CHANGE MUST MOVE THIS TOO. It was 4.6, for the old lift of 1.6 (saturation
    at v=4.53); leaving it there while the lift dropped to 1.191 would have put the
    table's end at a value the curve has NOT yet carried to white, and every scene value
    between 4.6 and 6.08 -- real specular highlights, with the headroom a raw carries --
    would have clamped flat a stop and a half early. tst_outputtransform::
    filmicDomainCoversSaturation is the guard.
*/
constexpr int   kLutSize       = 16384;
constexpr float kToneDomainMax = 2.35f;     // covers FilmicTone's saturation at v=2.318

/*
    INDEXING. Most curves are sampled on a LINEAR axis (scale = index per unit value).
    AgX is not: it is a function of log2(v) over a 16.5-stop window, so a linear axis
    would spend almost the whole table on highlights and leave the shadows with about ONE
    entry -- 0.001 linear lands at index 1 of 16384. logIndexed switches the axis to the
    normalised log coordinate the curve is actually built on, which costs one log2 per
    channel (the same order as the pow the Develop tone LUT already does per channel) and
    buys uniform resolution across the whole window.
*/
struct TransferLut {
    float v[kLutSize + 1];                  // encoded 0..1, indexed per `logIndexed`
    float scale;                            // linear axis: value -> table index
    float domainMax;
    bool  logIndexed = false;
    float logMin = 0.0f;                    // log2 value at table index 0
    float logInvRange = 1.0f;               // 1 / (log2 span the table covers)
};

/* Where v falls in the table, as a float index in [0, kLutSize]. */
inline float LutIndex(const TransferLut &t, float v)
{
    if (!t.logIndexed) return v * t.scale;
    if (!(v > 0.0f)) return 0.0f;           // negated: catches NaN too
    const float u = (std::log2(v) - t.logMin) * t.logInvRange;
    return (u <= 0.0f ? 0.0f : (u >= 1.0f ? 1.0f : u)) * float(kLutSize);
}

/*
    The axis a transform's table is sampled on. AgX gets the log axis its curve is
    defined on; everything else a linear one. A transform that compresses to white only
    needs the domain up to where it saturates; one that does not is only ever asked for
    0..1 (anything above is handled by the rolloff, off this path).
*/
void SetLutAxis(TransferLut &t, OutputTransform::ViewTransform vt)
{
    if (vt == OutputTransform::ViewTransform::AgX) {
        t.logIndexed  = true;
        t.logMin      = kAgxMinEv;
        t.logInvRange = 1.0f / kAgxEvRange;
        t.domainMax   = std::exp2(kAgxMaxEv);
        t.scale       = float(kLutSize) / t.domainMax;   // unused on the log axis
        return;
    }
    t.logIndexed = false;
    t.domainMax  = ViewClampsToWhite(vt) ? kToneDomainMax : 1.0f;
    t.scale      = float(kLutSize) / t.domainMax;
}

/* The input value entry i of the table stands for -- the inverse of LutIndex. */
float LutSampleValue(const TransferLut &t, int i)
{
    const float f = float(i) / float(kLutSize);
    if (!t.logIndexed) return t.domainMax * f;
    return std::exp2(t.logMin + f / t.logInvRange);
}

/*
    Built once per (view transform, output space) combination and cached. Function-local
    statics were enough while there were exactly two tables; a selectable view transform
    makes the set open-ended, so this is a small keyed cache under a mutex. Building a
    table is ~16k evaluations -- trivial next to the megapixels it then serves, and it
    happens once per combination for the life of the process.

    The proxy worker, the settle worker and the export worker all reach this from
    different threads, hence the lock. Entries are never evicted (there is a handful) and
    never mutated after construction, so handing back a const reference is safe.
*/
const TransferLut &LutFor(OutputTransform::ViewTransform vt, float gammaInv)
{
    struct Key {
        OutputTransform::ViewTransform vt;
        float gammaInv;
        bool operator==(const Key &o) const { return vt == o.vt && gammaInv == o.gammaInv; }
    };
    static QMutex mutex;
    static std::vector<std::pair<Key, std::unique_ptr<TransferLut>>> cache;

    const Key key{vt, gammaInv};
    QMutexLocker lock(&mutex);
    for (const auto &e : cache)
        if (e.first == key) return *e.second;

    auto t = std::make_unique<TransferLut>();
    SetLutAxis(*t, vt);
    for (int i = 0; i <= kLutSize; ++i)
        t->v[i] = Transfer(ViewCurve(vt, LutSampleValue(*t, i)), gammaInv);
    const TransferLut &ref = *t;
    cache.emplace_back(key, std::move(t));
    return ref;
}

/*
    The VIEW-ONLY table: scene-linear in, display-linear out, WITHOUT the transfer
    function. Needed whenever the primaries matrix is not the identity, because the matrix
    sits between the view curve and the transfer and so the two cannot be fused.

    That case used to be export-only (P3 / Adobe RGB), which is why the original code
    simply fell back to exact maths there. It stops being rare the moment the working
    space is wider than the output space -- then EVERY sRGB render needs a matrix -- so
    the fallback needs to be a table too, not a pow. This plus the transfer table keeps
    the chain at two lookups and a matrix, with no transcendental in the hot loop.
*/
const TransferLut &ViewOnlyLut(OutputTransform::ViewTransform vt)
{
    static QMutex mutex;
    static std::vector<std::pair<OutputTransform::ViewTransform,
                                 std::unique_ptr<TransferLut>>> cache;
    QMutexLocker lock(&mutex);
    for (const auto &e : cache)
        if (e.first == vt) return *e.second;

    auto t = std::make_unique<TransferLut>();
    SetLutAxis(*t, vt);
    for (int i = 0; i <= kLutSize; ++i)
        t->v[i] = ViewCurve(vt, LutSampleValue(*t, i));
    const TransferLut &ref = *t;
    cache.emplace_back(vt, std::move(t));
    return ref;
}

/* Interpolated lookup returning the table's float value (not quantised). */
inline float LutValue(const TransferLut &t, float v)
{
    const float fi = LutIndex(t, v);
    if (!(fi > 0.0f)) return t.v[0];        // negated: catches NaN too
    if (fi >= float(kLutSize)) return t.v[kLutSize];
    const int i = static_cast<int>(fi);
    const float fr = fi - float(i);
    return t.v[i] + (t.v[i + 1] - t.v[i]) * fr;
}

inline uchar LutSample(const TransferLut &t, float v)
{
    const float fi = LutIndex(t, v);
    /* Negated compare so a NaN takes this branch too: (int)NaN is undefined behaviour,
       and a stray NaN pixel must not be able to index off the table. */
    if (!(fi > 0.0f)) return 0;
    if (fi >= float(kLutSize)) return static_cast<uchar>(std::lround(t.v[kLutSize] * 255.0f));
    const int i = static_cast<int>(fi);
    const float fr = fi - float(i);
    return static_cast<uchar>(std::lround((t.v[i] + (t.v[i + 1] - t.v[i]) * fr) * 255.0f));
}

/*
    THE CAMERA PATH: a profile's look and/or a camera tone curve, per pixel.

    Taken whenever the profile carries a LookTable (a 3-D table, not a 1-D curve), or the
    tone mapping is a camera curve (applied hue-preservingly, across channels) -- either
    way the per-channel table paths below cannot represent it. Everything else keeps
    those paths untouched, so Standard roll-off, Soft roll-off and None render exactly as
    they did for any image whose profile has no look.

    The order is the DNG SDK's (dng_render.cpp): exposure offset -> LookTable -> tone
    curve. For Winnow's own tone mappings the offset is undone after the LookTable -- the
    look still reads at the exposure it was built for, but Standard roll-off was fitted
    without it. See Develop/outputlook.h.
*/
struct CameraPath {
    const OutputLook *look = nullptr;
    bool  lookTable = false;            // run the LookTable (in linear ProPhoto)
    float offset = 1.0f;                // 2^BaselineExposureOffset, before the table
    float unOffset = 1.0f;              // after it: 1/offset unless the profile curve
    const CameraCurve::Curve *curve = nullptr;   // non-null: RGBTone with this curve
    bool perChannel = false;            // ...or per channel (OutputLook::curvePerChannel)
};

/*
    Standard roll-off's curve as a CameraCurve::Curve, so FilmicHue can ride the camera
    path's hue-preserving ApplyRGBTone with no new per-pixel code. Tabulated on the same
    log2 window the camera curves use; FilmicTone has reached white (v = 2.32) well
    before the window's top, and below its bottom the curve is linear into black like
    theirs. Built once.
*/
const CameraCurve::Curve &FilmicCurve()
{
    static const CameraCurve::Curve c = [] {
        CameraCurve::Curve k;
        k.lut.resize(CameraCurve::kLutSize + 1);
        for (int i = 0; i <= CameraCurve::kLutSize; ++i) {
            const float l = CameraCurve::kLogMin + (CameraCurve::kLogMax - CameraCurve::kLogMin)
                                                       * float(i) / float(CameraCurve::kLutSize);
            k.lut[size_t(i)] = FilmicTone(std::exp2(l));
        }
        return k;
    }();
    return c;
}

CameraPath CameraPathFor(OutputTransform::ViewTransform vt, const WorkingImage &img)
{
    CameraPath cp;
    const OutputLook *look = img.look.get();
    const bool profileCurve = vt == OutputTransform::ViewTransform::ProfileCurve;
    if (look && img.sceneReferred) {
        cp.look = look;
        cp.lookTable = look->hasLookTable();
        cp.offset = look->exposureScale;
        cp.unOffset = profileCurve ? 1.0f : 1.0f / look->exposureScale;
    }
    if (profileCurve && look) {
        cp.curve = &look->profileCurve;
        cp.perChannel = look->curvePerChannel;
    }
    else if (vt == OutputTransform::ViewTransform::CameraContrast)
        cp.curve = &CameraCurve::ForCameraModel(img.cam.cameraModel);
    else if (vt == OutputTransform::ViewTransform::FilmicHue)
        cp.curve = &FilmicCurve();
    return cp;
}

/* Is there anything for the camera path to do? */
inline bool CameraPathActive(const CameraPath &cp)
{
    return cp.lookTable || cp.curve || cp.offset * cp.unOffset != 1.0f;
}

/* The profile's LookTable on a scene color, but for the `exempt` share (0..1) of it. The
   offset comes with it: what is exempt gets that alone. */
inline void ApplyLook(const CameraPath &cp, float exempt, float v[3])
{
    const OutputLook &l = *cp.look;
    const float plain[3] = {v[0], v[1], v[2]};
    float p0 = l.toTable[0][0]*v[0] + l.toTable[0][1]*v[1] + l.toTable[0][2]*v[2];
    float p1 = l.toTable[1][0]*v[0] + l.toTable[1][1]*v[1] + l.toTable[1][2]*v[2];
    float p2 = l.toTable[2][0]*v[0] + l.toTable[2][1]*v[1] + l.toTable[2][2]*v[2];
    p0 *= cp.offset; p1 *= cp.offset; p2 *= cp.offset;
    HueSatMap::Apply(l.lookTable, p0, p1, p2);
    p0 *= cp.unOffset; p1 *= cp.unOffset; p2 *= cp.unOffset;
    v[0] = l.fromTable[0][0]*p0 + l.fromTable[0][1]*p1 + l.fromTable[0][2]*p2;
    v[1] = l.fromTable[1][0]*p0 + l.fromTable[1][1]*p1 + l.fromTable[1][2]*p2;
    v[2] = l.fromTable[2][0]*p0 + l.fromTable[2][1]*p1 + l.fromTable[2][2]*p2;
    if (exempt > 0.0f) {
        const float k = cp.offset * cp.unOffset;
        for (int c = 0; c < 3; ++c) v[c] += (plain[c] * k - v[c]) * exempt;
    }
}

/*
    Look, then tone, for one pixel: scene-linear working RGB in, display-linear out (or,
    for None, still scene-linear -- HighlightRolloff handles what is over range).
    viewLut, when given, is the view-only table for a per-channel transform; null means
    evaluate the curve exactly (the 16-bit path).

    display (0..255) is the share of the pixel that does not take the LookTable, which is
    this camera's rendering of its own sensor's colors: a pasted picture has had its own
    (WorkingImage::display), and a copy of the photo has had this one (looked).
*/
inline void CameraLookAndTone(const CameraPath &cp, OutputTransform::ViewTransform vt,
                              const ViewMatrices &vm, const TransferLut *viewLut,
                              uchar display, float v[3])
{
    if (cp.lookTable && display < 255) ApplyLook(cp, float(display) / 255.0f, v);
    else {
        /* No table: the offset is a scalar and commutes, so it nets out to one multiply
           (and to nothing at all for Winnow's own curves). */
        const float k = cp.offset * cp.unOffset;
        if (k != 1.0f) { v[0] *= k; v[1] *= k; v[2] *= k; }
    }

    if (cp.curve) {
        if (cp.perChannel) {
            v[0] = cp.curve->eval(v[0]);
            v[1] = cp.curve->eval(v[1]);
            v[2] = cp.curve->eval(v[2]);
        }
        else CameraCurve::ApplyRGBTone(*cp.curve, v[0], v[1], v[2]);
        return;
    }
    if (!vm.preIdentity) ToPrimaries(vm.pre, v[0], v[1], v[2]);
    if (vt == OutputTransform::ViewTransform::None) return;
    for (int c = 0; c < 3; ++c)
        v[c] = viewLut ? LutValue(*viewLut, v[c]) : ViewCurve(vt, v[c]);
}

/*
    Run processRows(y0, y1) over the image's rows, parallelised over disjoint row chunks
    (QtConcurrent + the global pool) exactly as Develop::applyPointOps is. Rows are
    disjoint, so the threads write into the output buffer without contention. Shared by
    the 8-bit and 16-bit transforms -- only the per-pixel packing differs between them.
*/
template <typename RowFn>
void RunRows(int H, RowFn processRows)
{
    const int maxThreads = qMax(1, QThreadPool::globalInstance()->maxThreadCount());
    const int kMinRowsPerChunk = 64;
    if (maxThreads == 1 || H < kMinRowsPerChunk * 2) {
        processRows(0, H);
        return;
    }

    const int chunks = qMin(maxThreads, (H + kMinRowsPerChunk - 1) / kMinRowsPerChunk);
    const int rowsPerChunk = (H + chunks - 1) / chunks;
    QVector<QFuture<void>> futures;
    futures.reserve(chunks);
    for (int k = 0; k < chunks; ++k) {
        const int y0 = k * rowsPerChunk;
        const int y1 = qMin(H, y0 + rowsPerChunk);
        if (y0 >= y1) break;
        futures.append(QtConcurrent::run(QThreadPool::globalInstance(),
                                         [processRows, y0, y1]() { processRows(y0, y1); }));
    }
    for (QFuture<void> &f : futures) f.waitForFinished();
}

/*
    THE OKLAB GAMUT OP (Develop/gamutop.h): a SCENE's output finishes through it in place
    of HighlightRolloff and the per-channel clamp. Its input is the display-referred
    WORKING-space color (after the view curve) and its matrix the output-primaries one,
    so it runs only where enc.m is that matrix alone: not under AgX, whose outset is
    folded into enc.m and which keeps its own gamut compression. ProRAW's per-channel
    curve keeps GamutClip (the callers test cp.perChannel).

    NOT for a picture already rendered for a display (ClipsGamut: a JPEG / TIFF / HEIC,
    or a decoder-tone-mapped ProRAW). Its over-range output keeps DisplayGamutClip, which
    was fitted to Lightroom's export (2026-11-12, kEdited 5): the op, at thresholds of
    one, holds Oklab lightness where the clip holds luminance, so a pushed pink came out
    18% darker and a color over white did not reach white. That also keeps the fused 1-D
    table path for such a file.

    False: HighlightRolloff / DisplayGamutClip run.
*/
bool GamutOpFor(const WorkingImage &img, const Encoding &enc, const ViewMatrices &vm,
                GamutOp::Op &op)
{
    if (ClipsGamut(img) || !vm.preIdentity || !vm.postIdentity) return false;
    GamutOp::M3 m{};
    for (int i = 0; i < 3; ++i)
        for (int j = 0; j < 3; ++j)
            m.m[i][j] = enc.identity ? (i == j ? 1.0f : 0.0f) : enc.m[i * 3 + j];
    return op.Init(m, img.space, GamutOp::Params::Scene());
}

/* The op on a working-space color, into the output's linear primaries, clamped. */
inline void GamutOpApply(const GamutOp::Op &op, float v[3])
{
    const float c[3] = {v[0], v[1], v[2]};
    op.Apply(c, v);
}

/* The gamut step where the op runs, for a pixel whose `display` share (0..255,
   WorkingImage::display) was made for a display: that share takes the step a JPEG's does.
   v comes in as the op takes it and leaves in the output's linear primaries. */
inline void GamutStep(const GamutOp::Op &op, const Encoding &enc,
                      const ColorSpaceMath::Luma &lw, uchar display, float v[3])
{
    if (display == 0) { GamutOpApply(op, v); return; }
    float p[3] = {v[0], v[1], v[2]};
    if (!enc.identity) ToPrimaries(enc.m, p[0], p[1], p[2]);
    DisplayGamutClip(lw, p[0], p[1], p[2]);
    if (display < 255) GamutOpApply(op, v);
    const float k = float(display) / 255.0f;
    for (int c = 0; c < 3; ++c) v[c] = display < 255 ? v[c] + (p[c] - v[c]) * k : p[c];
}

/* The gamut step for Space::Layer. The op is the photo's to come, so a color Rec.2020 can
   hold is left as it is. One it cannot hold (blown out with no tone mapping, mostly) has
   to be brought in somehow: by the op, which is what the photo shows there, coming in over
   the first quarter past the edge so that no line is drawn where it starts. */
inline void LayerStep(const GamutOp::Op &op, const Encoding &enc,
                      const ColorSpaceMath::Luma &lw, float v[3])
{
    float p[3] = {v[0], v[1], v[2]};
    if (!enc.identity) ToPrimaries(enc.m, p[0], p[1], p[2]);
    const float past = qMax(qMax(p[0], qMax(p[1], p[2])) - 1.0f,
                            -qMin(p[0], qMin(p[1], p[2])));
    if (past > 0.0f) {
        const float t = qMin(1.0f, past * 4.0f);
        GamutOpApply(op, v);
        for (int c = 0; c < 3; ++c) p[c] += (v[c] - p[c]) * t;
        DisplayGamutClip(lw, p[0], p[1], p[2]);
    }
    for (int c = 0; c < 3; ++c) v[c] = p[c];
}

/* img's display and looked planes, null when there is none for its size. */
struct LayerPlanes {
    const uchar *made = nullptr, *looked = nullptr;
    explicit LayerPlanes(const WorkingImage &img)
    {
        const size_t n = size_t(img.width) * size_t(img.height);
        if (img.display && img.display->size() == n) made = img.display->data();
        if (img.looked && img.looked->size() == n) looked = img.looked->data();
    }
    /* The share made for a display: it takes no gamut op. */
    uchar shown(size_t i) const { return made ? made[i] : 0; }
    /* The share that takes no LookTable: that, and what was copied from the photo. */
    uchar noLook(size_t i) const
    {
        return uchar(std::min(255, int(shown(i)) + (looked ? looked[i] : 0)));
    }
};

/* The soft proof's gamut warning (ToImage's gamutAlarm): v is the display-referred
   working color after the view curve; enc.m (the outset folded in) takes it to the
   output's linear primaries, as every output step does. */
inline bool AlarmAt(const Encoding &enc, const ColorSpaceMath::Luma &lw, const float v[3])
{
    float q[3] = {v[0], v[1], v[2]};
    if (!enc.identity) ToPrimaries(enc.m, q[0], q[1], q[2]);
    return OutputTransform::OutOfGamut(q[0], q[1], q[2], lw.r, lw.g, lw.b);
}

} // namespace

QColorSpace OutputTransform::ColorSpaceOf(Space space)
{
    switch (space) {
    case Space::DisplayP3: return QColorSpace(QColorSpace::DisplayP3);
    case Space::AdobeRGB:  return QColorSpace(QColorSpace::AdobeRgb);
    case Space::Rec2020:
    case Space::Layer:
    case Space::LayerBeforeLook:
        return QColorSpace(QColorSpace::Primaries::Bt2020, QColorSpace::TransferFunction::SRgb);
    case Space::sRGB:      break;
    }
    return QColorSpace(QColorSpace::SRgb);
}

bool OutputTransform::OutOfGamut(float r, float g, float b, float lr, float lg, float lb)
{
/*
    The soft proof's gamut test, on a linear color in the output's primaries after the
    view transform. Out when a channel is below 0, or above 1 while the luminance is
    still below white (a bright color the space cannot hold, not over-exposure).

    The tolerances keep matrix rounding and the chroma noise of near-black raw shadows
    from lighting up: a negative channel has to clear a small absolute floor (about two
    sRGB levels at black) plus 1% of the luminance. UNTUNED, like focus peaking's
    thresholds: tune them against Lightroom's warning on the same frames.
*/
    constexpr float kTolAbs = 0.0015f;
    constexpr float kTolRel = 0.01f;
    constexpr float kTolHigh = 0.01f;
    const float y = lr * r + lg * g + lb * b;
    const float mn = qMin(r, qMin(g, b));
    if (mn < -(kTolAbs + kTolRel * qMax(0.0f, y))) return true;
    const float mx = qMax(r, qMax(g, b));
    return mx > 1.0f + kTolHigh && y < 1.0f;
}

bool OutputTransform::ToImage(const WorkingImage &img, QImage &out, Space space,
                              ViewTransform view, const Proof *proof)
{
    if (!img.isValid()) return false;

    const int W = img.width;
    const int H = img.height;
    const float scale = img.white > 0.0f ? 1.0f / img.white : 1.0f;

    out = QImage(W, H, QImage::Format_RGB888);
    if (out.isNull()) {
        // QImage returns null when it cannot allocate: out of memory, or too large
        G::issueDedup("Error", "Render output image could not be allocated (out of "
                      "memory?)", "OutputTransform::ToImage");
        return false;
    }

    const OutputTransform::ViewTransform vt = EffectiveView(view, img);
    const bool clampsToWhite = ViewClampsToWhite(vt);
    const bool clipGamut = ClipsGamut(img);
    const ColorSpaceMath::Luma lumaOut = ColorSpaceMath::lumaWeights(LinearOf(space));
    Encoding enc = EncodingFor(space, img.space);
    const float *rgb = img.rgb.data();
    uchar *bits = out.bits();
    const qsizetype bpl = out.bytesPerLine();

    /* Fold the view transform's OUTSET into the output-primaries matrix: nothing
       per-channel separates them, so they are one 3x3. For a per-channel transform
       (None, Filmic) the outset is the identity and enc is untouched. */
    const ViewMatrices vm = ViewMatricesFor(vt, img.space);
    if (!vm.postIdentity) {
        float folded[9];
        Mul3x3(enc.m, vm.post, folded);
        for (int i = 0; i < 9; ++i) enc.m[i] = folded[i];
        enc.identity = false;
    }
    GamutOp::Op gop;
    const bool useGop = GamutOpFor(img, enc, vm, gop);
    const LayerPlanes layers(img);              // what a layer's pixels do not take

    /* CAMERA path -- a profile look and/or a camera tone curve (see CameraPath). Tables
       throughout: the view-only table for a per-channel transform, the camera curve's own
       log-axis table, the transfer table. */
    const CameraPath cp = CameraPathFor(vt, img);
    const bool gamutAlarm = proof && proof->gamutAlarm;

    /* SOFT PROOF ROWS (Proof::rows, a printer proof): the same per-pixel chain as the
       camera and split paths below (and ToImage16), encoded at 16 bits into a row
       scratch, then the proof step writes the 8-bit row for the display. Tables, as the
       split path: the 16-bit quantisation sits far below the tables' error. */
    if (proof && proof->rows) {
        const OutputTransform::ProofStep *step = proof->rows.get();
        const bool camActive = CameraPathActive(cp);
        const TransferLut *camViewLut =
            (cp.curve || vt == OutputTransform::ViewTransform::None) ? nullptr
                                                                     : &ViewOnlyLut(vt);
        const bool applyView = vt != OutputTransform::ViewTransform::None;
        const TransferLut &viewLut = ViewOnlyLut(vt);
        const TransferLut &encLut = LutFor(OutputTransform::ViewTransform::None,
                                           enc.gammaInv);
        auto processRowsProof = [=, &viewLut, &encLut](int y0, int y1) {
            std::vector<quint16> row(static_cast<size_t>(W) * 3);
            for (int y = y0; y < y1; ++y) {
                uchar *line = bits + static_cast<qsizetype>(y) * bpl;
                const size_t base = static_cast<size_t>(y) * W * 3;
                for (int x = 0; x < W; ++x) {
                    const size_t o = base + static_cast<size_t>(x) * 3;
                    float v[3];
                    for (int c = 0; c < 3; ++c) v[c] = rgb[o + c] * scale;
                    const uchar shown = layers.shown(base / 3 + x);
                    if (camActive)
                        CameraLookAndTone(cp, vt, vm, camViewLut,
                                          layers.noLook(base / 3 + x), v);
                    else {
                        if (!vm.preIdentity) ToPrimaries(vm.pre, v[0], v[1], v[2]);
                        if (applyView)
                            for (int c = 0; c < 3; ++c) v[c] = LutValue(viewLut, v[c]);
                    }
                    if (useGop && !(camActive && cp.perChannel))
                        GamutStep(gop, enc, lumaOut, shown, v);
                    else {
                        if (!enc.identity) ToPrimaries(enc.m, v[0], v[1], v[2]);
                        if (camActive && cp.perChannel) GamutClip(lumaOut, v[0], v[1], v[2]);
                        else if (clipGamut) DisplayGamutClip(lumaOut, v[0], v[1], v[2]);
                        else HighlightRolloff(v[0], v[1], v[2]);
                    }
                    for (int c = 0; c < 3; ++c)
                        row[size_t(x) * 3 + c] = static_cast<quint16>(
                            std::lround(LutValue(encLut, v[c]) * 65535.0f));
                }
                step->Row(row.data(), line, W);
            }
        };
        RunRows(H, processRowsProof);
        return true;
    }
    if (CameraPathActive(cp)) {
        const TransferLut *viewLut =
            (cp.curve || vt == OutputTransform::ViewTransform::None) ? nullptr
                                                                     : &ViewOnlyLut(vt);
        const TransferLut &encLut = LutFor(OutputTransform::ViewTransform::None,
                                           enc.gammaInv);
        const ColorSpaceMath::Luma outLuma = ColorSpaceMath::lumaWeights(LinearOf(space));
        const bool displayClip = ClipsGamut(img);
        constexpr uchar kAlarm = OutputTransform::kGamutAlarmLevel;
        auto processRowsCam = [=, &encLut](int y0, int y1) {
            for (int y = y0; y < y1; ++y) {
                uchar *line = bits + static_cast<qsizetype>(y) * bpl;
                const size_t base = static_cast<size_t>(y) * W * 3;
                for (int x = 0; x < W; ++x) {
                    const size_t o = base + static_cast<size_t>(x) * 3;
                    float v[3];
                    for (int c = 0; c < 3; ++c) v[c] = rgb[o + c] * scale;
                    const uchar shown = layers.shown(base / 3 + x);
                    CameraLookAndTone(cp, vt, vm, viewLut, layers.noLook(base / 3 + x), v);
                    if (gamutAlarm && AlarmAt(enc, outLuma, v)) {
                        line[x * 3] = line[x * 3 + 1] = line[x * 3 + 2] = kAlarm;
                        continue;
                    }
                    if (useGop && !cp.perChannel)
                        GamutStep(gop, enc, outLuma, shown, v);
                    else {
                        if (!enc.identity) ToPrimaries(enc.m, v[0], v[1], v[2]);
                        if (cp.perChannel) GamutClip(outLuma, v[0], v[1], v[2]);
                        else if (displayClip) DisplayGamutClip(outLuma, v[0], v[1], v[2]);
                        else HighlightRolloff(v[0], v[1], v[2]);
                    }
                    for (int c = 0; c < 3; ++c)
                        line[x * 3 + c] = static_cast<uchar>(
                            std::lround(LutValue(encLut, v[c]) * 255.0f));
                }
            }
        };
        RunRows(H, processRowsCam);
        return true;
    }

    /* FUSED fast path -- taken when the primaries matrix is the identity, so the whole
       per-channel chain (view curve then transfer) is 1-D and one table replaces it. See
       the TRANSFER LUT note above for what it costs in accuracy and why it is not exact.

       When the view transform compresses to white the rolloff provably cannot fire, so
       every pixel takes the table. When it does not -- ViewTransform::None, i.e. any
       display-referred file -- a channel can exceed 1 and the rolloff is cross-channel,
       so those pixels fall back to the exact maths; one compare per pixel buys that, and
       in-range pixels (the overwhelming majority) still take the table. */
    /* vm.preIdentity is part of the condition: an inset matrix ahead of the curve breaks
       the 1-D chain just as surely as a primaries matrix behind it. (enc.identity has
       already absorbed the outset above.) */
    /* The gamut op is cross-channel below white (its rail's knee), so it never fuses.
       Nor does the gamut warning: it needs the color after the view curve. */
    if (enc.identity && vm.preIdentity && !useGop && !gamutAlarm) {
        const TransferLut &lut = LutFor(vt, enc.gammaInv);
        auto processRowsLut = [=, &lut](int y0, int y1) {
            for (int y = y0; y < y1; ++y) {
                uchar *line = bits + static_cast<qsizetype>(y) * bpl;
                const size_t base = static_cast<size_t>(y) * W * 3;
                for (int x = 0; x < W; ++x) {
                    const size_t o = base + static_cast<size_t>(x) * 3;
                    const float v0 = rgb[o + 0] * scale;
                    const float v1 = rgb[o + 1] * scale;
                    const float v2 = rgb[o + 2] * scale;
                    if (!clampsToWhite) {
                        const float mx = qMax(v0, qMax(v1, v2));
                        /* DisplayGamutClip also acts on a negative channel; the bleed
                           does not, and the table clamps one to 0 as before. */
                        const bool over = mx > 1.0f ||
                                          (clipGamut && qMin(v0, qMin(v1, v2)) < 0.0f);
                        if (over) {               // rolloff / clip applies: exact maths
                            float w[3] = {v0, v1, v2};
                            if (clipGamut) DisplayGamutClip(lumaOut, w[0], w[1], w[2]);
                            else HighlightRolloff(w[0], w[1], w[2]);
                            for (int c = 0; c < 3; ++c)
                                line[x * 3 + c] = static_cast<uchar>(
                                    std::lround(Transfer(w[c], enc.gammaInv) * 255.0f));
                            continue;
                        }
                    }
                    line[x * 3 + 0] = LutSample(lut, v0);
                    line[x * 3 + 1] = LutSample(lut, v1);
                    line[x * 3 + 2] = LutSample(lut, v2);
                }
            }
        };
        RunRows(H, processRowsLut);
        return true;
    }

    /*
        SPLIT path -- the primaries matrix is cross-channel and sits between the view
        curve and the transfer, so the two cannot fuse. Still no transcendental in the
        loop: the view curve is one table, the transfer another, with the matrix and the
        rolloff between them.

        This used to be export-only (P3 / Adobe RGB) and ran exact pow maths. It becomes
        the path EVERY render takes as soon as the working space is wider than the output
        space, which is why it is now table-driven rather than a fallback.
    */
    /* None is a genuine pass-through and must NOT go through a table: its domain stops at
       1.0, so tabulating it would clamp exactly the over-range values HighlightRolloff
       exists to handle, and the rolloff would never fire. */
    const bool applyView = (vt != OutputTransform::ViewTransform::None);
    const TransferLut &viewLut = ViewOnlyLut(vt);
    const TransferLut &encLut  = LutFor(OutputTransform::ViewTransform::None, enc.gammaInv);
    constexpr uchar kAlarm = OutputTransform::kGamutAlarmLevel;
    auto processRows = [=, &viewLut, &encLut](int y0, int y1) {
        for (int y = y0; y < y1; ++y) {
            uchar *line = bits + static_cast<qsizetype>(y) * bpl;
            const size_t base = static_cast<size_t>(y) * W * 3;
            for (int x = 0; x < W; ++x) {
                const size_t o = base + static_cast<size_t>(x) * 3;
                float v[3];
                for (int c = 0; c < 3; ++c) v[c] = rgb[o + c] * scale;
                /* INSET, then the curve, then the folded outset+primaries matrix. */
                if (!vm.preIdentity) ToPrimaries(vm.pre, v[0], v[1], v[2]);
                if (applyView)
                    for (int c = 0; c < 3; ++c) v[c] = LutValue(viewLut, v[c]);
                if (gamutAlarm && AlarmAt(enc, lumaOut, v)) {
                    line[x * 3] = line[x * 3 + 1] = line[x * 3 + 2] = kAlarm;
                    continue;
                }
                if (useGop)
                    GamutStep(gop, enc, lumaOut, layers.shown(base / 3 + x), v);
                else {
                    ToPrimaries(enc.m, v[0], v[1], v[2]);
                    if (clipGamut) DisplayGamutClip(lumaOut, v[0], v[1], v[2]);
                    else HighlightRolloff(v[0], v[1], v[2]);
                }
                for (int c = 0; c < 3; ++c)
                    line[x * 3 + c] = static_cast<uchar>(
                        std::lround(LutValue(encLut, v[c]) * 255.0f));
            }
        }
    };

    RunRows(H, processRows);
    return true;
}

bool OutputTransform::ToImage16(const WorkingImage &img, QImage &out, Space space,
                                ViewTransform view)
{
/*
    16-bit twin of ToImage, for the export path. Identical maths -- the same baseline tone
    curve, primaries and transfer -- quantised to 16 bits per channel into
    Format_RGBX64 (four quint16 per pixel: R, G, B, unused-opaque). The develop pipeline
    is float
    throughout, so this is the only stage that loses precision; at 16 bits the loss is
    below what any downstream edit can reveal.
*/
    if (!img.isValid()) return false;

    const int W = img.width;
    const int H = img.height;
    const float scale = img.white > 0.0f ? 1.0f / img.white : 1.0f;

    out = QImage(W, H, QImage::Format_RGBX64);
    if (out.isNull()) {
        G::issueDedup("Error", "Render output image (16-bit) could not be allocated (out "
                      "of memory?)", "OutputTransform::ToImage16");
        return false;
    }

    const OutputTransform::ViewTransform vt = EffectiveView(view, img);
    Encoding enc = EncodingFor(space, img.space);
    const float *rgb = img.rgb.data();
    uchar *bits = out.bits();
    const qsizetype bpl = out.bytesPerLine();

    /* Same outset fold as ToImage -- the two must stay one set of maths, which is what
       guarantees a 16-bit export matches the loupe. */
    const ViewMatrices vm = ViewMatricesFor(vt, img.space);
    if (!vm.postIdentity) {
        float folded[9];
        Mul3x3(enc.m, vm.post, folded);
        for (int i = 0; i < 9; ++i) enc.m[i] = folded[i];
        enc.identity = false;
    }

    /* The camera path (a profile look and/or a camera tone curve) shares this loop; only
       the look-and-tone step differs. */
    const bool beforeLook = space == Space::LayerBeforeLook;
    const bool forLayer = space == Space::Layer || beforeLook;
    CameraPath cp = CameraPathFor(vt, img);
    if (beforeLook) cp.lookTable = false;       // its offset stays, as Inverse has it
    const bool camActive = CameraPathActive(cp);
    const ColorSpaceMath::Luma outLuma = ColorSpaceMath::lumaWeights(LinearOf(space));
    const bool displayClip = ClipsGamut(img);
    GamutOp::Op gop;
    const bool useGop = GamutOpFor(img, enc, vm, gop);
    const LayerPlanes layers(img);              // what a layer's pixels do not take

    auto processRows = [=](int y0, int y1) {
        for (int y = y0; y < y1; ++y) {
            quint16 *line = reinterpret_cast<quint16*>(bits + static_cast<qsizetype>(y) * bpl);
            const size_t base = static_cast<size_t>(y) * W * 3;
            for (int x = 0; x < W; ++x) {
                const size_t o = base + static_cast<size_t>(x) * 3;
                float v[3];
                for (int c = 0; c < 3; ++c) v[c] = rgb[o + c] * scale;
                const uchar shown = layers.shown(base / 3 + x);
                if (camActive) {
                    CameraLookAndTone(cp, vt, vm, nullptr,              // exact maths
                                      layers.noLook(base / 3 + x), v);
                }
                else {
                    if (!vm.preIdentity) ToPrimaries(vm.pre, v[0], v[1], v[2]);
                    for (int c = 0; c < 3; ++c) v[c] = ViewCurve(vt, v[c]);
                }
                if (useGop && !(camActive && cp.perChannel)) {
                    if (forLayer) LayerStep(gop, enc, outLuma, v);
                    else          GamutStep(gop, enc, outLuma, shown, v);
                }
                else {
                    if (!enc.identity) ToPrimaries(enc.m, v[0], v[1], v[2]);
                    if (camActive && cp.perChannel) GamutClip(outLuma, v[0], v[1], v[2]);
                    else if (displayClip) DisplayGamutClip(outLuma, v[0], v[1], v[2]);
                    else HighlightRolloff(v[0], v[1], v[2]);
                }
                for (int c = 0; c < 3; ++c)
                    line[x * 4 + c] = static_cast<quint16>(
                        std::lround(Transfer(v[c], enc.gammaInv) * 65535.0f));
                line[x * 4 + 3] = 0xFFFF;   // RGBX64: the fourth channel is unused/opaque
            }
        }
    };

    RunRows(H, processRows);
    return true;
}

/* ---- The inverse (see the header) ---- */

namespace {

/*
    A tone curve backwards: the scene value it shows at display light e^2.2, for e over
    0..1. On the gamma axis because that is how the eye, and a layer's own encoding, space
    their tones; interpolated, it is within a hundredth of an 8-bit level.
*/
struct InverseCurve {
    static constexpr int kSize = 4096;
    std::vector<float> x;                   // kSize + 1
    /* Where Encode leaves the curve for its logarithm, and the slope it leaves at. */
    float kneeE = 0.0f, kneeV = 0.0f, rise = 0.0f;

    float At(float e) const
    {
        const float f = Clamp01(e) * float(kSize);
        const int i = qMin(int(f), kSize - 1);
        return x[size_t(i)] + (x[size_t(i) + 1] - x[size_t(i)]) * (f - float(i));
    }
};

template <class Curve>
InverseCurve Reversed(Curve curve, float top)
{
    InverseCurve t;
    t.x.resize(InverseCurve::kSize + 1);
    t.x[0] = 0.0f;
    constexpr double kBottom = -24.0;
    const double bottomV = std::exp2(kBottom), bottomY = curve(float(bottomV));
    double from = kBottom;                  // the curve rises, so the search only does too
    for (int i = 1; i <= InverseCurve::kSize; ++i) {
        const double y = std::pow(double(i) / InverseCurve::kSize, 2.2);
        if (y <= bottomY) { t.x[size_t(i)] = float(bottomV * y / bottomY); continue; }
        double lo = from, hi = std::log2(double(top));
        for (int k = 0; k < 30; ++k) {
            const double mid = 0.5 * (lo + hi);
            if (curve(float(std::exp2(mid))) < y) lo = mid; else hi = mid;
        }
        t.x[size_t(i)] = float(std::exp2(hi));
        from = lo;
    }
    const int k = int(0.985 * InverseCurve::kSize);
    t.kneeE = float(k) / InverseCurve::kSize;
    t.kneeV = t.x[size_t(k)];
    const float dv = t.x[size_t(k) + 8] - t.x[size_t(k) - 8];
    t.rise = dv > 1e-9f ? 16.0f / InverseCurve::kSize / dv * t.kneeV : 1.0f;
    return t;
}

/* The reversed curve of a tone mapping, made once: a render asks for the same one every
   time. Keyed on the camera curves' own table, since a profile's is loaded per image. */
std::shared_ptr<const InverseCurve> ReversedFor(OutputTransform::ViewTransform vt,
                                                const CameraCurve::Curve *curve)
{
    struct Entry { quint64 key; std::shared_ptr<const InverseCurve> t; };
    static QMutex mutex;
    static std::vector<Entry> cache;
    const quint64 key = curve
        ? quint64(qHashBits(curve->lut.data(), curve->lut.size() * sizeof(float), 1)) | 1u
        : quint64(vt) << 1;
    QMutexLocker lock(&mutex);
    for (const Entry &e : cache) if (e.key == key) return e.t;
    std::shared_ptr<const InverseCurve> t;
    if (curve)
        t = std::make_shared<const InverseCurve>(Reversed(
            [curve](float v) { return curve->eval(v); }, std::exp2(CameraCurve::kLogMax)));
    else
        t = std::make_shared<const InverseCurve>(Reversed(
            [vt](float v) { return ViewCurve(vt, v); },
            vt == OutputTransform::ViewTransform::AgX ? std::exp2(kAgxMaxEv)
                                                      : kToneDomainMax));
    if (cache.size() >= 16) cache.erase(cache.begin());
    cache.push_back({key, t});
    return t;
}

bool Inverted(const float m[9], float out[9])
{
    double a[3][3], b[3][3];
    for (int i = 0; i < 9; ++i) a[i / 3][i % 3] = m[i];
    if (!ColorSpaceMath::invert3x3(a, b)) return false;
    for (int i = 0; i < 9; ++i) out[i] = float(b[i / 3][i % 3]);
    return true;
}

} // namespace

struct OutputTransform::Inverse::Impl {
    float white = 1.0f;
    std::shared_ptr<const OutputLook> look;         // cp points into it
    CameraPath cp;
    std::shared_ptr<const InverseCurve> curve;      // null = no tone mapping
    bool rgbTone = false;                           // the curve holds hue (ApplyRGBTone)
    bool matrices = false;                          // AgX's outset and inset, reversed
    float unPost[9], unPre[9];
};

OutputTransform::Inverse::Inverse(const WorkingImage &img, ViewTransform view)
{
    const ViewTransform vt = EffectiveView(view, img);
    auto p = std::make_shared<Impl>();
    p->white = img.white > 0.0f ? img.white : 1.0f;
    p->look = img.look;
    p->cp = CameraPathFor(vt, img);
    if (p->cp.curve) {
        p->curve = ReversedFor(vt, p->cp.curve);
        p->rgbTone = !p->cp.perChannel;
    }
    else if (vt != ViewTransform::None) {
        p->curve = ReversedFor(vt, nullptr);
        const ViewMatrices vm = ViewMatricesFor(vt, img.space);
        p->matrices = !vm.preIdentity && !vm.postIdentity &&
                      Inverted(vm.post, p->unPost) && Inverted(vm.pre, p->unPre);
    }
    if (!CameraPathActive(p->cp) && !p->curve && p->white == 1.0f) return;     // identity
    d = std::move(p);
}

void OutputTransform::Inverse::ToScene(float v[3]) const
{
/*
    CameraLookAndTone, backwards, but for the LookTable, which these pixels do not take.
    Keep the two in step.
*/
    if (!d) return;
    const Impl &p = *d;
    if (p.curve) {
        auto back = [&p](float y) { return p.curve->At(std::pow(Clamp01(y), 1.0f / 2.2f)); };
        if (p.matrices) ToPrimaries(p.unPost, v[0], v[1], v[2]);
        if (p.rgbTone) {
            /* The largest and smallest channels went through the curve and the middle one
               kept its place between them, so it does on the way back. */
            float *hi = &v[0], *mid = &v[1], *lo = &v[2];
            if (*hi < *mid) std::swap(hi, mid);
            if (*mid < *lo) std::swap(mid, lo);
            if (*hi < *mid) std::swap(hi, mid);
            const float share = *hi > *lo ? (*mid - *lo) / (*hi - *lo) : 1.0f;
            const float h = back(*hi), l = back(*lo);
            *hi = h; *lo = l; *mid = l + (h - l) * share;
        }
        else for (int c = 0; c < 3; ++c) v[c] = back(v[c]);
        if (p.matrices) ToPrimaries(p.unPre, v[0], v[1], v[2]);
    }
    const float k = p.white / (p.cp.offset * p.cp.unOffset);
    if (k != 1.0f) for (int c = 0; c < 3; ++c) v[c] *= k;
}

bool OutputTransform::Inverse::hasLook() const
{
    return d && d->cp.lookTable;
}

void OutputTransform::Inverse::Look(float v[3], float exempt) const
{
    if (!hasLook() || exempt >= 1.0f) return;
    const float unWhite = 1.0f / d->white, k = d->white / (d->cp.offset * d->cp.unOffset);
    for (int c = 0; c < 3; ++c) v[c] *= unWhite;
    ApplyLook(d->cp, exempt, v);
    for (int c = 0; c < 3; ++c) v[c] *= k;
}

float OutputTransform::Inverse::Encode(float v) const
{
    if (v < 0.0f) return -Encode(-v);
    if (!d || !d->curve) return std::pow(d ? v / d->white : v, 1.0f / 2.2f);
    v /= d->white;
    const InverseCurve &c = *d->curve;
    if (v >= c.kneeV) return c.kneeE + c.rise * std::log(v / c.kneeV);
    /* The table read the other way: it rises, so the entry is found by halving. */
    int lo = 0, hi = InverseCurve::kSize;
    while (hi - lo > 1) {
        const int mid = (lo + hi) / 2;
        if (c.x[size_t(mid)] <= v) lo = mid; else hi = mid;
    }
    const float w = c.x[size_t(hi)] - c.x[size_t(lo)];
    return (float(lo) + (w > 0.0f ? (v - c.x[size_t(lo)]) / w : 0.0f)) / InverseCurve::kSize;
}

float OutputTransform::Inverse::Decode(float e) const
{
    if (e < 0.0f) return -Decode(-e);
    if (!d || !d->curve) return std::pow(e, 2.2f) * (d ? d->white : 1.0f);
    const InverseCurve &c = *d->curve;
    return d->white * (e >= c.kneeE ? c.kneeV * std::exp((e - c.kneeE) / c.rise) : c.At(e));
}

/*
    See the header. Perceptual (gamma 2.2) -> scene-linear -> view transform -> transfer
    function, which is exactly the chain ToImage runs, so the answer is the axis the
    histogram is actually drawn on rather than an approximation of it.
*/
float OutputTransform::DisplayPosition(float perceptual, ViewTransform view)
{
    if (perceptual <= 0.0f) return 0.0f;
    const float lin = std::pow(perceptual, 2.2f);       // Develop's kGamma
    float v = ViewCurve(view, lin);
    if (v < 0.0f) v = 0.0f;
    if (v > 1.0f) v = 1.0f;
    /* sRGB's transfer: the histogram is drawn on an sRGB-encoded image, and the
       output primaries do not change where a TONE lands, only its color. */
    return Transfer(v, 0.0f);
}

float OutputTransform::StandardRollOff(float v)
{
    return FilmicTone(v);
}

/* See the header. 40 bisection steps takes the bracket below one part in 10^12 of the
   domain, far under the 8-bit quantisation the result is eventually rounded into, and it
   is a fixed cost so the LUT build has no data-dependent timing. */
float OutputTransform::PerceptualFromDisplay(float display, ViewTransform view,
                                             float maxPerceptual)
{
    if (display <= 0.0f) return 0.0f;
    float lo = 0.0f, hi = maxPerceptual > 0.0f ? maxPerceptual : 1.0f;
    if (DisplayPosition(hi, view) <= display) return hi;
    for (int i = 0; i < 40; ++i) {
        const float mid = 0.5f * (lo + hi);
        if (DisplayPosition(mid, view) < display) lo = mid; else hi = mid;
    }
    return 0.5f * (lo + hi);
}

OutputTransform::ViewTransform OutputTransform::Resolve(ViewTransform vt,
                                                        const WorkingImage &img)
{
    return EffectiveView(vt, img);
}
