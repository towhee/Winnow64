#include "ImageMerge/panomerge.h"
#include "ImageMerge/panofill.h"
#include "ImageMerge/panorectangle.h"

#include "Main/global.h"
#include "Metadata/metadata.h"
#include "Metadata/colorspaces.h"
#include "ImageFormats/Dng/dngwriter.h"
#include "Develop/autotone.h"
#include "Develop/develop.h"
#include "Develop/editparams.h"
#include "Develop/editstack.h"
#include "Develop/lensdb.h"
#include "Develop/outputtransform.h"
#include "Develop/workingimage.h"
#include "Develop/workingimagecache.h"
#include "Export/exportsettings.h"
#include "Export/imageexporter.h"
#include "ImageFormats/Jxl/jxl.h"
#include "Main/winnow_version.h"

#include <QElapsedTimer>
#include <QFileInfo>
#include <QFloat16>
#include <QThread>

#include <opencv2/imgproc.hpp>

#include <algorithm>
#include <cmath>
#include <cstring>
#include <new>
#include <optional>

bool PanoMergeJob::reportTime = true;

namespace PanoMerge {

namespace {

/* The frame's focal length in display pixels from its EXIF: the focal length times the
   body's crop factor, on a 36 x 24 mm frame's diagonal; for a body LensDb does not know
   (a phone, most JPEGs' cameras), the 35 mm equivalent the file states, on the same
   diagonal. 0 when neither is known: the solver then estimates it. */
double ExifFocalPx(const ImageMetadata &m, int w, int h)
{
    const double diag = std::hypot(double(w), double(h));
    const double fullFrame = std::hypot(36.0, 24.0);
    if (m.focalLengthNum > 0) {
        const LensDb::Camera *cam = LensDb::Database::instance().findCamera(m.make, m.model);
        if (cam && cam->cropFactor > 0)
            return m.focalLengthNum * diag / (fullFrame / cam->cropFactor);
    }
    if (m.focalLength35 > 0) return m.focalLength35 * diag / fullFrame;
    return 0.0;
}

/* The gains with the largest at 1: no pixel passes the frames' own clip by a gain, and
   the file's BaselineExposure carries the stops taken off. */
double NormalizeGains(std::vector<double> &g)
{
    double top = 0.0;
    for (double v : g) top = std::max(top, v);
    if (top <= 0) return 0.0;
    for (double &v : g) v /= top;
    return std::log2(top);
}

/* Winnow's default rendering of camera-native floats, sRGB. A display-referred
   panorama (sceneReferred false: JPEG, TIFF, PNG frames) is shown as Develop shows such a
   file, with no view transform on top of the tone curve it already has. */
bool Render(std::vector<float> rgb, int w, int h, const CameraColor &cam, float baselineEv,
            bool sceneReferred, QImage &out)
{
    WorkingImage wi;
    wi.width = w;
    wi.height = h;
    wi.rgb = std::move(rgb);
    wi.cam = cam;
    wi.cam.hasBaselineExposure = true;
    wi.cam.baselineExposure = baselineEv;
    wi.space = ColorSpaceMath::ColorSpace::CameraNative;
    wi.sceneReferred = sceneReferred;
    Develop::ToWorkingSpace(wi);
    OutputTransform output;
    return output.ToImage(wi, out, OutputTransform::Space::sRGB,
                          OutputTransform::ViewFromInt(EditParams::kDefaultViewTransform));
}

/* The half canvas area-shrunk by a whole factor so its long edge is at most edge. */
std::vector<float> ShrinkHalf(const uint16_t *half, int w, int h, int edge, int &sw, int &sh)
{
    const int F = std::max(1, int(std::ceil(double(std::max(w, h)) / edge)));
    sw = (w + F - 1) / F;
    sh = (h + F - 1) / F;
    std::vector<float> out(std::size_t(sw) * sh * 3, 0.0f);
    cv::parallel_for_(cv::Range(0, sh), [&](const cv::Range &rows) {
        std::vector<float> f(std::size_t(w) * 3);
        std::vector<double> acc(std::size_t(sw) * 3);
        for (int by = rows.start; by < rows.end; ++by) {
            std::fill(acc.begin(), acc.end(), 0.0);
            const int y0 = by * F, y1 = std::min(h, y0 + F);
            for (int y = y0; y < y1; ++y) {
                qFloatFromFloat16(f.data(), reinterpret_cast<const qfloat16 *>(
                                                half + std::size_t(y) * w * 3),
                                  qsizetype(f.size()));
                for (int x = 0; x < w; ++x)
                    for (int c = 0; c < 3; ++c)
                        acc[std::size_t(x / F) * 3 + c] += f[std::size_t(x) * 3 + c];
            }
            float *o = out.data() + std::size_t(by) * sw * 3;
            for (int bx = 0; bx < sw; ++bx) {
                const int n = (std::min(w, (bx + 1) * F) - bx * F) * (y1 - y0);
                for (int c = 0; c < 3; ++c)
                    o[bx * 3 + c] = float(acc[std::size_t(bx) * 3 + c] / std::max(1, n));
            }
        }
    });
    return out;
}

/* A merged panorama's XMP, as Lightroom writes it: the crop, not applied (crop is
   normalized, the DNG is Orientation 1). */
QByteArray PanoXmp(const QRectF &crop, bool cropped)
{
    QString s = "<?xpacket begin=\"\xEF\xBB\xBF\" id=\"W5M0MpCehiHzreSzNTczkc9d\"?>\n"
                "<x:xmpmeta xmlns:x=\"adobe:ns:meta/\">\n"
                " <rdf:RDF xmlns:rdf=\"http://www.w3.org/1999/02/22-rdf-syntax-ns#\">\n"
                "  <rdf:Description rdf:about=\"\"\n"
                "    xmlns:crs=\"http://ns.adobe.com/camera-raw-settings/1.0/\"\n"
                "    xmlns:aux=\"http://ns.adobe.com/exif/1.0/aux/\"\n"
                "   aux:IsMergedPanorama=\"True\"\n";
    if (cropped)
        s += QString("   crs:HasCrop=\"True\"\n"
                     "   crs:CropTop=\"%1\"\n   crs:CropLeft=\"%2\"\n"
                     "   crs:CropBottom=\"%3\"\n   crs:CropRight=\"%4\"\n"
                     "   crs:CropAngle=\"0\"\n   crs:CropConstrainToWarp=\"0\"\n"
                     "   crs:AlreadyApplied=\"False\"\n")
                 .arg(crop.top(), 0, 'f', 6).arg(crop.left(), 0, 'f', 6)
                 .arg(crop.bottom(), 0, 'f', 6).arg(crop.right(), 0, 'f', 6);
    s += "   />\n </rdf:RDF>\n</x:xmpmeta>\n<?xpacket end=\"w\"?>";
    return s.toUtf8();
}

/* Boundary Warp as the blend's output -> canvas map, or null at 0. warp is kept alive
   by the caller. */
PanoCompose::Warp WarpFor(const PanoRectangle::BoundaryWarp &warp, int amount, int W, int H)
{
    if (amount <= 0 || warp.empty()) return {};
    const double t = std::clamp(amount, 0, 100) / 100.0;
    return [&warp, t, W, H](double x, double y, double &cx, double &cy) {
        warp.map(x, y, W, H, t, cx, cy);
    };
}

QString Name(Pano::Projection p) { return QString::fromLatin1(Pano::ProjectionName(p)); }

} // namespace

bool ReadsRendered(const QString &ext) { return MergeFrame::IsRendered(ext); }

ModelPtr Analyze(const QStringList &paths, const QAtomicInt *abort,
                 const std::function<void(int, int, const QString &)> &progress,
                 QString &why)
{
    auto m = std::make_shared<Model>();
    m->paths = paths;
    const int of = int(paths.size());
    auto aborted = [abort]() { return abort && abort->loadAcquire(); };
    auto say = [&progress](int done, int total, const QString &what) {
        if (progress) progress(done, total, what);
    };
    if (of < 2) { why = "a panorama needs two frames or more"; return nullptr; }

    /* Metadata first: every frame a raw of one camera, or every frame a rendered file
       (JPEG, TIFF, PNG, JPEG XL) -- never a mix, whose frames would come through two
       different color pipelines. Rendered frames may come from any camera: the
       one-camera rule is for the raw color matrix the DNG describes. */
    m->frames.resize(std::size_t(of));
    for (int k = 0; k < of; ++k) {
        Frame &f = m->frames[std::size_t(k)];
        f.path = paths.at(k);
        const QFileInfo info(f.path);
        const QString ext = info.suffix().toLower();
        const bool raw = MergeFrame::IsRaw(ext);
        if (!raw && !MergeFrame::IsRendered(ext)) {
            why = info.fileName() + " is not a file a panorama can merge: raw files, or "
                                    "JPEG, TIFF, PNG and JPEG XL";
            return nullptr;
        }
        if (k == 0) m->raw = raw;
        else if (raw != m->raw) {
            why = "the frames mix raw and non-raw files (" +
                  MergeFrame::ShortName(paths.at(0)) + ", " + info.fileName() +
                  "): merge one kind at a time";
            return nullptr;
        }
        Metadata md;
        if (!md.loadImageMetadata(info, -1, 0, true, true, false, false, "panomerge", true)) {
            why = "cannot read the metadata of " + info.fileName();
            return nullptr;
        }
        f.meta = md.m;
        /* A rendered file is turned by its orientation only where Winnow shows it turned
           (ImageDecoder::rotate: Metadata::rotateFormats); a PNG never is. */
        if (!raw && !md.rotateFormats.contains(ext)) f.meta.orientation = f.meta._orientation = 1;
        if (raw && k > 0 && (f.meta.make != m->frames[0].meta.make
                             || f.meta.model != m->frames[0].meta.model)) {
            why = "the frames come from different cameras (" + m->frames[0].meta.model +
                  ", " + f.meta.model + ")";
            return nullptr;
        }
    }

    /* Each frame decoded (the next on its own thread meanwhile), its copy made, its
       features found, and the frame let go. Steps: of decodes + 1 for the solve. */
    const int steps = of + 1;
    std::vector<PanoGeometry::Features> features(static_cast<std::size_t>(of));
    std::vector<PanoGeometry::FrameInfo> infos(static_cast<std::size_t>(of));
    MergeFrame::Prefetch ahead;
    MergeFrame::StartDecode(ahead, paths.at(0), m->frames[0].meta, abort);
    for (int k = 0; k < of; ++k) {
        Frame &f = m->frames[std::size_t(k)];
        say(k, steps, "Reading " + MergeFrame::ShortName(f.path));
        ahead.run->wait();
        if (!ahead.ok) { why = aborted() ? QString() : ahead.why; return nullptr; }
        MergeFrame::Decoded d = std::move(ahead.frame);
        ahead.run.reset();
        if (k + 1 < of)
            MergeFrame::StartDecode(ahead, paths.at(k + 1),
                                    m->frames[std::size_t(k + 1)].meta, abort);
        if (aborted()) return nullptr;
        /* All scene data or all display-referred: a scene-linear JPEG XL (an HDR merge)
           beside a JPEG would be two renderings stitched as one. */
        if (k == 0) m->sceneReferred = d.sceneReferred;
        else if (d.sceneReferred != m->sceneReferred) {
            why = MergeFrame::ShortName(f.path) + (d.sceneReferred
                      ? " is scene-linear (an HDR merge) and the first frame is not"
                      : " is not scene-linear and the first frame is (an HDR merge)") +
                  ": merge one kind at a time";
            return nullptr;
        }
        f.cam = d.cam;
        /* Lens correction is for raws: a camera or phone JPEG has usually been corrected
           in the camera already, and a second correction would bend it the other way.
           The solver fits what distortion is left (fitK1). */
        f.view = MergeFrame::MakeView(f.meta, d.width, d.height, m->raw);
        f.lowRes = MergeFrame::Shrunk(d, f.view, kAnalysisEdge, f.sw, f.sh);
        f.toFull = double(std::max(f.view.width(), f.view.height())) / std::max(f.sw, f.sh);
        d = MergeFrame::Decoded();
        features[std::size_t(k)] = PanoGeometry::Detect(f.lowRes.data(), f.sw, f.sh, f.toFull);
        PanoGeometry::FrameInfo &in = infos[std::size_t(k)];
        in.width = f.view.width();
        in.height = f.view.height();
        in.focal = ExifFocalPx(f.meta, in.width, in.height);
        in.toFull = f.toFull;
        in.fitK1 = !f.view.lens;
        m->notes << MergeFrame::ShortName(f.path) + ": " + f.view.lensNote;
    }
    if (aborted()) return nullptr;

    say(of, steps, "Matching and aligning the frames");
    m->geo = PanoGeometry::Solve(infos, features, aborted,
                                 [&](int, int, const std::string &what) {
                                     say(of, steps, QString::fromStdString(what));
                                 });
    if (aborted()) return nullptr;
    if (!m->geo.ok) {
        why = QString::fromStdString(m->geo.error);
        return nullptr;
    }
    for (const std::string &n : m->geo.notes) m->notes << QString::fromStdString(n);
    QStringList dropped;
    for (int k : m->geo.dropped) dropped << MergeFrame::ShortName(paths.at(k));
    m->dropped = dropped.join(", ");
    /* The reference: the used frame in the middle of the order. */
    m->reference = m->geo.used[m->geo.used.size() / 2];
    say(steps, steps, "Done");
    return m;
}

Plan MakePlan(const Model &m, const Settings &s)
{
    Plan p;
    p.used = m.geo.used;
    for (int k : p.used) p.cams.push_back(m.geo.cams[std::size_t(k)]);
    const Pano::Fov fov = Pano::MeasureFov(p.cams);
    for (int i = 0; i < 3; ++i) {
        std::string w;
        if (!Pano::Feasible(Pano::Projection(i), fov, &w)) p.feasible[i] = QString::fromStdString(w);
    }
    std::string why;
    const Pano::Projection pick = Pano::AutoPick(fov, &why);
    p.autoWhy = QString::fromStdString(why);
    p.projection = pick;
    if (s.projection >= 0 && s.projection < 3) {
        if (!p.feasible[s.projection].isEmpty()) {
            p.why = p.feasible[s.projection];
            return p;
        }
        p.projection = Pano::Projection(s.projection);
    }
    /* The scale: the frames' own resolution at the center (their focal, in px). */
    double f = 0.0;
    for (const Pano::Camera &c : p.cams) f += c.f;
    f /= std::max<std::size_t>(1, p.cams.size());
    p.canvas = Pano::Layout(p.projection, p.cams, f, fov.wraps);
    if (p.canvas.width < 2 || p.canvas.height < 2) {
        p.why = "the frames do not land on a " + Name(p.projection).toLower() + " canvas";
        return p;
    }
    const double over = std::max({double(p.canvas.width) / Pano::kMaxEdge,
                                  double(p.canvas.height) / Pano::kMaxEdge,
                                  std::sqrt(double(p.canvas.width) * p.canvas.height
                                            / Pano::kMaxPixels)});
    if (over > 1.0) {
        p.capped = QString("%1 x %2 px is past the limit (65,000 px a side, 512 MP): "
                           "scaled to fit").arg(p.canvas.width).arg(p.canvas.height);
        p.canvas = p.canvas.scaled(0.999 / over);
    }
    p.ok = true;
    return p;
}

PanoCompose::Seams FindSeams(const Model &m, const Plan &p)
{
    std::vector<PanoCompose::Small> lowRes;
    for (int k : p.used) {
        const Frame &f = m.frames[std::size_t(k)];
        lowRes.push_back({f.lowRes.data(), f.sw, f.sh, f.toFull});
    }
    return PanoCompose::FindSeams(p.canvas, p.cams, lowRes);
}

bool RenderPreview(const Model &m, const Plan &p, const PanoCompose::Seams &seams,
                   const Settings &s, int longEdge, Preview &out,
                   const std::function<bool()> &aborted, QString &why)
{
    const double sc = std::min(1.0, double(longEdge) / std::max(p.canvas.width, p.canvas.height));
    const Pano::Canvas canvas = p.canvas.scaled(sc);
    const int W = canvas.width, H = canvas.height;
    std::vector<double> gains = seams.gains;
    const double stops = NormalizeGains(gains);

    /* Layers on the analysis copies: a copy IS the frame as seen, at 1 / toFull. */
    std::vector<PanoCompose::Layer> layers;
    for (std::size_t i = 0; i < p.used.size(); ++i) {
        const Frame &f = m.frames[std::size_t(p.used[i])];
        PanoCompose::Layer l;
        l.cam = p.cams[i];
        l.cam.f /= f.toFull;
        l.cam.width = f.sw;
        l.cam.height = f.sh;
        l.exposure = gains[i];
        l.sourceW = f.sw;
        l.sourceH = f.sh;
        const float *px = f.lowRes.data();
        const int w = f.sw, h = f.sh;
        l.load = [px, w, h]() {
            return std::make_shared<const cv::Mat>(h, w, CV_32FC3, const_cast<float *>(px));
        };
        layers.push_back(std::move(l));
    }
    std::vector<uint16_t> half(std::size_t(W) * H * 3, 0);
    std::vector<uint8_t> mask(std::size_t(W) * H, 0);
    PanoCompose::Options o;
    o.aborted = aborted;
    std::string err;
    PanoRectangle::BoundaryWarp bw;
    if (s.boundaryWarp > 0) bw = PanoRectangle::SolveBoundaryWarp(seams.coverage);
    const bool ok = PanoCompose::Blend(canvas, W, H, WarpFor(bw, s.boundaryWarp, W, H), layers,
                                       seams, o,
        [&](const cv::Rect &r, const cv::Mat &rgb, const cv::Mat &mk) {
            for (int y = 0; y < r.height; ++y) {
                qFloatToFloat16(reinterpret_cast<qfloat16 *>(
                                    half.data() + (std::size_t(r.y + y) * W + r.x) * 3),
                                rgb.ptr<float>(y), qsizetype(r.width) * 3);
                std::memcpy(mask.data() + std::size_t(r.y + y) * W + r.x, mk.ptr<uchar>(y),
                            std::size_t(r.width));
            }
        }, &err);
    if (!ok) { why = QString::fromStdString(err); return false; }

    cv::Rect crop(0, 0, W, H);
    if (s.autoCrop) {
        crop = PanoRectangle::AutoCrop(cv::Mat(H, W, CV_8U, mask.data()), W, H);
        if (crop.area() == 0) crop = cv::Rect(0, 0, W, H);
    }
    const Frame &ref = m.frames[std::size_t(m.reference)];
    if (s.fillEdges) {
        float wb[3];
        for (int c = 0; c < 3; ++c) wb[c] = ref.cam.asShotMul[c];
        QString fw;
        if (!PanoFill::FillEdges(half.data(), mask.data(), W, H, wb, aborted, {}, &fw)) {
            if (aborted && aborted()) return false;
            why = "Fill Edges: " + fw;
            PanoFill::Smooth(half.data(), mask.data(), W, H);
        }
    }
    else PanoFill::Smooth(half.data(), mask.data(), W, H);

    std::vector<float> rgb(half.size());
    qFloatFromFloat16(rgb.data(), reinterpret_cast<const qfloat16 *>(half.data()),
                      qsizetype(half.size()));
    const float baseEv = Develop::BaselineEv(ref.cam, nullptr) + float(stops);
    if (!Render(std::move(rgb), W, H, ref.cam, baseEv, m.sceneReferred, out.image)) {
        why = "the preview could not be rendered";
        return false;
    }
    out.crop = QRect(crop.x, crop.y, crop.width, crop.height);
    out.fullW = p.canvas.width;
    out.fullH = p.canvas.height;
    const double fx = double(p.canvas.width) / W, fy = double(p.canvas.height) / H;
    out.fullCrop = QRect(int(std::ceil(crop.x * fx)), int(std::ceil(crop.y * fy)),
                         int(std::floor(crop.width * fx)), int(std::floor(crop.height * fy)))
                       .intersected(QRect(0, 0, p.canvas.width, p.canvas.height));
    return true;
}


} // namespace PanoMerge

QString PanoMergeJob::DefaultOutput(const QStringList &paths, const QString &ext)
{
    if (paths.isEmpty()) return QString();
    const QFileInfo first(paths.first());
    const QString base = first.absolutePath() + "/" + first.completeBaseName() + "-Pano";
    QString out = base + "." + ext;
    for (int i = 2; QFileInfo::exists(out) && i < 1000; ++i)
        out = base + "-" + QString::number(i) + "." + ext;
    return out;
}

PanoMergeJob::PanoMergeJob(QObject *parent) : QObject(parent)
{
    qRegisterMetaType<PanoMergeJob::Result>("PanoMergeJob::Result");
}

PanoMergeJob::~PanoMergeJob()
{
    if (thread) {
        abort();
        thread->wait();
    }
}

bool PanoMergeJob::start(const Options &options)
{
    if (thread) return false;
    abortFlag.storeRelease(0);
    const QAtomicInt *abortPtr = &abortFlag;
    last = Result();
    thread = QThread::create([this, options, abortPtr]() {
        auto step = [this](int cell, const QString &what) { emit stage(cell, kCells, what); };
        last = Run(options, abortPtr, step);
    });
    thread->setStackSize(8 * 1024 * 1024);
    connect(thread, &QThread::finished, this, [this]() {
        thread->deleteLater();
        thread = nullptr;
        emit finished(last);
    });
    thread->start(QThread::LowPriority);
    return true;
}

PanoMergeJob::Result PanoMergeJob::Run(const Options &o, const QAtomicInt *abort,
                                       const std::function<void(int, const QString &)> &step)
{
    using namespace PanoMerge;
    Result r;
    r.out = o.out;
    r.frames = int(o.paths.size());
    QElapsedTimer total, lap;
    total.start();
    lap.start();
    auto timed = [&r, &lap](const QString &what) {
        r.timings << QString("[PanoTime] %1 %2 ms").arg(what).arg(lap.restart());
    };
    auto aborted = [abort]() { return abort && abort->loadAcquire(); };
    auto failed = [&r, &total](const QString &why) {
        r.error = why;
        r.seconds = total.elapsed() / 1000.0;
        return r;
    };
    auto stopped = [&r, &total]() {
        r.aborted = true;
        r.seconds = total.elapsed() / 1000.0;
        return r;
    };

    /* 1. The analysis, unless the dialog's is given. */
    ModelPtr model = o.model;
    int base = 0;
    if (!model) {
        QString why;
        model = Analyze(o.paths, abort, [&step](int done, int of, const QString &what) {
            step(300 * done / std::max(1, of), what);
        }, why);
        if (aborted()) return stopped();
        if (!model) return failed(why);
        timed("analysis");
        base = 300;
    }
    const Model &m = *model;
    /* A Linear DNG or a scene-linear JPEG XL is developed as scene data: display-referred
       frames would get a second tone curve on top of their own. The dialog offers only
       the rendered formats for them; this is the job's own guard. */
    if (!m.sceneReferred && !o.settings.rendered())
        return failed(QString("a %1 needs raw frames: these frames are JPEG, TIFF or PNG "
                              "(choose TIFF, PNG or JPEG)")
                          .arg(o.settings.format == "jxl" ? "JPEG XL" : "DNG"));
    r.used = int(m.geo.used.size());
    if (!m.dropped.isEmpty())
        r.warnings << "left out, as they matched no other frame: " + m.dropped;
    for (const QString &n : m.notes)
        G::issue("Info", "Panorama merge: " + n, "PanoMergeJob::Run");

    /* 2. The plan and the seams. */
    const Plan plan = MakePlan(m, o.settings);
    if (!plan.ok) return failed(plan.why);
    r.projection = Name(plan.projection);
    if (!plan.capped.isEmpty()) r.warnings << plan.capped;
    step(base, "Finding the seams");
    const PanoCompose::Seams seams = FindSeams(m, plan);
    for (const std::string &n : seams.notes)
        G::issue("Info", "Panorama merge: " + QString::fromStdString(n), "PanoMergeJob::Run");
    std::vector<double> gains = seams.gains;
    const double stops = NormalizeGains(gains);
    timed("seams");
    if (aborted()) return stopped();

    /* 3. The blend, at full resolution, into half floats and a coverage byte. */
    const int W = plan.canvas.width, H = plan.canvas.height;
    r.width = W;
    r.height = H;
    std::vector<uint16_t> half;
    std::vector<uint8_t> mask;
    try {
        half.assign(std::size_t(W) * H * 3, 0);
        mask.assign(std::size_t(W) * H, 0);
    }
    catch (const std::bad_alloc &) {
        return failed(QString("not enough memory for a %1 x %2 px panorama").arg(W).arg(H));
    }
    std::vector<PanoCompose::Layer> layers;
    QString loadWhy;
    for (std::size_t i = 0; i < plan.used.size(); ++i) {
        const Frame &f = m.frames[std::size_t(plan.used[i])];
        PanoCompose::Layer l;
        l.cam = plan.cams[i];
        l.exposure = gains[i];
        l.sourceW = f.view.sensorW;
        l.sourceH = f.view.sensorH;
        l.tca = f.view.lens && f.view.k.tca != LensProfile::TcaModel::None;
        const MergeFrame::View *view = &f.view;
        l.map = [view](double x, double y, PanoCompose::Sample &s) {
            const LensProfile::Lookup L = view->source(x, y, &s.gain);
            for (int c = 0; c < 3; ++c) {
                s.sx[c] = float(L.sx[c]);
                s.sy[c] = float(L.sy[c]);
            }
        };
        const Frame *fp = &f;
        l.load = [fp, abort, &loadWhy]() -> std::shared_ptr<const cv::Mat> {
            struct Hold {
                MergeFrame::Decoded d;
                cv::Mat m;
            };
            auto h = std::make_shared<Hold>();
            QString why;
            bool cached = false;
            if (!MergeFrame::Decode(fp->path, fp->meta, h->d, why, abort, cached)) {
                loadWhy = why;
                return nullptr;
            }
            h->m = cv::Mat(h->d.height, h->d.width, CV_32FC3, h->d.rgb.data());
            return std::shared_ptr<const cv::Mat>(h, &h->m);
        };
        layers.push_back(std::move(l));
    }
    PanoCompose::Options bo;
    bo.aborted = aborted;
    const int blendFrom = base + 20, blendTo = 850;
    bo.progress = [&](int done, int of) {
        step(blendFrom + (blendTo - blendFrom) * done / std::max(1, of),
             QString("Blending %1 x %2 px, tile %3 of %4").arg(W).arg(H).arg(done + 1).arg(of));
    };
    std::string err;
    PanoRectangle::BoundaryWarp bw;
    if (o.settings.boundaryWarp > 0) {
        bw = PanoRectangle::SolveBoundaryWarp(seams.coverage);
        timed("boundary warp");
    }
    const bool blended = PanoCompose::Blend(plan.canvas, W, H,
                                            WarpFor(bw, o.settings.boundaryWarp, W, H), layers,
                                            seams, bo,
        [&](const cv::Rect &rc, const cv::Mat &rgb, const cv::Mat &mk) {
            cv::parallel_for_(cv::Range(0, rc.height), [&](const cv::Range &rows) {
                for (int y = rows.start; y < rows.end; ++y) {
                    qFloatToFloat16(reinterpret_cast<qfloat16 *>(
                                        half.data() + (std::size_t(rc.y + y) * W + rc.x) * 3),
                                    rgb.ptr<float>(y), qsizetype(rc.width) * 3);
                    std::memcpy(mask.data() + std::size_t(rc.y + y) * W + rc.x,
                                mk.ptr<uchar>(y), std::size_t(rc.width));
                }
            });
        }, &err);
    if (aborted()) return stopped();
    if (!blended)
        return failed(loadWhy.isEmpty() ? QString::fromStdString(err)
                                        : QString::fromStdString(err) + ": " + loadWhy);
    timed(QString("blend %1 x %2").arg(W).arg(H));

    /* 4. Auto Crop, then the outside. */
    cv::Rect crop(0, 0, W, H);
    if (o.settings.autoCrop) {
        crop = PanoRectangle::AutoCrop(cv::Mat(H, W, CV_8U, mask.data()), W, H);
        if (crop.area() == 0) crop = cv::Rect(0, 0, W, H);
        timed("auto crop");
    }
    const bool cropped = crop != cv::Rect(0, 0, W, H);
    r.crop = QRectF(double(crop.x) / W, double(crop.y) / H, double(crop.width) / W,
                    double(crop.height) / H);
    const Frame &ref = m.frames[std::size_t(m.reference)];
    bool opaque = false;
    if (o.settings.fillEdges) {
        step(blendTo, "Filling the edges");
        float wb[3];
        for (int c = 0; c < 3; ++c) wb[c] = ref.cam.asShotMul[c];
        QString fw;
        opaque = PanoFill::FillEdges(half.data(), mask.data(), W, H, wb, aborted,
            [&](int done, int of) {
                step(blendTo + 50 * done / std::max(1, of),
                     QString("Filling the edges, %1 of %2").arg(done).arg(of));
            }, &fw);
        if (aborted()) return stopped();
        if (!opaque) r.warnings << "the edges were not filled: " + fw;
        timed("fill edges");
    }
    if (!opaque) {
        PanoFill::Smooth(half.data(), mask.data(), W, H);
        timed("smooth outside");
    }

    /* 5. Auto Settings, measured on the crop (a small copy). */
    const float baseEv = Develop::BaselineEv(ref.cam, nullptr) + float(stops);
    int pw = 0, ph = 0;
    std::vector<float> lowRes = ShrinkHalf(half.data(), W, H, kDngPreviewEdge, pw, ph);
    EditStack recipe;
    {
        EditParams &ep = recipe.activeScope().params;
        ep.lensProfile = 0;             // the frames were corrected before the merge
        ep.removeCA = 0;
        if (cropped) {
            recipe.geometry.cropX = r.crop.x();
            recipe.geometry.cropY = r.crop.y();
            recipe.geometry.cropW = r.crop.width();
            recipe.geometry.cropH = r.crop.height();
        }
        if (o.settings.autoSettings) {
            step(900, "Auto Settings");
            const double fx = double(pw) / W, fy = double(ph) / H;
            cv::Rect sc(int(std::ceil(crop.x * fx)), int(std::ceil(crop.y * fy)),
                        std::max(1, int(crop.width * fx) - 1),
                        std::max(1, int(crop.height * fy) - 1));
            sc &= cv::Rect(0, 0, pw, ph);
            WorkingImage wi;
            wi.width = sc.width;
            wi.height = sc.height;
            wi.rgb.resize(std::size_t(sc.area()) * 3);
            cv::Mat(ph, pw, CV_32FC3, lowRes.data())(sc)
                .copyTo(cv::Mat(sc.height, sc.width, CV_32FC3, wi.rgb.data()));
            wi.cam = ref.cam;
            wi.cam.hasBaselineExposure = true;
            wi.cam.baselineExposure = baseEv;
            wi.space = ColorSpaceMath::ColorSpace::CameraNative;
            wi.sceneReferred = m.sceneReferred;
            if (!AutoTone::ApplyPresetAutos(wi, false, true, ep).ok())
                r.warnings << "Auto Settings could not measure the panorama";
            timed("auto settings");
        }
    }
    r.recipe = recipe.toBase64();
    if (aborted()) return stopped();

    /* 6. The DNG, its preview rendering beside the write. */
    DngWriter::Linear lin;
    lin.width = W;
    lin.height = H;
    lin.half = half.data();
    lin.mask = opaque ? nullptr : mask.data();
    lin.xmp = PanoXmp(r.crop, cropped);
    for (int i = 0; i < 3; ++i)
        for (int j = 0; j < 3; ++j) lin.xyzToCam[i][j] = ref.cam.xyzToCam[i][j];
    for (int c = 0; c < 3; ++c)
        lin.asShotNeutral[c] = ref.cam.asShotMul[c] > 0
                                   ? ref.cam.asShotMul[1] / ref.cam.asShotMul[c] : 1.0f;
    lin.baselineExposure = baseEv;
    const ImageMetadata &rm = ref.meta;
    lin.make = rm.make;
    lin.model = rm.model;
    lin.uniqueCameraModel = ref.cam.cameraModel.isEmpty() ? rm.model : ref.cam.cameraModel;
    /* Scene-linear JPEG XL frames may carry no model: DNG requires one. */
    if (lin.uniqueCameraModel.isEmpty()) lin.uniqueCameraModel = "Winnow Panorama";
    lin.lens = rm.lens;
    lin.artist = rm.creator;
    lin.copyright = rm.copyright;
    lin.created = rm.createdDate;
    lin.exposureTime = rm.exposureTimeNum;
    lin.fNumber = rm.apertureNum;
    lin.focalLength = rm.focalLengthNum;
    lin.iso = rm.ISONum;
    lin.orientation = 1;
    lin.software = QString("Winnow %1").arg(WINNOW_VERSION);
    lin.description = QString("%1 panorama of %2 frames").arg(r.projection).arg(r.used);
    lin.compress = DngWriter::CanCompress();

    auto done = [&]() {
        step(kCells, "Done");
        r.ok = true;
        r.seconds = total.elapsed() / 1000.0;
        r.timings << QString("[PanoTime] total %1 ms, %2 of %3 frames, %4 %5 x %6, %7")
                         .arg(total.elapsed()).arg(r.used).arg(r.frames).arg(r.projection)
                         .arg(W).arg(H).arg(o.settings.format);
        return r;
    };
    /* A region of the half canvas as camera-native floats, for the formats that are not
       written from the halves. */
    auto floatsOf = [&half, W](const cv::Rect &rc, std::vector<float> &out) {
        out.resize(std::size_t(rc.area()) * 3);
        cv::parallel_for_(cv::Range(0, rc.height), [&](const cv::Range &rows) {
            for (int y = rows.start; y < rows.end; ++y)
                qFloatFromFloat16(out.data() + std::size_t(y) * rc.width * 3,
                                  reinterpret_cast<const qfloat16 *>(
                                      half.data() + (std::size_t(rc.y + y) * W + rc.x) * 3),
                                  qsizetype(rc.width) * 3);
        });
    };

    /* JPEG XL, as the HDR merge writes it: scene-linear Rec.2020 half floats, white
       balanced as shot at the body's baseline (+ the gains' stops), lossless, an Exif
       box with a 512 px thumbnail. The whole canvas: the crop and Auto Settings stay in
       the recipe, as for the DNG. */
    if (o.settings.format == "jxl") {
        static_assert(ColorSpaceMath::kWorking == ColorSpaceMath::ColorSpace::LinearRec2020,
                      "the JPEG XL primaries below name the working space");
        step(950, "Writing " + MergeFrame::ShortName(o.out));
        QByteArray exif;
        {
            QImage thumb;
            if (Render(lowRes, pw, ph, ref.cam, baseEv, m.sceneReferred, thumb)) {
                const DngWriter::Previews pv = DngWriter::EncodePreviews(thumb, thumb);
                exif = DngWriter::ExifTiff(lin, pv.thumbJpg, pv.thumbSize);
            }
            else exif = DngWriter::ExifTiff(lin, QByteArray(), QSize());
        }
        WorkingImage wi;
        try { floatsOf(cv::Rect(0, 0, W, H), wi.rgb); }
        catch (const std::bad_alloc &) {
            return failed(QString("not enough memory to write a %1 x %2 px JPEG XL")
                              .arg(W).arg(H));
        }
        std::vector<uint16_t>().swap(half);
        wi.width = W;
        wi.height = H;
        wi.cam = ref.cam;
        wi.cam.hasBaselineExposure = true;
        wi.cam.baselineExposure = baseEv;
        wi.space = ColorSpaceMath::ColorSpace::CameraNative;
        wi.sceneReferred = true;
        Develop::ToWorkingSpace(wi);
        QString err;
        const bool wrote = Jxl::EncodeLinearHalf(o.out, wi.rgb.data(), W, H, 1.0f,
                                                 Jxl::Primaries::Rec2020, 1,
                                                 DngWriter::kJxlEffort, exif, &err);
        timed("write");
        if (!wrote) return failed("cannot write " + MergeFrame::ShortName(o.out) + ": " + err);
        r.timings << QString("[PanoTime]   JPEG XL lossless half float, %1 MB")
                         .arg(QFileInfo(o.out).size() / 1048576.0, 0, 'f', 1);
        return done();
    }

    /* TIFF, PNG, JPEG: RENDERED, as an export -- the crop cut out, the recipe (Auto
       Settings, lens correction off) developed by Winnow's pipeline at full size, sRGB;
       16 bits for TIFF and PNG, whose pixels outside the picture are transparent; the
       reference frame's tags copied on (ExifTool, as Export's Copy metadata). Nothing is
       left in a recipe: other apps would not read it.
       Rendered frames in a wide space keep it: Adobe RGB stays Adobe RGB, and Display
       P3, ProPhoto or Rec.2020 become Display P3 (the widest space Export writes). */
    if (o.settings.rendered()) {
        step(950, "Rendering " + MergeFrame::ShortName(o.out));
        const bool deep = o.settings.format != "jpg";
        OutputSpace space = OutputSpace::sRGB;
        if (!m.raw) {
            const int cs = ref.meta.colorSpace;
            if (cs == ColorSpaces::AdobeRGB) space = OutputSpace::AdobeRGB;
            else if (cs == ColorSpaces::DisplayP3 || cs == ColorSpaces::ProPhotoRGB
                     || cs == ColorSpaces::Rec2020)
                space = OutputSpace::DisplayP3;
        }
        const OutputTransform::Space renderSpace = ImageExporter::renderSpace(space);
        WorkingImage wi;
        try { floatsOf(crop, wi.rgb); }
        catch (const std::bad_alloc &) {
            return failed(QString("not enough memory to render a %1 x %2 px panorama")
                              .arg(crop.width).arg(crop.height));
        }
        wi.width = crop.width;
        wi.height = crop.height;
        wi.cam = ref.cam;
        wi.cam.hasBaselineExposure = true;
        wi.cam.baselineExposure = baseEv;
        wi.space = ColorSpaceMath::ColorSpace::CameraNative;
        wi.sceneReferred = m.sceneReferred;
        const EditParams ep = recipe.activeScope().params;
        WorkingImageCache::AttachProfile(wi, ep);
        QImage img;
        const bool renderedOk = WorkingImageCache::render(
            wi, ep, img, nullptr,
            deep ? WorkingImageCache::OutDepth::Sixteen : WorkingImageCache::OutDepth::Eight,
            renderSpace);
        /* Tagged with the space it was encoded in, so save() converts nothing. */
        if (renderedOk && !img.isNull())
            img.setColorSpace(OutputTransform::ColorSpaceOf(renderSpace));
        wi = WorkingImage();
        timed("render");
        if (!renderedOk || img.isNull())
            return failed("the panorama could not be rendered for " +
                          MergeFrame::ShortName(o.out));
        if (deep && !opaque) {
            /* Transparent where no frame reached (the crop may leave none). */
            img = img.convertToFormat(QImage::Format_RGBA64);
            bool any = false;
            for (int y = 0; y < crop.height; ++y) {
                QRgba64 *px = reinterpret_cast<QRgba64 *>(img.scanLine(y));
                const uint8_t *mk = mask.data() + std::size_t(crop.y + y) * W + crop.x;
                for (int x = 0; x < crop.width; ++x)
                    if (!mk[x]) { px[x].setAlpha(0); any = true; }
            }
            if (!any) img = img.convertToFormat(QImage::Format_RGBX64);
        }
        step(975, "Writing " + MergeFrame::ShortName(o.out));
        ExportSettings es;
        es.format = o.settings.format;
        es.bitDepth = deep ? 16 : 8;
        es.quality = 92;
        es.tiffCompression = 1;                         // LZW
        es.space = space;
        es.copyMetadata = true;
        es.embedThumbnail = true;
        if (!ImageExporter::save(img, o.out, es))
            return failed("cannot write " + MergeFrame::ShortName(o.out) +
                          " (the issue log says why)");
        timed("write");
        ImageExporter::copySourceMetadata(ref.path, o.out, img, es);
        timed("metadata");
        r.width = crop.width;
        r.height = crop.height;
        r.crop = QRectF(0, 0, 1, 1);
        r.recipe.clear();
        r.timings << QString("[PanoTime]   %1 %2-bit, %3 MB").arg(o.settings.format)
                         .arg(es.bitDepth)
                         .arg(QFileInfo(o.out).size() / 1048576.0, 0, 'f', 1);
        return done();
    }

    DngWriter::Previews previews;
    bool previewOk = true;
    const CameraColor cam = ref.cam;
    const bool sceneReferred = m.sceneReferred;
    auto renderPreview = [&previews, &previewOk, &lowRes, &cam, baseEv, sceneReferred, pw,
                          ph]() {
        QImage img;
        previewOk = Render(lowRes, pw, ph, cam, baseEv, sceneReferred, img);
        if (previewOk) previews = DngWriter::EncodePreviews(img);
    };
    std::optional<MergeFrame::Background> previewRun;
    previewRun.emplace(renderPreview);
    step(950, "Writing " + MergeFrame::ShortName(o.out));
    lin.previews = [&previewRun, &previews, &step, &o]() {
        step(990, "Finishing the preview of " + MergeFrame::ShortName(o.out));
        previewRun->wait();
        return previews;
    };
    QString werr;
    DngWriter::WriteStats ws;
    const bool wrote = DngWriter::WriteLinear(o.out, lin, &werr, {}, &ws);
    previewRun.reset();
    timed("write");
    if (!wrote) return failed("cannot write " + MergeFrame::ShortName(o.out) + ": " + werr);
    r.timings << QString("[PanoTime]   image %1 ms (%2, %3 MB)")
                     .arg(ws.imageMs, 0, 'f', 0)
                     .arg(ws.compressed ? "JPEG XL lossless" : "uncompressed")
                     .arg(ws.bytes / 1048576.0, 0, 'f', 1);
    if (!previewOk)
        r.warnings << "the preview could not be rendered: Browse will show the panorama "
                      "only once it is decoded";
    return done();
}
