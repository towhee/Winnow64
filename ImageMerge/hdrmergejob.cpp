#include "ImageMerge/hdrmergejob.h"
#include "ImageMerge/hdrmerge.h"
#include "ImageMerge/mergealign.h"

#include "Main/global.h"
#include "Metadata/metadata.h"
#include "ImageFormats/Raw/rawformat.h"
#include "ImageFormats/Dng/dngwriter.h"
#include "ImageFormats/Jxl/jxl.h"
#include "Develop/develop.h"
#include "Develop/editparams.h"
#include "Develop/outputtransform.h"
#include "Develop/rawrender.h"
#include "Develop/workingimage.h"
#include "Develop/workingimagecache.h"
#include "Main/winnow_version.h"

#include <QElapsedTimer>
#include <QFile>
#include <QFileInfo>
#include <QDir>
#include <QThread>

#include <opencv2/core.hpp>
#include <opencv2/imgproc.hpp>

#include <algorithm>
#include <cmath>
#include <memory>
#include <optional>

bool HdrMergeJob::reportTime = true;

namespace {

/* One decoded frame: its camera-native pixels and color, moved out of the decode. */
struct Decoded {
    std::vector<float> rgb;
    CameraColor cam;
    int width = 0, height = 0;
};

/*
    path's camera-native base, as Develop decodes it (RawFormat::Decode, the Winnow
    engine at the Raw panel's Faster/Better quality), with no recipe: no raw denoise --
    the merge's own averaging is the denoise, and a denoised frame's noise would mislead
    the weights. Passed as an Assess run only to skip the identity render into a QImage
    nobody looks at (a full-size copy and an output transform per frame); at the current
    quality, with no denoise asked, an Assess decode is otherwise the plain decode.
*/
bool decodeFrame(const QString &path, const ImageMetadata &m, Decoded &out, QString &why,
                 const QAtomicInt *abort, bool &cached)
{
    const QFileInfo info(path);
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

QString shortName(const QString &path) { return QFileInfo(path).fileName(); }

/* fn on its own thread, with the stack a raw decoder wants (a pool thread's 512 KB is
   not enough). wait() joins it; the destructor does too, so an early return from Run
   never leaves a thread writing into freed memory. */
class Background
{
public:
    explicit Background(std::function<void()> fn)
    {
        thread = QThread::create(std::move(fn));
        thread->setStackSize(8 * 1024 * 1024);
        thread->start(QThread::LowPriority);
    }
    ~Background() { wait(); delete thread; }
    Background(const Background &) = delete;
    Background &operator=(const Background &) = delete;
    void wait() { if (thread) thread->wait(); }
private:
    QThread *thread = nullptr;
};

/* One frame decoded ahead, on its own thread, while the one before it merges. */
struct Prefetch {
    Decoded frame;
    QString why;
    bool ok = false;
    bool cached = false;
    double ms = 0.0;
    std::unique_ptr<Background> run;
};

/* Starts p's decode of path. p must stay put until p.run is joined. */
void startDecode(Prefetch &p, const QString &path, const ImageMetadata &m,
                 const QAtomicInt *abort)
{
    p.frame = Decoded();
    p.why.clear();
    p.ok = p.cached = false;
    p.ms = 0.0;
    p.run = std::make_unique<Background>([&p, path, &m, abort]() {
        QElapsedTimer t;
        t.start();
        p.ok = decodeFrame(path, m, p.frame, p.why, abort, p.cached);
        p.ms = t.nsecsElapsed() / 1e6;
    });
}

} // namespace

HdrMergeJob::HdrMergeJob(QObject *parent) : QObject(parent)
{
    qRegisterMetaType<HdrMergeJob::Result>("HdrMergeJob::Result");
}

HdrMergeJob::~HdrMergeJob()
{
    if (thread) {
        abort();
        thread->wait();
    }
}

QString HdrMergeJob::DefaultOutput(const QStringList &paths, Format format)
{
    if (paths.isEmpty()) return QString();
    const QFileInfo first(paths.first());
    const QString base = first.absolutePath() + "/" + first.completeBaseName() + "-HDR";
    const QString ext = "." + Extension(format);
    QString out = base + ext;
    for (int i = 2; QFileInfo::exists(out) && i < 1000; ++i)
        out = base + "-" + QString::number(i) + ext;
    return out;
}

bool HdrMergeJob::start(const Options &options)
{
    if (thread) return false;
    abortFlag.storeRelease(0);
    const QAtomicInt *abortPtr = &abortFlag;
    last = Result();
    thread = QThread::create([this, options, abortPtr]() {
        const int cells = Cells(int(options.paths.size()));
        auto step = [this, cells](int cell, const QString &what) {
            emit stage(cell, cells, what);
        };
        last = Run(options, abortPtr, step);
    });
    /* A decode's demosaic and the merge's loops run on OpenCV's pool; this thread only
       orchestrates, but a raw decoder is not shy with its stack. */
    thread->setStackSize(8 * 1024 * 1024);
    /* finished() is emitted here, on the GUI thread, once the thread is done: a handler
       that starts the next merge then finds isRunning() false. */
    connect(thread, &QThread::finished, this, [this]() {
        thread->deleteLater();
        thread = nullptr;
        emit finished(last);
    });
    thread->start(QThread::LowPriority);
    return true;
}

HdrMergeJob::Result HdrMergeJob::Run(const Options &o, const QAtomicInt *abort,
                                     const std::function<void(int, const QString &)> &step)
{
    Result r;
    r.out = o.out;
    r.frames = int(o.paths.size());
    QElapsedTimer total, lap;
    total.start();
    lap.start();
    auto timed = [&r, &lap](const QString &what) {
        r.timings << QString("[MergeTime] %1 %2 ms").arg(what).arg(lap.restart());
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

    const int of = int(o.paths.size());
    if (of < 2) return failed("an HDR merge needs two frames or more");

    /* 1. Metadata: exposures, ISO, the reference. */
    std::vector<ImageMetadata> meta(static_cast<std::size_t>(of));
    std::vector<double> exif(std::size_t(of), 0.0);
    for (int k = 0; k < of; ++k) {
        const QString &p = o.paths.at(k);
        const QFileInfo info(p);
        if (!RawFormat::HasSensorDecoder(info.suffix().toLower()))
            return failed(info.fileName() + " is not a raw file Winnow can decode: "
                          "HDR merges raw frames");
        Metadata md;
        if (!md.loadImageMetadata(info, -1, 0, true, true, false, false, "hdrmerge", true))
            return failed("cannot read the metadata of " + info.fileName());
        meta[std::size_t(k)] = md.m;
        exif[std::size_t(k)] = HdrMerge::exifExposure(md.m.exposureTimeNum,
                                                      double(md.m.ISONum),
                                                      md.m.apertureNum);
        if (k > 0 && (md.m.make != meta[0].make || md.m.model != meta[0].model))
            return failed("the frames come from different cameras (" + meta[0].model +
                          ", " + md.m.model + ")");
    }
    const int ref = (o.reference >= 0 && o.reference < of) ? o.reference
                                                            : HdrMerge::middle(exif);
    std::vector<double> relative(std::size_t(of), 0.0);   // 0 = no EXIF exposure
    std::vector<double> iso(std::size_t(of), 1.0);
    for (int k = 0; k < of; ++k) {
        if (exif[std::size_t(k)] > 0 && exif[std::size_t(ref)] > 0)
            relative[std::size_t(k)] = exif[std::size_t(k)] / exif[std::size_t(ref)];
        const int a = meta[std::size_t(k)].ISONum, b = meta[std::size_t(ref)].ISONum;
        if (a > 0 && b > 0) iso[std::size_t(k)] = double(a) / b;
    }
    /* The darkest by EXIF: a frame with none counts as the reference's exposure until
       it is measured. */
    int darkest = 0;
    for (int k = 1; k < of; ++k) {
        const double a = relative[std::size_t(k)] > 0 ? relative[std::size_t(k)] : 1.0;
        const double b = relative[std::size_t(darkest)] > 0 ? relative[std::size_t(darkest)]
                                                            : 1.0;
        if (a < b) darkest = k;
    }
    timed("metadata");

    /* The order the rest go in: the darkest last. */
    std::vector<int> order;
    for (int k = 0; k < of; ++k) if (k != ref) order.push_back(k);
    std::stable_sort(order.begin(), order.end(),
                     [darkest](int a, int b) { return (a == darkest) < (b == darkest); });

    /* 2. The reference, decoded first and held -- with the first other frame decoding
       beside it. Every decode after is started as the frame before it is taken, so a
       decode (mostly disk and the demosaic) overlaps the merge of the frame before
       (mostly the exposure's median, the fit and the sums). One frame more is held for
       it: 12 bytes a pixel. */
    Prefetch ahead;
    startDecode(ahead, o.paths.at(order.front()), meta[std::size_t(order.front())], abort);
    int cell = 0;
    step(cell, "Reading " + shortName(o.paths.at(ref)) + " (reference)");
    Decoded rf;
    QString why;
    bool refCached = false;
    if (!decodeFrame(o.paths.at(ref), meta[std::size_t(ref)], rf, why, abort, refCached))
        return aborted() ? stopped() : failed(why);
    ++cell;
    timed("decode " + shortName(o.paths.at(ref)) + (refCached ? " (cached)" : ""));
    const int w = rf.width, h = rf.height;
    const std::size_t n = std::size_t(w) * std::size_t(h);
    r.width = w;
    r.height = h;
    const std::vector<uint8_t> refMask = HdrMerge::clipMask(rf.rgb.data(), w, h,
                                                            rf.cam.sensorClip);
    /* The white balance, smallest gain 1, for the headroom. */
    float gains[3];
    {
        const float g = std::min({rf.cam.asShotMul[0], rf.cam.asShotMul[1],
                                  rf.cam.asShotMul[2]});
        for (int c = 0; c < 3; ++c)
            gains[c] = g > 0 ? rf.cam.asShotMul[c] / g : 1.0f;
    }

    HdrMerge::PairNoise pairs;
    auto sensorNoise = [&pairs]() {
        HdrMerge::Noise s;
        return pairs.fit(s) ? s : HdrMerge::Noise::assumed();
    };
    HdrMerge::Accumulator acc(w, h);
    bool referenceIn = false;
    auto addReference = [&](const HdrMerge::Noise &noise) {
        acc.add({rf.rgb.data(), refMask.data(), 1.0, noise});
        referenceIn = true;
    };

    /* 3. The rest, the darkest last. */
    std::vector<double> exposures(std::size_t(of), 1.0);
    float top = 1.0f;
    std::size_t allClipped = 0;
    for (std::size_t at = 0; at < order.size(); ++at) {
        const int k = order[at];
        if (aborted()) return stopped();
        const QString name = shortName(o.paths.at(k));
        step(cell, "Reading " + name);
        ahead.run->wait();
        if (!ahead.ok) return aborted() ? stopped() : failed(ahead.why);
        Decoded f = std::move(ahead.frame);
        const bool cachedFrame = ahead.cached;
        const double decodeMs = ahead.ms;
        ahead.run.reset();
        if (at + 1 < order.size()) {
            const int next = order[at + 1];
            startDecode(ahead, o.paths.at(next), meta[std::size_t(next)], abort);
        }
        ++cell;
        r.timings << QString("[MergeTime] decode %1 %2 ms on its thread%3")
                         .arg(name).arg(decodeMs, 0, 'f', 0)
                         .arg(cachedFrame ? " (cached)" : "");
        timed("wait for " + name);
        if (f.width != w || f.height != h)
            return failed(QString("%1 is %2 x %3 and the reference %4 x %5: an HDR merge "
                                  "needs frames of one size")
                              .arg(name).arg(f.width).arg(f.height).arg(w).arg(h));
        if (aborted()) return stopped();
        step(cell, "Merging " + name);
        std::vector<uint8_t> mask = HdrMerge::clipMask(f.rgb.data(), w, h,
                                                       f.cam.sensorClip);
        /* The exposure first, on the frame as it stands: a bracket's frames have not
           moved enough to bias a median. */
        HdrMerge::Measured measured = HdrMerge::refineExposure(rf.rgb.data(), refMask.data(),
                                                               f.rgb.data(), mask.data(), n);
        const double rough = measured.valid ? measured.ratio
                             : relative[std::size_t(k)] > 0 ? relative[std::size_t(k)]
                                                            : 1.0;
        timed("measure " + name);
        bool resampled = false;
        if (o.align) {
            const MergeAlign::Result a = MergeAlign::checkMoved(rf.rgb.data(), f.rgb.data(),
                                                                w, h, rough);
            timed("fit " + name);
            if (a.believed) {
                MergeAlign::resample(f.rgb, mask, w, h, a.warp, f.cam.sensorClip);
                measured = HdrMerge::refineExposure(rf.rgb.data(), refMask.data(),
                                                    f.rgb.data(), mask.data(), n);
                resampled = true;
                ++r.aligned;
                G::issue("Info", QString("HDR merge: %1 had moved %2 px and was aligned "
                                         "to the reference")
                                     .arg(name).arg(a.moved, 0, 'f', 2),
                         "HdrMergeJob::Run", -1, o.paths.at(k));
                timed("resample " + name);
            }
            else if (!a.note.empty())
                G::issue("Info", "HDR merge: " + name + ": " +
                         QString::fromStdString(a.note), "HdrMergeJob::Run", -1,
                         o.paths.at(k));
        }
        double exposure = 1.0;
        if (measured.valid) exposure = measured.ratio;
        else if (relative[std::size_t(k)] > 0) {
            exposure = relative[std::size_t(k)];
            r.warnings << name + ": too little held well in both it and the reference to "
                                 "measure its exposure; its EXIF exposure was used";
        }
        else return failed(name + ": its exposure is in neither its EXIF nor its pixels");
        exposures[std::size_t(k)] = exposure;

        /* A resampled frame's noise is smoothed by the resampling and says nothing true
           of the sensor's. */
        if (!resampled)
            pairs.add(rf.rgb.data(), refMask.data(), f.rgb.data(), mask.data(), n,
                      exposure, iso[std::size_t(k)]);
        const HdrMerge::Noise sensor = sensorNoise();
        if (k == darkest) addReference(sensor);
        const HdrMerge::Frame frame{f.rgb.data(), mask.data(), exposure,
                                    sensor.atIso(float(iso[std::size_t(k)]))};
        acc.add(frame);
        if (k == darkest) {
            allClipped = acc.fillClipped(frame);
            top = HdrMerge::brightest(f.rgb);
        }
        ++cell;
        timed("merge " + name);
    }
    const HdrMerge::Noise sensor = sensorNoise();
    if (!referenceIn) addReference(sensor);
    if (darkest == ref) {
        top = HdrMerge::brightest(rf.rgb);
        allClipped = acc.fillClipped({rf.rgb.data(), refMask.data(), 1.0, sensor});
    }
    const CameraColor cam = rf.cam;
    std::vector<float>().swap(rf.rgb);
    if (aborted()) return stopped();

    /* 4. Finish, preview, write. */
    step(cell, "Finishing the merge");
    std::vector<float> image = acc.finish();
    const double eMin = *std::min_element(exposures.begin(), exposures.end());
    const std::size_t held = HdrMerge::holdTo(image, float(double(top) / std::min(eMin, 1.0)));
    if (held > 0)
        G::issue("Info", QString("HDR merge: %1 samples above the darkest frame's clip, "
                                 "held to it").arg(held), "HdrMergeJob::Run");
    if (allClipped > 0)
        G::issue("Info", QString("HDR merge: %1 pixels clipped in every frame, taken from "
                                 "the darkest").arg(allClipped), "HdrMergeJob::Run");
    const float hr = HdrMerge::headroom(image, gains);
    r.headroomStops = std::log2(double(hr));
    std::vector<std::pair<double, HdrMerge::Noise>> frames;
    for (int k = 0; k < of; ++k)
        frames.push_back({exposures[std::size_t(k)],
                          sensor.atIso(float(iso[std::size_t(k)]))});
    const std::array<double, 2> profile = HdrMerge::noiseProfile(frames, hr);
    timed("finish");

    /* The file's description, the reference frame's: both formats carry it. */
    const float baseEv = Develop::BaselineEv(cam, nullptr);
    const ImageMetadata &m = meta[std::size_t(ref)];
    DngWriter::Linear lin;
    lin.width = w;
    lin.height = h;
    lin.rgb = image.data();
    for (int i = 0; i < 3; ++i)
        for (int j = 0; j < 3; ++j) lin.xyzToCam[i][j] = cam.xyzToCam[i][j];
    for (int c = 0; c < 3; ++c)
        lin.asShotNeutral[c] = cam.asShotMul[c] > 0 ? cam.asShotMul[1] / cam.asShotMul[c]
                                                    : 1.0f;
    lin.baselineExposure = baseEv + float(r.headroomStops);
    lin.hasNoiseProfile = true;
    lin.noiseProfile[0] = profile[0];
    lin.noiseProfile[1] = profile[1];
    lin.make = m.make;
    lin.model = m.model;
    lin.uniqueCameraModel = cam.cameraModel.isEmpty() ? m.model : cam.cameraModel;
    lin.lens = m.lens;
    lin.artist = m.creator;
    lin.copyright = m.copyright;
    lin.created = m.createdDate;
    lin.exposureTime = m.exposureTimeNum;
    lin.fNumber = m.apertureNum;
    lin.focalLength = m.focalLengthNum;
    lin.iso = m.ISONum;
    lin.orientation = m._orientation > 0 ? m._orientation : m.orientation;
    lin.software = QString("Winnow %1").arg(WINNOW_VERSION);
    lin.description = QString("HDR merge of %1 frames, %2 the reference")
                          .arg(of).arg(shortName(o.paths.at(ref)));

    if (o.format == Format::Jxl) {
        /* JPEG XL: the merge as SCENE-LINEAR Rec.2020 (Develop's working space), white
           balanced as shot and at the body's baseline exposure -- what Develop's stage 0
           makes of the camera data, so the file opens at the default rendering's
           brightness and its highlights are the values above 1. Stored lossless as
           half floats; a 512 px rendering of it is the Exif thumbnail. */
        static_assert(ColorSpaceMath::kWorking == ColorSpaceMath::ColorSpace::LinearRec2020,
                      "the JPEG XL primaries below name the working space");
        step(cell, "Rendering the thumbnail of " + shortName(o.out));
        WorkingImage wi;
        wi.width = w;
        wi.height = h;
        wi.rgb = std::move(image);
        wi.cam = cam;
        wi.cam.hasBaselineExposure = true;
        wi.cam.baselineExposure = baseEv;
        wi.space = ColorSpaceMath::ColorSpace::CameraNative;
        wi.sceneReferred = true;
        Develop::ToWorkingSpace(wi);
        QByteArray exif;
        {
            const double s = std::min(1.0, 512.0 / std::max(w, h));
            const int tw = std::max(1, int(std::lround(w * s)));
            const int th = std::max(1, int(std::lround(h * s)));
            WorkingImage small;
            small.width = tw;
            small.height = th;
            small.rgb.resize(std::size_t(tw) * th * 3);
            cv::Mat dst(th, tw, CV_32FC3, small.rgb.data());
            cv::resize(cv::Mat(h, w, CV_32FC3, wi.rgb.data()), dst, dst.size(), 0, 0,
                       cv::INTER_AREA);
            small.cam = wi.cam;
            small.space = wi.space;
            small.sceneReferred = true;
            QImage thumb;
            OutputTransform output;
            if (output.ToImage(small, thumb, OutputTransform::Space::sRGB,
                               OutputTransform::ViewFromInt(
                                   EditParams::kDefaultViewTransform))) {
                const DngWriter::Previews pv = DngWriter::EncodePreviews(thumb, thumb);
                exif = DngWriter::ExifTiff(lin, pv.thumbJpg, pv.thumbSize);
            }
            else {
                exif = DngWriter::ExifTiff(lin, QByteArray(), QSize());
                r.warnings << "the thumbnail could not be rendered: Browse will show the "
                              "merge only once it is decoded";
            }
        }
        ++cell;
        timed("thumbnail");
        if (aborted()) return stopped();
        step(cell, "Writing " + shortName(o.out));
        QString err;
        const bool wrote = Jxl::EncodeLinearHalf(o.out, wi.rgb.data(), w, h, 1.0f,
                                                 Jxl::Primaries::Rec2020, lin.orientation,
                                                 DngWriter::kJxlEffort, exif, &err);
        ++cell;
        timed("write");
        if (!wrote) return failed("cannot write " + shortName(o.out) + ": " + err);
        r.timings << QString("[MergeTime]   JPEG XL lossless half float, %1 MB")
                         .arg(QFileInfo(o.out).size() / 1048576.0, 0, 'f', 1);
    }
    else {
        /* The preview: Winnow's default rendering of the merge, as the DNG will render
           when opened -- the body's baseline exposure, stage 0, the default view
           transform. It renders, and its JPEGs encode, on their own thread WHILE the image
           is compressed and written: the writer asks for them only once the image is on
           disk. Both read `image` and neither writes it (the writer scales as it
           converts). */
        DngWriter::Previews previews;
        bool previewOk = true;
        double previewMs = 0.0;
        auto renderPreview = [&previews, &previewOk, &previewMs, &image, &cam, baseEv, w,
                              h]() {
            QElapsedTimer t;
            t.start();
            QImage preview;
            {
                WorkingImage wi;
                wi.width = w;
                wi.height = h;
                wi.rgb = image;
                wi.cam = cam;
                wi.cam.hasBaselineExposure = true;
                wi.cam.baselineExposure = baseEv;
                wi.space = ColorSpaceMath::ColorSpace::CameraNative;
                wi.sceneReferred = true;
                Develop::ToWorkingSpace(wi);
                OutputTransform output;
                previewOk = output.ToImage(wi, preview, OutputTransform::Space::sRGB,
                                           OutputTransform::ViewFromInt(
                                               EditParams::kDefaultViewTransform));
            }
            if (previewOk) previews = DngWriter::EncodePreviews(preview);
            previewMs = t.nsecsElapsed() / 1e6;
        };
        std::optional<Background> previewRun;
        previewRun.emplace(renderPreview);
        if (aborted()) return stopped();

        step(cell, "Writing " + shortName(o.out));
        lin.scale = 1.0f / hr;                          // white at 1 in the file
        lin.compress = DngWriter::CanCompress();
        const int previewCell = cell + 1;
        lin.previews = [&previewRun, &previews, &step, previewCell, &o]() {
            step(previewCell, "Finishing the preview of " + shortName(o.out));
            previewRun->wait();
            return previews;
        };
        QString err;
        DngWriter::WriteStats ws;
        const bool wrote = DngWriter::WriteLinear(o.out, lin, &err, {}, &ws);
        previewRun.reset();                             // joined, whatever happened
        cell += 2;
        timed("write");
        r.timings << QString("[MergeTime]   image %1 ms (%2, %3 MB), preview %4 ms on its "
                             "thread, waited %5 ms for it")
                         .arg(ws.imageMs, 0, 'f', 0)
                         .arg(ws.compressed ? "JPEG XL lossless" : "uncompressed")
                         .arg(ws.bytes / 1048576.0, 0, 'f', 1)
                         .arg(previewMs, 0, 'f', 0).arg(ws.previewWaitMs, 0, 'f', 0);
        if (!wrote) return failed("cannot write " + shortName(o.out) + ": " + err);
        if (!previewOk)
            r.warnings << "the preview could not be rendered: Browse will show the merge "
                          "only once it is decoded";
}
    step(cell, "Done");

    r.ok = true;
    r.seconds = total.elapsed() / 1000.0;
    r.timings << QString("[MergeTime] total %1 ms, %2 frames %3 x %4, headroom %5 stops")
                     .arg(total.elapsed()).arg(of).arg(w).arg(h)
                     .arg(r.headroomStops, 0, 'f', 2);
    return r;
}
