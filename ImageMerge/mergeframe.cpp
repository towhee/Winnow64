#include "ImageMerge/mergeframe.h"

#include "Develop/inputtransform.h"
#include "Develop/lensdb.h"
#include "Develop/rawrender.h"
#include "Develop/workingimagecache.h"
#include "ImageFormats/Jxl/jxl.h"
#include "ImageFormats/Raw/rawformat.h"
#include "ImageFormats/Tiff/tiff.h"
#include "Metadata/imagemetadata.h"

#include <QElapsedTimer>
#include <QFile>
#include <QFileInfo>
#include <QImage>
#include <QImageReader>
#include <QThread>

#include <opencv2/core.hpp>
#include <opencv2/imgproc.hpp>

#include <algorithm>
#include <cmath>

namespace MergeFrame {

bool IsRaw(const QString &ext) { return RawFormat::HasSensorDecoder(ext); }

bool IsRendered(const QString &ext)
{
    return ext == "jpg" || ext == "jpeg" || ext == "tif" || ext == "tiff" || ext == "png"
        || ext == "jxl";
}

namespace {

/*
    A rendered file's own pixels, as ImageDecoder::load reads them for Develop: stored
    orientation (the View turns them), never color-managed for the display, at the file's
    depth (Tiff::read and Qt's PNG reader keep 16 bits; JPEG XL is asked for it). Then
    InputTransform through the embedded profile (m.iccBuf, empty = sRGB) to the working
    space, and the working space as its camera. A scene-linear JPEG XL takes the
    scene-referred route Develop gives it (Jxl::DecodeLinear, InputTransform::FromLinear).
*/
bool DecodeRendered(const QString &path, const ImageMetadata &m, Decoded &out,
                    QString &why, const QAtomicInt *abort)
{
    const QFileInfo info(path);
    const QString ext = info.suffix().toLower();
    WorkingImage wi;
    QImage image;
    QString err;
    if (ext == "jxl") {
        Jxl::Info jinfo;
        bool sceneLinear = false;
        {
            QFile f(path);
            if (!f.open(QIODevice::ReadOnly)) {
                why = "cannot open " + info.fileName() + ": " + f.errorString();
                return false;
            }
            sceneLinear = Jxl::ReadInfo(f, jinfo, &err) && Jxl::IsSceneLinear(jinfo);
        }
        if (sceneLinear) {
            std::vector<float> rgb;
            Jxl::Info di;
            if (!Jxl::DecodeLinear(path, rgb, di, &err)) {
                why = "cannot decode " + info.fileName() + ": " + err;
                return false;
            }
            const ColorSpaceMath::ColorSpace space =
                di.primaries == Jxl::Primaries::P3 ? ColorSpaceMath::ColorSpace::LinearP3
                : di.primaries == Jxl::Primaries::Rec2020
                    ? ColorSpaceMath::ColorSpace::LinearRec2020
                    : ColorSpaceMath::ColorSpace::LinearSRGB;
            InputTransform input;
            if (!input.FromLinear(std::move(rgb), di.width, di.height, space, wi)) {
                why = info.fileName() + " has bad scene-linear data";
                return false;
            }
        }
        else if (!Jxl::Decode(path, image, /*keepDepth*/ true, /*threaded*/ true, &err)) {
            why = "cannot decode " + info.fileName() + (err.isEmpty() ? "" : ": " + err);
            return false;
        }
    }
    else if (ext == "tif" || ext == "tiff") {
        Tiff tiff("MergeFrame::Decode");
        if (!tiff.read(path, &image)) {
            err = Tiff::takeLibTiffError();
            why = "cannot decode " + info.fileName() + (err.isEmpty() ? "" : ": " + err);
            return false;
        }
    }
    else {
        QImageReader reader(path);
        reader.setAutoTransform(false);         // the View turns it, as for a raw
        if (!reader.read(&image)) {
            why = "cannot decode " + info.fileName() + ": " + reader.errorString();
            return false;
        }
    }
    if (abort && abort->loadAcquire()) { why = "stopped"; return false; }
    if (!image.isNull()) {
        InputTransform input;
        if (!input.FromImage(image, wi, m.iccBuf)) {
            why = "cannot read the pixels of " + info.fileName();
            return false;
        }
        image = QImage();
        /* The pixels are in the working space now whichever branch FromImage took (the
           sRGB one describes its camera as sRGB, with the matrix ALREADY applied): the
           merge treats them as camera-native, so their camera is the working space. */
        wi.cam = InputTransform::WorkingSpaceCamera();
    }
    if (!wi.isValid()) {
        why = "cannot decode " + info.fileName();
        return false;
    }
    out.width = wi.width;
    out.height = wi.height;
    out.cam = wi.cam;
    /* The file's exposure is its own: no per-model baseline is added to it. */
    out.cam.hasBaselineExposure = true;
    out.cam.baselineExposure = 0.0f;
    out.sceneReferred = wi.sceneReferred;
    out.rgb = std::move(wi.rgb);
    return true;
}

} // namespace

/*
    Passed as an Assess run only to skip the identity render into a QImage nobody looks
    at (a full-size copy and an output transform per frame); at the current quality, with
    no denoise asked, an Assess decode is otherwise the plain decode. No raw denoise: the
    HDR merge's averaging is the denoise, and a denoised frame's noise would mislead its
    weights; the panorama develops the result as a raw, denoise and all.
*/
bool Decode(const QString &path, const ImageMetadata &m, Decoded &out, QString &why,
            const QAtomicInt *abort, bool &cached)
{
    const QFileInfo info(path);
    out.sceneReferred = true;
    cached = false;
    if (!IsRaw(info.suffix().toLower())) {
        if (!IsRendered(info.suffix().toLower())) {
            why = info.fileName() + " is not a file a merge can read";
            return false;
        }
        return DecodeRendered(path, m, out, why, abort);
    }
    /* A base Develop already holds (WorkingImageCache) is this decode's result: the
       cached base is the CLEAN one (no raw denoise, no develop; RawFormat::Decode), filed
       under the engine and the quality. An untagged entry -- the embedded-preview
       stand-in -- is not. Copied, not moved: Develop may still be using it. */
    cached = false;
    {
        const RawRender::Choice winnow;
        const QString tag = winnow.tag();
        const std::shared_ptr<const WorkingImage> hit =
            WorkingImageCache::instance().get(path, tag);
        if (hit && hit->isValid() && hit->sceneReferred && hit->rawRenderTag == tag
            && hit->space == ColorSpaceMath::ColorSpace::CameraNative && hit->cam.valid) {
            out.width = hit->width;
            out.height = hit->height;
            out.cam = hit->cam;
            out.rgb = hit->rgb;
            cached = true;
            return true;
        }
    }
    std::unique_ptr<RawFormat> rawFormat = RawFormat::Create(info.suffix().toLower());
    if (!rawFormat) { why = info.fileName() + " is not a raw file"; return false; }
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly)) {
        why = "cannot open " + info.fileName() + ": " + file.errorString();
        return false;
    }
    QImage unused;
    std::shared_ptr<const WorkingImage> work;
    const RawRender::Choice winnow;                 // the in-house engine
    RawFormat::AssessRun baseOnly;
    baseOnly.quality = RawRender::quality();
    const bool ok = rawFormat->Decode(file, m, unused, nullptr, abort, &work, false, {},
                                      nullptr, nullptr, &winnow, &baseOnly);
    file.close();
    if (abort && abort->loadAcquire()) { why = "stopped"; return false; }
    if (!ok || !work || !work->isValid()) {
        why = "cannot decode " + info.fileName() +
              (rawFormat->lastError().isEmpty() ? QString() : ": " + rawFormat->lastError());
        return false;
    }
    if (work->space != ColorSpaceMath::ColorSpace::CameraNative || !work->cam.valid) {
        why = info.fileName() + " did not decode to camera color";
        return false;
    }
    out.width = work->width;
    out.height = work->height;
    out.cam = work->cam;
    /* The decode's base is ours alone (an Assess decode publishes nothing to any cache),
       so its pixels are moved out rather than copied: 300 MB a 24 MP frame. */
    if (work.use_count() == 1)
        out.rgb = std::move(std::const_pointer_cast<WorkingImage>(work)->rgb);
    else
        out.rgb = work->rgb;
    return true;
}

QString ShortName(const QString &path) { return QFileInfo(path).fileName(); }

Background::Background(std::function<void()> fn)
{
    thread = QThread::create(std::move(fn));
    thread->setStackSize(8 * 1024 * 1024);
    thread->start(QThread::LowPriority);
}

Background::~Background()
{
    wait();
    delete thread;
}

void Background::wait()
{
    if (thread) thread->wait();
}

void StartDecode(Prefetch &p, const QString &path, const ImageMetadata &m,
                 const QAtomicInt *abort)
{
    p.frame = Decoded();
    p.why.clear();
    p.ok = p.cached = false;
    p.ms = 0.0;
    p.run = std::make_unique<Background>([&p, path, &m, abort]() {
        QElapsedTimer t;
        t.start();
        p.ok = Decode(path, m, p.frame, p.why, abort, p.cached);
        p.ms = t.nsecsElapsed() / 1e6;
    });
}

/* ------------------------------------------------------------------------------------
   View
   ------------------------------------------------------------------------------------ */

void View::toSensor(double x, double y, double &sx, double &sy) const
{
    const double W1 = sensorW - 1, H1 = sensorH - 1;
    switch (orientation) {
    case 2: sx = W1 - x; sy = y; break;             // mirrored
    case 3: sx = W1 - x; sy = H1 - y; break;        // 180
    case 4: sx = x; sy = H1 - y; break;             // mirrored vertically
    case 5: sx = y; sy = x; break;                  // transposed
    case 6: sx = y; sy = H1 - x; break;             // turned 90 clockwise to show
    case 7: sx = W1 - y; sy = H1 - x; break;        // transversed
    case 8: sx = W1 - y; sy = x; break;             // turned 90 counter-clockwise
    default: sx = x; sy = y; break;
    }
}

LensProfile::Lookup View::source(double x, double y, float *gain) const
{
    double sx, sy;
    toSensor(x, y, sx, sy);
    LensProfile::Lookup L;
    if (!lens) {
        for (int c = 0; c < 3; ++c) { L.sx[c] = sx; L.sy[c] = sy; }
        if (gain) *gain = 1.0f;
        return L;
    }
    const bool geom = LensProfile::geometryActive(k, a);
    if (geom) L = LensProfile::lookup(k, a, f, sx - f.cx, sy - f.cy, 1.0);
    else for (int c = 0; c < 3; ++c) { L.sx[c] = sx; L.sy[c] = sy; }
    if (gain) {
        *gain = LensProfile::vignettingActive(k, a)
                    ? float(LensProfile::totalVignettingGain(k, a, f, L.sx[1] - f.cx,
                                                             L.sy[1] - f.cy))
                    : 1.0f;
    }
    return L;
}

View MakeView(const ImageMetadata &m, int sensorW, int sensorH, bool lens)
{
    View v;
    v.sensorW = sensorW;
    v.sensorH = sensorH;
    const int o = m.orientation > 0 ? m.orientation : m._orientation;
    v.orientation = (o >= 1 && o <= 8) ? o : 1;
    if (!lens) { v.lensNote = "lens correction off"; return v; }
    LensDb::Shot shot;
    shot.cameraMake = m.make;
    shot.cameraModel = m.model;
    shot.lens = m.lens;
    shot.focal = float(m.focalLengthNum);
    shot.aperture = float(m.apertureNum);
    const LensDb::Resolved r = LensDb::resolve(shot);
    if (!r.ok()) {
        v.lensNote = r.reason.isEmpty() ? QString("no lens profile for \"%1\"").arg(m.lens)
                                        : r.reason;
        return v;
    }
    v.k = r.coeffs;
    v.a = LensProfile::Amounts();               // as calibrated, TCA included
    v.lens = LensProfile::active(v.k, v.a);
    v.f = LensProfile::Frame(v.k, sensorW, sensorH);
    v.lensNote = v.lens ? "lens profile " + r.lens->id() : "the lens profile corrects nothing";
    return v;
}

std::vector<float> Shrunk(const Decoded &d, const View &v, int longEdge, int &w, int &h)
{
    const int dw = v.width(), dh = v.height();
    const double s = std::max(1.0, double(std::max(dw, dh)) / std::max(16, longEdge));
    w = std::max(1, int(std::lround(dw / s)));
    h = std::max(1, int(std::lround(dh / s)));
    /* The decode area-shrunk by s in its own orientation, then sampled through the view
       with every coordinate divided by s (the lens model is in full-size pixels). */
    const int sw = std::max(1, int(std::lround(d.width / s)));
    const int sh = std::max(1, int(std::lround(d.height / s)));
    cv::Mat src(d.height, d.width, CV_32FC3, const_cast<float *>(d.rgb.data()));
    cv::Mat lowRes;
    cv::resize(src, lowRes, cv::Size(sw, sh), 0, 0, cv::INTER_AREA);
    const double fx = double(d.width) / sw, fy = double(d.height) / sh;
    std::vector<float> out(std::size_t(w) * h * 3);
    cv::parallel_for_(cv::Range(0, h), [&](const cv::Range &rows) {
        for (int y = rows.start; y < rows.end; ++y) {
            float *o = out.data() + std::size_t(y) * w * 3;
            for (int x = 0; x < w; ++x) {
                float gain = 1.0f;
                const LensProfile::Lookup L = v.source((x + 0.5) * s - 0.5,
                                                       (y + 0.5) * s - 0.5, &gain);
                for (int c = 0; c < 3; ++c) {
                    const double px = (L.sx[c] + 0.5) / fx - 0.5;
                    const double py = (L.sy[c] + 0.5) / fy - 0.5;
                    const int x0 = std::clamp(int(std::floor(px)), 0, sw - 1);
                    const int y0 = std::clamp(int(std::floor(py)), 0, sh - 1);
                    const int x1 = std::min(x0 + 1, sw - 1), y1 = std::min(y0 + 1, sh - 1);
                    const float ax = float(std::clamp(px - x0, 0.0, 1.0));
                    const float ay = float(std::clamp(py - y0, 0.0, 1.0));
                    const float *r0 = lowRes.ptr<float>(y0), *r1 = lowRes.ptr<float>(y1);
                    const float top = r0[x0 * 3 + c] + (r0[x1 * 3 + c] - r0[x0 * 3 + c]) * ax;
                    const float bot = r1[x0 * 3 + c] + (r1[x1 * 3 + c] - r1[x0 * 3 + c]) * ax;
                    o[x * 3 + c] = (top + (bot - top) * ay) * gain;
                }
            }
        }
    });
    return out;
}

} // namespace MergeFrame
