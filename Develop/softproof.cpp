#include "Develop/softproof.h"
#include "Utilities/displaycolor.h"
#include "Main/global.h"
#include "Lcms2/lcms2.h"

#include <opencv2/core/utility.hpp>     // parallel_for_
#include <QFile>
#include <QFileInfo>
#include <QMutex>
#include <map>
#include <memory>
#include <mutex>

namespace
{

/* The color spaces the loupe can render into, built in lcms from their published
   primaries and curves (the same definitions OutputTransform encodes with), D65 white. */
cmsHPROFILE OpenSpace(OutputTransform::Space s)
{
    using S = OutputTransform::Space;
    if (s == S::sRGB) return cmsCreate_sRGBProfile();
    const cmsCIExyY d65 = {0.3127, 0.3290, 1.0};
    cmsCIExyYTRIPLE prim;
    switch (s) {
    case S::DisplayP3:
        prim = {{0.680, 0.320, 1.0}, {0.265, 0.690, 1.0}, {0.150, 0.060, 1.0}};
        break;
    case S::AdobeRGB:
        prim = {{0.640, 0.330, 1.0}, {0.210, 0.710, 1.0}, {0.150, 0.060, 1.0}};
        break;
    case S::Rec2020:
        prim = {{0.708, 0.292, 1.0}, {0.170, 0.797, 1.0}, {0.131, 0.046, 1.0}};
        break;
    case S::sRGB:
        break;
    }
    cmsToneCurve *curve = nullptr;
    if (s == S::AdobeRGB) {
        curve = cmsBuildGamma(nullptr, 563.0 / 256.0);
    }
    else {
        /* The sRGB piecewise curve (IEC 61966-2-1), lcms parametric type 4. */
        const cmsFloat64Number p[5] = {2.4, 1.0 / 1.055, 0.055 / 1.055, 1.0 / 12.92,
                                       0.04045};
        curve = cmsBuildParametricToneCurve(nullptr, 4, p);
    }
    if (!curve) return nullptr;
    cmsToneCurve *curves[3] = {curve, curve, curve};
    cmsHPROFILE h = cmsCreateRGBProfile(&d65, &prim, curves);
    cmsFreeToneCurve(curve);
    return h;
}

/* lcms pixel type for a QImage layout; 0 = not handled (convert to ARGB32 first). */
cmsUInt32Number LcmsType(QImage::Format f)
{
    switch (f) {
    case QImage::Format_RGB888:                 return TYPE_RGB_8;
    case QImage::Format_RGB32:
    case QImage::Format_ARGB32:                 return TYPE_BGRA_8;
    case QImage::Format_ARGB32_Premultiplied:   return TYPE_BGRA_8_PREMUL;
    case QImage::Format_RGBX8888:
    case QImage::Format_RGBA8888:               return TYPE_RGBA_8;
    case QImage::Format_RGBA8888_Premultiplied: return TYPE_RGBA_8_PREMUL;
    default: break;
    }
    return 0;
}

struct Xf
{
    cmsHTRANSFORM t = nullptr;
    ~Xf() { if (t) cmsDeleteTransform(t); }
};

QMutex cacheMutex;
std::map<QString, std::shared_ptr<const Xf>> cache;    // key: see TransformFor

/* The gamut warning's mark: the same mid grey the matrix targets' output stage paints
   (OutputTransform::kGamutAlarmLevel), in lcms's 16-bit encoding. Process-wide in lcms,
   and nothing else in Winnow builds a GAMUTCHECK transform. */
void SetAlarmOnce()
{
    static std::once_flag once;
    std::call_once(once, [] {
        cmsUInt16Number codes[cmsMAXCHANNELS] = {0};
        const cmsUInt16Number grey = cmsUInt16Number(OutputTransform::kGamutAlarmLevel * 257);
        codes[0] = codes[1] = codes[2] = grey;
        cmsSetAlarmCodes(codes);
    });
}

/* The frame's space -> (printer ->) the "monitor". displayPath empty = sRGB monitor. */
std::shared_ptr<const Xf> TransformFor(const SoftProof::Spec &spec, const QString &displayPath,
                                       cmsUInt32Number type, cmsUInt32Number outType = 0)
{
    if (!outType) outType = type;
    const bool printer = spec.usesPrinter();
    const bool warn = printer && spec.gamutWarning;
    const QString key = QString("%1|%2|%3|%4|%5|%6|%7")
                            .arg(int(spec.renderSpace()))
                            .arg(printer ? spec.printerProfile : QString())
                            .arg(printer ? int(spec.intent) : -1)
                            .arg(warn ? 1 : 0)
                            .arg(displayPath)
                            .arg(type)
                            .arg(outType);
    QMutexLocker lock(&cacheMutex);
    auto it = cache.find(key);
    if (it != cache.end()) return it->second;

    cmsHPROFILE in = OpenSpace(spec.renderSpace());
    cmsHPROFILE out = displayPath.isEmpty()
                          ? cmsCreate_sRGBProfile()
                          : cmsOpenProfileFromFile(QFile::encodeName(displayPath).constData(),
                                                   "r");
    cmsHPROFILE proof = printer ? cmsOpenProfileFromFile(
                                      QFile::encodeName(spec.printerProfile).constData(), "r")
                                : nullptr;
    auto xf = std::make_shared<Xf>();
    if (in && out && (!printer || proof)) {
        /* NOCACHE: one transform runs on many threads at once (lcms's one-pixel cache is
           per transform). COPY_ALPHA: separate buffers, so alpha is not otherwise
           carried (the 16-bit row layout has none). */
        cmsUInt32Number flags = cmsFLAGS_NOCACHE;
        if (T_EXTRA(type) && T_EXTRA(outType)) flags |= cmsFLAGS_COPY_ALPHA;
        if (printer) {
            flags |= cmsFLAGS_SOFTPROOFING;
            /* The 16-bit row transform (OutputStep) resamples the chain on a 65-point
               grid, not lcms's default 33: a saturated color near the gamut edge sits in
               a grid cell the clip cuts through, and interpolating across it was 6
               levels off; 65 points is 1 at the same per-frame cost (measured
               2026-11-30, 4.1 MP: default 35 ms / 6 levels, high-res precalc 33 / 2,
               65 points 33 / 1, unoptimized 193 / 1). */
            if (outType != type) flags |= cmsFLAGS_GRIDPOINTS(65);
            if (warn) {
                SetAlarmOnce();
                flags |= cmsFLAGS_GAMUTCHECK;
            }
            const bool relative = spec.intent == SoftProof::Intent::Relative;
            if (relative) flags |= cmsFLAGS_BLACKPOINTCOMPENSATION;
            xf->t = cmsCreateProofingTransform(
                in, type, out, outType, proof,
                relative ? INTENT_RELATIVE_COLORIMETRIC : INTENT_PERCEPTUAL,
                INTENT_RELATIVE_COLORIMETRIC, flags);
        }
        else {
            /* The same intent DisplayColor uses (a matrix display profile falls back to
               relative colorimetric inside lcms). */
            xf->t = cmsCreateTransform(in, type, out, outType, INTENT_PERCEPTUAL, flags);
        }
    }
    if (in) cmsCloseProfile(in);
    if (out) cmsCloseProfile(out);
    if (proof) cmsCloseProfile(proof);
    if (!xf->t) {
        G::issueDedup("Warning", "Could not build the soft proof color transform.",
                      "SoftProof::TransformFor", -1,
                      printer ? spec.printerProfile : SoftProof::TargetName(spec.target));
        return nullptr;              // not cached: a later attempt may succeed
    }
    cache.emplace(key, xf);
    return xf;
}

QImage Apply(const QImage &frame, const SoftProof::Spec &spec, const QString &displayPath)
{
    QImage src = frame;
    cmsUInt32Number type = LcmsType(src.format());
    if (!type) {
        src = frame.convertToFormat(QImage::Format_ARGB32);
        type = TYPE_BGRA_8;
    }
    const std::shared_ptr<const Xf> xf = TransformFor(spec, displayPath, type);
    if (!xf) return frame;

    QImage dst(src.size(), src.format());
    if (dst.isNull()) return frame;
    dst.setDevicePixelRatio(src.devicePixelRatio());
    const int W = src.width();
    const int H = src.height();
    const qsizetype inStride = src.bytesPerLine();
    const qsizetype outStride = dst.bytesPerLine();
    const uchar *in = src.constBits();
    uchar *out = dst.bits();
    cmsHTRANSFORM t = xf->t;
    auto strip = [&](int y0, int y1) {
        cmsDoTransformLineStride(t, in + y0 * inStride, out + y0 * outStride,
                                 cmsUInt32Number(W), cmsUInt32Number(y1 - y0),
                                 cmsUInt32Number(inStride), cmsUInt32Number(outStride),
                                 0, 0);
    };
    constexpr int kRows = 64;
    const int nStrips = (H + kRows - 1) / kRows;
    if (nStrips <= 1) strip(0, H);
    else {
        cv::parallel_for_(cv::Range(0, nStrips), [&](const cv::Range &r) {
            for (int i = r.start; i < r.end; ++i)
                strip(i * kRows, qMin(H, (i + 1) * kRows));
        });
    }
    return dst;
}

/* OutputTransform::Proof::rows for a printer proof: 16-bit RGB rows in the render space
   -> 8-bit RGB rows for the display, through the proofing transform. */
class RowStep : public OutputTransform::ProofStep
{
public:
    explicit RowStep(std::shared_ptr<const Xf> xf) : xf(std::move(xf)) {}
    void Row(const quint16 *in, uchar *out, int w) const override
    {
        cmsDoTransform(xf->t, in, out, cmsUInt32Number(w));
    }
private:
    std::shared_ptr<const Xf> xf;
};

OutputTransform::Proof StepFor(const SoftProof::Spec &spec, const QString &displayPath)
{
    OutputTransform::Proof p;
    p.gamutAlarm = spec.renderAlarm();
    if (spec.usesPrinter() && spec.preciseRows) {
        if (std::shared_ptr<const Xf> xf = TransformFor(spec, displayPath, TYPE_RGB_16,
                                                        TYPE_RGB_8))
            p.rows = std::make_shared<RowStep>(xf);
    }
    return p;
}

} // namespace

namespace SoftProof
{

QString TargetName(Target t)
{
    switch (t) {
    case Target::sRGB:      return "sRGB";
    case Target::DisplayP3: return "Display P3";
    case Target::AdobeRGB:  return "Adobe RGB";
    case Target::Rec2020:   return "Rec.2020";
    case Target::Printer:   return "Printer profile";
    }
    return "sRGB";
}

Target TargetFromInt(int v)
{
    switch (v) {
    case int(Target::DisplayP3): return Target::DisplayP3;
    case int(Target::AdobeRGB):  return Target::AdobeRGB;
    case int(Target::Rec2020):   return Target::Rec2020;
    case int(Target::Printer):   return Target::Printer;
    default: break;
    }
    return Target::sRGB;
}

OutputTransform::Space Spec::renderSpace() const
{
    using S = OutputTransform::Space;
    if (!active()) return S::sRGB;
    switch (target) {
    case Target::DisplayP3: return S::DisplayP3;
    case Target::AdobeRGB:  return S::AdobeRGB;
    case Target::Rec2020:
    case Target::Printer:   return S::Rec2020;
    case Target::sRGB:      break;
    }
    return S::sRGB;
}

QString Spec::name() const
{
    if (target == Target::Printer && !printerProfile.isEmpty())
        return QFileInfo(printerProfile).completeBaseName();
    return TargetName(target);
}

QString Spec::badge() const
{
    QString s = "Proof: " + name();
    if (gamutWarning) s += QString::fromUtf8(" · gamut");
    return s;
}

bool UsableProfile(const QString &path, QString *why)
{
    auto no = [why](const QString &r) {
        if (why) *why = r;
        return false;
    };
    if (path.isEmpty()) return no("no file");
    cmsHPROFILE h = cmsOpenProfileFromFile(QFile::encodeName(path).constData(), "r");
    if (!h) return no("not an ICC profile Little CMS can read");
    const cmsProfileClassSignature c = cmsGetDeviceClass(h);
    cmsCloseProfile(h);
    if (c == cmsSigLinkClass) return no("a device link, not a device profile");
    if (c == cmsSigAbstractClass) return no("an abstract profile, not a device profile");
    if (c == cmsSigNamedColorClass) return no("a named color profile");
    return true;
}

QImage ToDisplay(const QImage &frame, const Spec &spec)
{
    if (frame.isNull()) return frame;
    if (!spec.active() || (!spec.usesPrinter() && spec.target == Target::sRGB))
        return DisplayColor::ToDisplay(frame);
    return Apply(frame, spec, G::winOutProfilePath);
}

OutputTransform::Proof OutputStep(const Spec &spec)
{
    return StepFor(spec, G::winOutProfilePath);
}

QImage ToDisplay(const QImage &frame, const Spec &spec, const OutputTransform::Proof &step)
{
    if (step.rows) return frame;                 // the output step already did it
    return ToDisplay(frame, spec);
}

OutputTransform::Proof OutputStepToSrgbForTest(const Spec &spec)
{
    return StepFor(spec, QString());
}

QImage ToSrgbForTest(const QImage &frame, const Spec &spec)
{
    if (frame.isNull() || !spec.active()) return frame;
    return Apply(frame, spec, QString());
}

} // namespace SoftProof
