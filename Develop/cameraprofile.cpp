#include "Develop/cameraprofile.h"
#include "Develop/whitebalance.h"

#include <algorithm>
#include <cmath>

namespace CameraProfile {

using ColorSpaceMath::Matrix3;
using ColorSpaceMath::kIdentity3;
using ColorSpaceMath::multiply;
using ColorSpaceMath::invert3x3;

namespace {

Matrix3 lerp(const Matrix3 &a, const Matrix3 &b, double t)
{
    Matrix3 out{};
    for (int i = 0; i < 3; ++i)
        for (int j = 0; j < 3; ++j) out.m[i][j] = a.m[i][j] * (1.0 - t) + b.m[i][j] * t;
    return out;
}

Matrix3 toMatrix3(const Dcp::Matrix3 &m)
{
    Matrix3 out{};
    for (int i = 0; i < 3; ++i)
        for (int j = 0; j < 3; ++j) out.m[i][j] = double(m.m[i][j]);
    return out;
}

Matrix3 diag(const double d[3])
{
    Matrix3 out = kIdentity3;
    for (int i = 0; i < 3; ++i) out.m[i][i] = d[i];
    return out;
}

void applyM(const Matrix3 &m, const double in[3], double out[3])
{
    for (int i = 0; i < 3; ++i)
        out[i] = m.m[i][0] * in[0] + m.m[i][1] * in[1] + m.m[i][2] * in[2];
}

bool inverse(const Matrix3 &m, Matrix3 &out)
{
    double inv[3][3];
    if (!invert3x3(m.m, inv)) return false;
    for (int i = 0; i < 3; ++i)
        for (int j = 0; j < 3; ++j) out.m[i][j] = inv[i][j];
    return true;
}

} // namespace

bool resolve(const Dcp::Profile &p, float kelvin, Resolved &out)
{
    out = Resolved();
    if (!p.valid || !p.cal[0].haveColor) return false;

    const float k0 = Dcp::illuminantKelvin(p.cal[0].illuminant);
    const float k1 = Dcp::illuminantKelvin(p.cal[1].illuminant);

    /* Single illuminant, or a second one we cannot key on (no definite temperature, or
       the same temperature as the first): there is nothing to interpolate towards, so the
       first calibration stands at every temperature. */
    if (!p.cal[1].haveColor || k0 <= 0.0f || k1 <= 0.0f || k0 == k1) {
        const Dcp::Calibration &c = p.cal[0];
        out.color = toMatrix3(c.color);
        out.calibration = c.haveCalibration ? toMatrix3(c.calibration) : kIdentity3;
        out.haveForward = c.haveForward;
        if (c.haveForward) out.forward = toMatrix3(c.forward);
        out.weight = 0.0f;
        out.warmKelvin = out.coolKelvin = (k0 > 0.0f ? k0 : 0.0f);
        return true;
    }

    /* Order WARM first. Adobe writes illuminant 1 = Standard A and illuminant 2 = D65, but
       nothing in the format requires it, and a profile written the other way round would
       otherwise interpolate backwards -- silently, and worst exactly at the ends. */
    const int warm = (k0 <= k1) ? 0 : 1;
    const int cool = 1 - warm;
    const Dcp::Calibration &cw = p.cal[warm];
    const Dcp::Calibration &cc = p.cal[cool];
    out.warmKelvin = (warm == 0) ? k0 : k1;
    out.coolKelvin = (cool == 0) ? k0 : k1;

    /* INTERPOLATE IN MIRED, not in kelvin: 1/T is the scale on which a step of color
       temperature is perceptually even, and it is what the DNG specification specifies.
       In kelvin the weighting would be badly skewed -- halfway between 2856 K and 6504 K
       is 4680 K by kelvin but 3982 K by mired, and the second is the one that looks
       halfway. Outside the two calibration temperatures the nearer one stands alone;
       extrapolating a fitted matrix is not meaningful. */
    const double t  = (kelvin > 1.0f) ? 1.0 / double(kelvin) : 1.0 / 1.0;
    const double tw = 1.0 / double(out.warmKelvin);
    const double tc = 1.0 / double(out.coolKelvin);
    double g = (t - tw) / (tc - tw);         // 0 at the warm end, 1 at the cool end
    if (!(g > 0.0)) g = 0.0;
    if (g > 1.0) g = 1.0;
    out.weight = float(g);

    out.color = lerp(toMatrix3(cw.color), toMatrix3(cc.color), g);

    /* CameraCalibration defaults to identity per illuminant, so a profile carrying only
       one still interpolates towards identity rather than snapping. */
    out.calibration = lerp(cw.haveCalibration ? toMatrix3(cw.calibration) : kIdentity3,
                           cc.haveCalibration ? toMatrix3(cc.calibration) : kIdentity3, g);

    /* ForwardMatrix is used only when BOTH calibrations have one. Mixing a fitted forward
       matrix with one derived from the inverse of a color matrix would put a seam in the
       middle of the temperature range, where the two disagree by more than either is
       worth; deriving both is consistent, if slightly less accurate. */
    if (cw.haveForward && cc.haveForward) {
        out.forward = lerp(toMatrix3(cw.forward), toMatrix3(cc.forward), g);
        out.haveForward = true;
    }
    return true;
}

/*
    XYZ -> the camera values AS STORED: AnalogBalance * CameraCalibration * ColorMatrix, the
    DNG specification's chain. Identity AB and CC (every .dcp seen) leave ColorMatrix alone,
    but a profile EMBEDDED in a DNG takes the file's AnalogBalance, and iPhone ProRAW writes
    (2.09, 1, 2.27) with AsShotNeutral (1, 1, 1). Against ColorMatrix alone that neutral
    solved to the end of the Temp/Tint range (50000 K / -150) and the render went orange.
*/
static Matrix3 xyzToCamera(const Dcp::Profile &p, const Resolved &r)
{
    const double ab[3] = {double(p.analogBalance[0]), double(p.analogBalance[1]),
                          double(p.analogBalance[2])};
    return multiply(diag(ab), multiply(r.calibration, r.color));
}

bool neutralCam(const Dcp::Profile &p, float kelvin, float tint, double n[3])
{
    Resolved r;
    if (!resolve(p, kelvin, r)) return false;

    double xyz[3];
    if (!WhiteBalance::illuminantXYZ(kelvin, tint, xyz)) return false;

    applyM(xyzToCamera(p, r), xyz, n);
    /* Normalised to GREEN == 1, the convention CameraColor::asShotMul already uses, so the
       two are directly comparable and the exposure anchor below is the familiar one. */
    if (!(std::fabs(n[1]) > 1e-9)) return false;
    const double g = n[1];
    for (int i = 0; i < 3; ++i) n[i] /= g;
    return true;
}

bool camToWorking(const Dcp::Profile &p, float kelvin, float tint, float out[3][3])
{
    Resolved r;
    if (!resolve(p, kelvin, r)) return false;

    double n[3];
    if (!neutralCam(p, kelvin, tint, n)) return false;

    /* AnalogBalance and CameraCalibration are the per-INDIVIDUAL-camera correction, applied
       to camera values before anything else; the rendering chain has to undo them. Both are
       identity on almost every profile, so this whole step is usually a no-op -- but a
       profile written for a calibrated body is exactly the case where getting it wrong
       would be invisible to everyone except the one user it was made for. */
    const double ab[3] = {double(p.analogBalance[0]), double(p.analogBalance[1]),
                          double(p.analogBalance[2])};
    const Matrix3 abcc = multiply(diag(ab), r.calibration);
    Matrix3 invAbcc;
    if (!inverse(abcc, invAbcc)) return false;

    Matrix3 camToXyzD50;

    if (r.haveForward) {
        /* The reference neutral is the camera neutral with the per-camera correction taken
           off; dividing by it is the white balance. ForwardMatrix is built so that the
           result, (1,1,1), maps to the D50 white -- which is what anchors exposure. */
        double ref[3];
        applyM(invAbcc, n, ref);
        for (int i = 0; i < 3; ++i)
            if (!(std::fabs(ref[i]) > 1e-9)) return false;
        const double invRef[3] = {1.0 / ref[0], 1.0 / ref[1], 1.0 / ref[2]};
        camToXyzD50 = multiply(r.forward, multiply(diag(invRef), invAbcc));
    } else {
        /* NO ForwardMatrix -- legal, and common on older and third-party profiles. Invert
           the color matrix instead, then adapt from the white the camera neutral actually
           lands on to D50. The adaptation carries that white EXACTLY onto D50 by
           construction, so this path anchors exposure identically to the one above; it is
           less accurate in the colors away from neutral, not in the neutral itself. */
        Matrix3 camToXyz;
        if (!inverse(multiply(abcc, r.color), camToXyz)) return false;
        double w[3];
        applyM(camToXyz, n, w);
        if (!(w[1] > 1e-9)) return false;
        camToXyzD50 = multiply(ColorSpaceMath::adapt(w, ColorSpaceMath::kWhiteD50), camToXyz);
    }

    /* D50 -> the working space's OWN white (taken from its primaries, not from a published
       D65 triple, so a neutral lands on exactly (1,1,1)), then XYZ -> its primaries. */
    double workWhite[3];
    ColorSpaceMath::whiteOf(ColorSpaceMath::kWorking, workWhite);
    const Matrix3 xyzToWork =
        multiply(ColorSpaceMath::xyzToRgb(ColorSpaceMath::kWorking),
                 ColorSpaceMath::adapt(ColorSpaceMath::kWhiteD50, workWhite));

    const Matrix3 m = multiply(xyzToWork, camToXyzD50);
    for (int i = 0; i < 3; ++i)
        for (int j = 0; j < 3; ++j) out[i][j] = float(m.m[i][j]);
    return true;
}

/*
    Re-solve the AS-SHOT Kelvin/tint against the SELECTED PROFILE's matrices.

    WHY IT IS NEEDED. WhiteBalance::resolveAsShot runs once, at decode, against the
    built-in per-model matrix -- and it has to, because a profile is an edit and is not
    attached until render time. But the profile REPLACES that matrix: the camera neutral
    a given illuminant produces under a DCP's ColorMatrix is not the one the built-in
    matrix produces, so the temperature the file was balanced for reads differently. Left
    unsolved, picking a profile silently moves what "as shot" means without moving the
    number in the Temp box.

    THE METHOD is the DNG specification's NeutralToXY, and it is a fixed-point iteration
    for one reason: the matrix to invert depends on the temperature, and the temperature
    is what we are solving for. So start at D50, invert the ColorMatrix resolved THERE
    onto the camera neutral, read the temperature off the chromaticity that comes back,
    resolve the matrix again at that temperature, and repeat. It converges in a handful
    of passes; the loop is capped because a pathological profile could otherwise cycle.

    The camera neutral is the RECIPROCAL of CameraColor::asShotMul: asShotMul are the
    GAINS that make the scene white neutral, so the camera's response to that white --
    which is what the DNG matrices map to -- is 1/gain.
*/
bool resolveAsShot(const Dcp::Profile &p, CameraColor &cam)
{
    if (!cam.valid || !p.valid) return false;
    if (!(cam.asShotMul[0] > 1e-9f) || !(cam.asShotMul[1] > 1e-9f) ||
        !(cam.asShotMul[2] > 1e-9f)) return false;

    const double neutral[3] = { 1.0 / cam.asShotMul[0],
                                1.0 / cam.asShotMul[1],
                                1.0 / cam.asShotMul[2] };

    /* D50, the DNG specification's starting point. */
    double x = 0.34567, y = 0.35850;
    float kelvin = 5000.0f, tint = 0.0f;

    for (int it = 0; it < 30; ++it) {
        Resolved r;
        if (!resolve(p, kelvin, r)) return false;

        Matrix3 xyzFromCam;
        if (!inverse(xyzToCamera(p, r), xyzFromCam)) return false;

        double xyz[3];
        applyM(xyzFromCam, neutral, xyz);
        const double sum = xyz[0] + xyz[1] + xyz[2];
        if (!(std::fabs(sum) > 1e-12)) return false;

        const double nx = xyz[0] / sum, ny = xyz[1] / sum;
        const bool settled = std::fabs(nx - x) < 1e-8 && std::fabs(ny - y) < 1e-8;
        x = nx; y = ny;
        WhiteBalance::tempTintFromXY(x, y, kelvin, tint);
        if (settled) break;
    }

    cam.asShotK = kelvin;
    cam.asShotTint = tint;
    return true;
}

bool solveForTarget(const Dcp::Profile &p, const double cam[3], const double target[3],
                    float startK, float startTint, float &kelvin, float &tint)
{
    if (!(target[0] > 0.0) || !(target[1] > 0.0) || !(target[2] > 0.0)) return false;
    const double want[2] = {std::log(target[0] / target[1]), std::log(target[2] / target[1])};
    auto residual = [&](double mired, double t, double f[2]) -> bool {
        float m[3][3];
        if (!camToWorking(p, float(1e6 / mired), float(t), m)) return false;
        double o[3];
        for (int i = 0; i < 3; ++i) o[i] = m[i][0] * cam[0] + m[i][1] * cam[1] + m[i][2] * cam[2];
        if (!(o[0] > 0.0) || !(o[1] > 0.0) || !(o[2] > 0.0)) return false;
        f[0] = std::log(o[0] / o[1]) - want[0];
        f[1] = std::log(o[2] / o[1]) - want[1];
        return true;
    };
    /* The Temp/Tint ranges the panel offers. */
    const double kMinMired = 1e6 / 50000.0, kMaxMired = 1e6 / 2000.0;
    double mired = 1e6 / std::clamp(double(startK > 0 ? startK : 5000.0f), 2000.0, 50000.0);
    double t = std::clamp(double(startTint), -150.0, 150.0);
    for (int it = 0; it < 30; ++it) {
        double f[2];
        if (!residual(mired, t, f)) return false;
        if (std::hypot(f[0], f[1]) < 1e-6) break;
        const double hm = 1.0, ht = 0.5;            // finite-difference steps
        double fm[2], ft[2];
        if (!residual(mired + hm, t, fm) || !residual(mired, t + ht, ft)) return false;
        const double J[2][2] = {{(fm[0] - f[0]) / hm, (ft[0] - f[0]) / ht},
                                {(fm[1] - f[1]) / hm, (ft[1] - f[1]) / ht}};
        const double det = J[0][0] * J[1][1] - J[0][1] * J[1][0];
        if (!(std::fabs(det) > 1e-12)) return false;
        double dm = -( J[1][1] * f[0] - J[0][1] * f[1]) / det;
        double dt = -(-J[1][0] * f[0] + J[0][0] * f[1]) / det;
        /* Damped: a step is capped so a far start cannot leap off the locus. */
        const double cap = 40.0;
        const double scale = std::max(1.0, std::max(std::fabs(dm), std::fabs(dt)) / cap);
        mired = std::clamp(mired + dm / scale, kMinMired, kMaxMired);
        t = std::clamp(t + dt / scale, -150.0, 150.0);
    }
    double f[2];
    if (!residual(mired, t, f) || std::hypot(f[0], f[1]) > 1e-4) return false;
    kelvin = float(1e6 / mired);
    tint = float(t);
    return true;
}

/*
    LINEAR ProPhoto RGB (ROMM), whose white IS D50 -- the space the DNG specification
    applies both profile lookup tables in. Written out here rather than added to
    ColorSpaceMath::ColorSpace because every space in that enum is D65 by design; see the
    note on Tables in the header.
*/
namespace {

constexpr Matrix3 kProPhotoToXyzD50 = {{
    {0.7976749, 0.1351917, 0.0313534},
    {0.2880402, 0.7118741, 0.0000857},
    {0.0000000, 0.0000000, 0.8252100}
}};

HueSatMap::Table toHsmTable(const Dcp::Table3D &t)
{
    HueSatMap::Table out;
    if (t.isEmpty()) return out;
    out.hueDivs = t.hueDivs;
    out.satDivs = t.satDivs;
    out.valDivs = t.valDivs;
    out.encoding = t.encoding;
    out.v = t.v;
    return out;
}

} // namespace

bool tables(const Dcp::Profile &p, float kelvin, Tables &out)
{
    out = Tables();

    Resolved r;
    if (!resolve(p, kelvin, r)) return false;

    /* The tables are interpolated with the SAME weight the matrices were, and the warm /
       cool ordering has to match too -- resolve() reports which calibration is which by
       temperature, not by the order the file lists them in. */
    const bool warmIsZero =
        Dcp::illuminantKelvin(p.cal[0].illuminant) <= Dcp::illuminantKelvin(p.cal[1].illuminant);
    const int warm = warmIsZero ? 0 : 1;
    const int cool = 1 - warm;

    /* The baseline correction. Absent on every creative profile, which is fine -- the look
       below may still give this stage something to do. */
    HueSatMap::Blend(toHsmTable(p.cal[warm].hueSatMap),
                     toHsmTable(p.cal[cool].hueSatMap), r.weight, out.hueSatMap);

    /*
        THE LOOK. Unlike the HueSatMap the LookTable is a SINGLE tag, not one per
        illuminant -- a creative grade is not a function of the light -- so there is
        nothing to blend. Empty on a profile that carries no look.
    */
    out.lookTable = toHsmTable(p.lookTable);
    CameraCurve::BuildFromPairs(p.toneCurve, 1.0f, out.toneCurve);
    if (p.baselineExposureOffset != 0.0f)
        out.exposureScale = std::exp2(p.baselineExposureOffset);

    if (out.hueSatMap.isEmpty() && out.lookTable.isEmpty() &&
        out.toneCurve.isEmpty() && out.exposureScale == 1.0f)
        return false;                           // nothing per-pixel to do

    if (!workingToProPhoto(out.toTable, out.fromTable)) return false;
    out.active = true;
    return true;
}

Matrix3 proPhotoToXyz() { return kProPhotoToXyzD50; }

bool workingToProPhoto(float toOut[3][3], float fromOut[3][3])
{
    double workWhite[3];
    ColorSpaceMath::whiteOf(ColorSpaceMath::kWorking, workWhite);

    /*
        THE DESTINATION WHITE COMES FROM ProPhoto's OWN MATRIX -- its RGB->XYZ row sums --
        NOT from the published D50 triple, for exactly the reason the working-space hop
        takes its white the same way: only then does a neutral land on EXACTLY neutral.

        The two differ in the fourth decimal (ProPhoto's rows sum to 0.96422 / 1 / 0.82521
        against D50's 0.9642 / 1 / 0.8249), which sounds ignorable and is not. A neutral
        that arrives 3e-4 off neutral has a small but non-zero SATURATION, and the table's
        saturation == 0 slice -- the one that is exactly identity, and the reason a profile
        cannot tint greys -- is then no longer the slice being read. Measured before this
        was fixed: real profiles moved a neutral by 1.5e-4, fifteen times the tolerance
        this is asserted at.
    */
    double proPhotoWhite[3];
    for (int i = 0; i < 3; ++i)
        proPhotoWhite[i] = kProPhotoToXyzD50.m[i][0] + kProPhotoToXyzD50.m[i][1]
                         + kProPhotoToXyzD50.m[i][2];

    Matrix3 proPhotoFromXyz;
    if (!inverse(kProPhotoToXyzD50, proPhotoFromXyz)) return false;

    /* working -> XYZ(working white) -> XYZ(ProPhoto's white) -> linear ProPhoto. */
    const Matrix3 to = multiply(proPhotoFromXyz,
                          multiply(ColorSpaceMath::adapt(workWhite, proPhotoWhite),
                                   ColorSpaceMath::rgbToXyz(ColorSpaceMath::kWorking)));
    Matrix3 from;
    if (!inverse(to, from)) return false;

    for (int i = 0; i < 3; ++i)
        for (int j = 0; j < 3; ++j) {
            toOut[i][j]   = float(to.m[i][j]);
            fromOut[i][j] = float(from.m[i][j]);
        }
    return true;
}

} // namespace CameraProfile
