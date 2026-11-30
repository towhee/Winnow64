#ifndef CAMERAPROFILE_H
#define CAMERAPROFILE_H

#include "Develop/colorspace.h"
#include "Develop/huesatmap.h"
#include "Develop/cameracurve.h"
#include "ImageFormats/Dcp/dcp.h"

/* Declared, not included: CameraColor lives in Develop/workingimage.h, which already
   depends on the profile types -- including it back here would close the loop. Only a
   reference is needed. */
struct CameraColor;

/*
    Turning a parsed DNG camera profile into the ONE 3x3 the pipeline needs -- slice 2 of
    Phase 4 (see notes/Documentation.txt, "Camera Profiles (DCP) -- Phase 4 Plan").
    ImageFormats/Dcp reads the file; this interprets it.

    WHAT IT PRODUCES. camToWorking(): camera-native RGB -> the working space, for a chosen
    white balance. That is exactly the slot CameraColor::camToWorking already fills, and it
    folds into PointCoeffs::preMat the same way, so the profile costs NO extra per-pixel
    work -- only a matrix build per render.

    THE CHAIN, and why each step is there:

        camera RGB
          -> inv(AnalogBalance . CameraCalibration)      undo the per-INDIVIDUAL-camera
                                                          correction (usually identity)
          -> diag(1 / referenceNeutral)                   the WHITE BALANCE
          -> ForwardMatrix                                camera -> XYZ, landing on D50
          -> Bradford D50 -> the working space's white    the one adaptation in the pipeline
          -> XYZ -> working primaries
        = working RGB

    THE WHITE BALANCE IS INSIDE THE MATRIX, which is the substantive difference from the
    dcraw-style path Winnow uses today (a fixed matrix with per-channel gains in front of
    it). Under DNG the chosen white picks the interpolation weight AND sets diag(1/ref), so
    the matrix is re-derived per temperature. That is what makes a camera profile track
    mixed lighting, and it is why "the same Kelvin means a different rendering under a
    different profile" -- the coupling is the feature.

    EXPOSURE IS PRESERVED, and this is worth stating because it is easy to assume otherwise.
    The as-shot camera neutral is normalised to GREEN == 1 (CameraColor::asShotMul's own
    convention), and the chain above maps it to exactly (1,1,1) in the working space: with a
    ForwardMatrix because a well-formed one has rows summing to the D50 white, and without
    one because the adaptation is built to carry that white onto D50 exactly. The existing
    rawcolor.cpp path anchors the same point the same way (it row-normalises so camera
    (1,1,1) -> working (1,1,1)). So switching a raw onto a profile re-points its color
    WITHOUT moving its brightness.

    NOTHING HERE IS PER-PIXEL. The lookup tables (HueSatMap, LookTable) are slice 3 and 4
    and are not touched; a profile's tables are simply not applied yet.
*/
namespace CameraProfile {

/*
    One profile collapsed onto a single temperature: the two calibrations interpolated in
    MIRED (1 / kelvin), which is how the DNG specification weights them and how a
    perceptually even step in temperature is defined.
*/
struct Resolved {
    ColorSpaceMath::Matrix3 color       = ColorSpaceMath::kIdentity3;  // XYZ -> camera
    ColorSpaceMath::Matrix3 forward     = ColorSpaceMath::kIdentity3;  // camera -> XYZ(D50)
    ColorSpaceMath::Matrix3 calibration = ColorSpaceMath::kIdentity3;  // per-individual camera
    bool  haveForward = false;      // false -> camToWorking derives the transform from color
    float weight = 0.0f;            // 0 = entirely the warmer calibration, 1 = the cooler
    float warmKelvin = 0.0f;        // the two calibration temperatures, warm first, so a
    float coolKelvin = 0.0f;        // caller can report what it interpolated between
};

/* Interpolate the profile's calibrations for a color temperature. False when the profile
   carries no usable ColorMatrix at all. A single-illuminant profile succeeds with
   weight == 0 whatever the temperature -- there is nothing to interpolate towards. */
bool resolve(const Dcp::Profile &p, float kelvin, Resolved &out);

/*
    The camera-native RGB a neutral surface under illuminant (kelvin, tint) produces --
    DNG's "camera neutral", normalised to GREEN == 1 to match CameraColor::asShotMul.
    The illuminant comes from WhiteBalance::illuminantXYZ, so the profile and the Temp
    slider cannot disagree about what a temperature means.
*/
bool neutralCam(const Dcp::Profile &p, float kelvin, float tint, double n[3]);

/* The full camera-native -> working-space matrix for a chosen white balance. False when
   the profile is unusable (no ColorMatrix, or a singular matrix in the chain). */
bool camToWorking(const Dcp::Profile &p, float kelvin, float tint, float out[3][3]);

/*
    Re-solve cam.asShotK / cam.asShotTint against THIS profile's matrices (the DNG
    specification's NeutralToXY), replacing the values WhiteBalance::resolveAsShot derived
    at decode from the built-in per-model matrix.

    Needed because a profile replaces that matrix: the same file balanced under a
    different ColorMatrix was balanced for a measurably different temperature, and the
    Temp box should say so. False (cam untouched) when the profile has no usable
    ColorMatrix or the iteration cannot be started.
*/
bool resolveAsShot(const Dcp::Profile &p, CameraColor &cam);

/*
    The white (kelvin, tint) at which this profile renders camera value cam[] with the
    CHROMATICITY of target[] (a working-space color; only its ratios matter). The skin
    dropper's solve under a profile (WhiteBalance::solveSkinProfile), where the target is
    not grey and NeutralToXY does not apply. Gauss-Newton on (mired, tint) over the two
    log ratios, started from (startK, startTint); converges in a few steps because the
    matrix varies smoothly with temperature. False if it cannot get within 1e-4.
*/
bool solveForTarget(const Dcp::Profile &p, const double cam[3], const double target[3],
                    float startK, float startTint, float &kelvin, float &tint);

/*
    The profile's baseline HueSatMap resolved for a temperature -- the two illuminants'
    tables blended ONCE, with the same weight the matrices used -- plus the two matrices
    that bracket it.

    WHY THE MATRICES. The table's numbers only mean what the specification says they mean
    in the space the specification names: LINEAR ProPhoto RGB at D50. Applying it in the
    working space instead would be a different transform wearing the same numbers, so the
    pixel is carried there and back around the lookup. Both matrices are folded 3x3s, and
    both are constant for the render, so the per-pixel cost is two matrix multiplies on
    top of the HSV round trip.

    ProPhoto is deliberately NOT added to ColorSpaceMath::ColorSpace: every space in that
    enum is D65 by design, so that no chromatic adaptation can hide inside the ordinary
    pipeline, and ProPhoto is a D50 space. It lives here, where the one adaptation the
    pipeline allows already lives.
*/
struct Tables {
    bool active = false;                // false = nothing in this profile to apply

    /* THE BASELINE: the profile's colorimetric correction, the residual a 3x3 cannot fit.
       Part of the camera characterisation, so it is applied whenever a profile is
       selected. Carried per illuminant and blended here. */
    HueSatMap::Table hueSatMap;

    /* THE LOOK: the author's creative grade. Same table structure as the HueSatMap -- it
       reuses that code exactly -- but a different thing at a different point in the stage.
       Absent on a profile that carries none, including the synthesised "Camera Base". */
    HueSatMap::Table lookTable;
    /* THE LOOK'S TONE CURVE, with Winnow's roll-off above its knee (Develop/
       cameracurve.h). Empty when the profile carries none. Used only when the user picks
       the "Profile curve" tone mapping; see Develop/outputlook.h. */
    CameraCurve::Curve toneCurve;
    /* 2^BaselineExposureOffset -- the exposure the LOOK assumes it is applied at. 1.0 on
       a profile with no look. 224 of 436 sampled profiles carry a non-zero offset, so
       omitting it would render most looks at the wrong brightness. */
    float exposureScale = 1.0f;

    float toTable[3][3]   = {{1,0,0}, {0,1,0}, {0,0,1}};   // working -> linear ProPhoto(D50)
    float fromTable[3][3] = {{1,0,0}, {0,1,0}, {0,0,1}};   // and back
};

/*
    Resolve everything the profile stage needs at this temperature.

    False when there is nothing per-pixel to apply at all -- a profile that is only a
    matrix, which is what a synthesised "Camera Base" is for most cameras (the "Camera *"
    family carries no HueSatMap). The matrix then stays folded into PointCoeffs::preMat
    and this stage costs nothing.
*/
bool tables(const Dcp::Profile &p, float kelvin, Tables &out);

/* Working space -> LINEAR ProPhoto (RIMM, D50), and back: the space the DNG spec applies
   its profile tables AND the gain table map in. One definition for both (the white is
   ProPhoto's own -- see tables()). False only if a matrix is singular. */
bool workingToProPhoto(float to[3][3], float from[3][3]);

/* Linear ProPhoto (ROMM) -> XYZ, white D50 as ProPhoto's own row sums give it: the
   matrix workingToProPhoto() is built from. Public for the Camera Match fit (C4), which
   composes a ProPhoto-space matrix into a ForwardMatrix. */
ColorSpaceMath::Matrix3 proPhotoToXyz();

} // namespace CameraProfile

#endif // CAMERAPROFILE_H
