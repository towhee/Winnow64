#ifndef WHITEBALANCE_H
#define WHITEBALANCE_H

#include <QString>
#include "Develop/workingimage.h"

namespace Dcp { struct Profile; }

/*
    Absolute white balance: a correlated color temperature in Kelvin plus a
    green/magenta tint, resolved against the source's own color characterisation
    (WorkingImage::cam) rather than applied as a blind per-channel nudge.

    THE MODEL

    A white balance answers one question: "what illuminant was the scene lit by?"
    Given that illuminant we can say what a NEUTRAL surface under it looks like once
    it has been through the decode pipeline, and the correction is whatever gains
    make that color grey again.

    For a target (kelvin, tint) the forward chain is:

        (K, tint) -> xy chromaticity on the PLANCKIAN locus, tint displacing it
                     perpendicular to that locus  (locusXY -- Adobe's DNG
                     dng_temperature mapping, so the numbers match Lightroom's)
                  -> XYZ
                  -> camera RGB              (cam.xyzToCam)
                  -> the as-shot WB the decode already baked in  (cam.asShotMul)
                  -> linear sRGB             (cam.camToWorking)
                  = s, the rendered color of that illuminant's neutral

    gains() then returns (s.g/s.r, 1, s.g/s.b): the per-channel scene-linear gains
    that make s neutral. Green is pinned to 1 so exposure does not drift with
    temperature. Develop folds these into its fused per-channel multiply, so an
    absolute white balance costs exactly what the old relative one did.

    THE INVERSE

    solve() goes the other way: given a color in linear sRGB, find the (K, tint)
    whose illuminant renders to that chromaticity. Two nested bisections -- K on the
    red/blue ratio (monotonic: hotter is bluer), then tint on the green residual --
    repeated a few times since the two axes are weakly coupled. This ONE function
    serves three callers:

        as-shot estimate  solve(cam, {1,1,1})   -- the as-shot render is neutral by
                                                   construction, so the illuminant
                                                   that renders neutral IS the
                                                   shooting illuminant
        the dropper       solve(cam, sampled)   -- "make THIS pixel neutral"
        Auto              solve(cam, estimate)  -- on a robust scene average

    Presets need no solve at all: they name a Kelvin directly.

    RELATIVE TO AS-SHOT

    EditParams::temp == 0 means "as shot", not 0 K -- so a freshly opened image is
    identity and never marks itself edited. relativeGains() divides by the gains at
    (cam.asShotK, cam.asShotTint), which guarantees EXACT identity at as-shot even
    though asShotK came from a bisection fit and carries a little residual error.
*/
namespace WhiteBalance {

/* Slider / storage limits, matching Lightroom's. */
constexpr float kMinKelvin = 2000.0f;
constexpr float kMaxKelvin = 50000.0f;
constexpr float kMinTint   = -150.0f;
constexpr float kMaxTint   = 150.0f;

/* The named white balances offered in the Basic panel's WB dropdown. AsShot leaves
   the image at its decoded balance; Auto is solved from image content; Custom is
   whatever the user dialled or dropped. The rest are fixed illuminants. */
enum class Preset {
    AsShot, Auto, Daylight, Cloudy, Shade, Tungsten, Fluorescent, Flash, Custom
};

/* Preset <-> the strings used in the dropdown and the XMP sidecar. */
QString    presetName(Preset p);
Preset     presetFromName(const QString &name);

/* The fixed (kelvin, tint) a named preset stands for. False for AsShot / Auto /
   Custom, which are not fixed illuminants and must be resolved by the caller. */
bool       presetValues(Preset p, float &kelvin, float &tint);

/* The CIE XYZ of the illuminant at (kelvin, tint), Y normalised to 1 -- the head of the
   chain everything here walks: the two loci, crossfaded, with the tint displacing the
   chromaticity perpendicular to the locus. Public because the CAMERA PROFILE path needs
   the same illuminant definition to key its dual-illuminant interpolation on; two
   definitions of "6500 K" in one pipeline would disagree by a few hundred kelvin. False
   when the chromaticity is degenerate. */
bool       illuminantXYZ(float kelvin, float tint, double xyz[3]);

/* The analytic inverse of illuminantXYZ: the (kelvin, tint) of the illuminant sitting at
   chromaticity (x, y), clamped to the slider range. Exact -- this is the Adobe/DNG
   Robertson mapping run backwards, not a fit. solve() is the one to use when the input is
   a RENDERED color rather than a chromaticity. */
void       tempTintFromXY(double x, double y, float &kelvin, float &tint);

/* Per-channel scene-linear gains for an absolute (kelvin, tint), normalised so
   green == 1. Falls back to no-op gains when cam is not valid. */
void       gains(const CameraColor &cam, float kelvin, float tint, float out[3]);

/* Gains RELATIVE to the as-shot rendering: what Develop actually applies, so that
   the as-shot temperature is an exact no-op. This is the entry point for rendering. */
void       relativeGains(const CameraColor &cam, float kelvin, float tint, float out[3]);

/* Resolve a stored EditParams temp/tint pair (0 = as shot) into the absolute
   Kelvin/tint the UI should display and the render should use. */
void       resolve(const CameraColor &cam, float storedTemp, float storedTint,
                   float &kelvin, float &tint);

/* Inverse: the (kelvin, tint) whose illuminant renders to the chromaticity of
   linear-sRGB color (r,g,b). Returns false if the color is degenerate (a
   non-positive channel -- clipped or black). */
bool       solve(const CameraColor &cam, float r, float g, float b,
                 float &kelvin, float &tint);

/*
    SKIN TONE sampling: correct the white balance from a sampled patch of SKIN, which
    is not neutral. Instead of driving the sample to grey, it is driven back onto the
    skin HUE LINE while its saturation and lightness are left alone.

    Why the hue line and not a fixed reference skin color: measured skin of very
    different depths agrees almost exactly on HUE and differs mainly in SATURATION.
    The ColorChecker light- and dark-skin patches sit 0.3 degrees apart in the
    (warmth, green) plane below while their chroma magnitudes differ by 23%. Hue is
    therefore the part a white-balance error corrupts, and the part safe to correct;
    forcing a fixed chromaticity would desaturate deep skin by roughly a quarter and
    push olive skin off its own color.

    Geometry: the same (warmth, green) log axes solve() already bisects on, in which
    NEUTRAL IS THE ORIGIN -- so a hue is a direction from the origin and saturation is
    the distance along it. The sampled chroma is projected onto the skin direction
    (keeping the along-line component, zeroing the perpendicular error); that
    projection is the target, and the correction is the one that carries the sample to
    it. Exact in one shot: the corrected sample lands ON the line by construction, so
    no iteration is needed.
*/
constexpr float kSkinHueDeg = -8.5f;      // skin direction in the (warmth, green) plane

/*
    How far off the line a sample may be and still be treated as skin.

    Sized from measurements, and deliberately GENEROUS, because the whole point is to
    fix casts: skin under a strong tungsten cast is already 14 degrees off, and a
    tighter limit would refuse exactly the images the tool exists for. It rejects
    foliage (67 degrees off) and blue sky (167). It CANNOT reject a red or orange
    object -- a red shirt is only 18 degrees off, because skin hue genuinely is
    orange. This guard catches gross mis-clicks, not subtle ones.
*/
constexpr float kSkinHueToleranceDeg = 60.0f;
constexpr float kSkinMinChroma       = 0.05f;   // below this there is no hue to read

enum class SkinPick {
    Ok,
    TooNeutral,     // no color to read (grey/blown) -- use the neutral dropper
    NotSkin,        // hue too far off the line (sky, foliage, a cool cast beyond rescue)
    Degenerate      // black / clipped channel, or no camera characterisation
};

/* Solve for the (kelvin, tint) that puts a sampled SKIN color back on the skin hue
   line. hueErrorDeg, when non-null, receives how far off the line the sample was
   BEFORE correction (filled even when the result is NotSkin, so callers can report
   it). kelvin/tint are only written on Ok. */
SkinPick   solveSkin(const CameraColor &cam, float r, float g, float b,
                     float &kelvin, float &tint, float *hueErrorDeg = nullptr);

/* Fill cam.asShotK / cam.asShotTint by solving for neutral. Called once per decode. */
void       resolveAsShot(CameraColor &cam);

/* Auto white balance: a robust neutral estimate over the image (a bright-but-unclipped
   average, so a large saturated subject cannot drag the balance), then solved to
   (kelvin, tint). False when the image gives nothing usable. */
bool       autoWhiteBalance(const WorkingImage &img, float &kelvin, float &tint);

/* autoWhiteBalance's neutral estimate itself, in the space img is in (camera-native for
   a raw). False when the image gives nothing usable. */
bool       autoWhiteEstimate(const WorkingImage &img, float out[3]);
/* The two estimators autoWhiteEstimate chooses between: the shipping bright-pixel
   average, and greycard's grey-edge (trial C5, used while G::greycard says so). */
bool       brightAverageEstimate(const WorkingImage &img, float out[3]);
bool       greyEdgeEstimate(const WorkingImage &img, float out[3]);

/* The skin hue line's target for a WORKING-space sample: the sample with its cast
   removed and its own saturation kept, green == 1. solveSkin's first half. */
SkinPick   skinTarget(float r, float g, float b, double target[3], float *hueErrorDeg);

/*
    GREYCARD TRIAL C2 (Develop/greycard.h): the dropper, the skin dropper and Auto,
    solved against a camera PROFILE's chain instead of the built-in D65 one. Under a
    profile the white balance is inside the profile's matrix, so the white that renders
    a sample neutral (or onto the skin line) is the profile's answer, not solve()'s.
    camRgb is the sample in CAMERA-NATIVE values (before toWorkingColor). Used while a
    trial is active, for any profile -- the trial's synthesised Winnow Standard or a DCP.
*/
bool       solveNeutralProfile(const Dcp::Profile &p, const CameraColor &cam,
                               const float camRgb[3], float &kelvin, float &tint);
SkinPick   solveSkinProfile(const Dcp::Profile &p, const CameraColor &cam,
                            const float camRgb[3], float &kelvin, float &tint,
                            float *hueErrorDeg = nullptr);
bool       autoWhiteBalanceProfile(const Dcp::Profile &p, const WorkingImage &img,
                                   float &kelvin, float &tint);

} // namespace WhiteBalance

#endif // WHITEBALANCE_H
