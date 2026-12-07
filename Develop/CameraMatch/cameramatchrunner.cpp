#include "Develop/CameraMatch/cameramatchrunner.h"

#include "Develop/areashrink.h"
#include "Develop/cameraprofile.h"
#include "Develop/cameraprofilestore.h"
#include "Develop/develop.h"
#include "Develop/developrevision.h"
#include "Develop/editparams.h"
#include "Develop/lensdb.h"
#include "Develop/lensprofile.h"
#include "Develop/outputtransform.h"
#include "Develop/rawrender.h"
#include "ImageFormats/Dcp/dcpwriter.h"
#include "ImageFormats/Raw/rawformat.h"
#include "Metadata/metadata.h"

#include <QDateTime>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QHash>
#include <QImage>
#include <QJsonArray>
#include <QJsonDocument>
#include <QMap>
#include <algorithm>
#include <cmath>
#include <opencv2/imgproc.hpp>
#include <opencv2/video.hpp>

namespace CameraMatch {

namespace {

constexpr int kLong = 2048;         // the render's long edge at most (camjpeg.py LONG)
constexpr int kBlockAt2048 = 32;    // block side at 2048 px (camjpeg.py BLOCK)
constexpr double kMinCorr = 0.85;   // registration (camjpeg.py)
constexpr int kMinBlocks = 150;

double Dec(double v)
{
    if (!(v > 0.0)) return 0.0;
    return v <= 0.04045 ? v / 12.92 : std::pow((v + 0.055) / 1.055, 2.4);
}

/* The largest embedded JPEG, decoded, or null. */
QImage EmbeddedJpeg(const QString &path, const ImageMetadata &m)
{
    if (!m.offsetFull || m.lengthFull < 20000) return QImage();
    QFile f(path);
    if (!f.open(QIODevice::ReadOnly) || !f.seek(m.offsetFull)) return QImage();
    const QByteArray bytes = f.read(m.lengthFull);
    QImage im = QImage::fromData(bytes, "JPEG");
    if (im.isNull()) return im;
    return im.convertToFormat(QImage::Format_RGB888);
}

/* An 8-bit RGB QImage as float 0..1 (encoded), and a 16-bit one likewise. */
cv::Mat ToFloat(const QImage &q)
{
    cv::Mat out(q.height(), q.width(), CV_32FC3);
    if (q.format() == QImage::Format_RGB888) {
        for (int y = 0; y < q.height(); ++y) {
            const uchar *s = q.constScanLine(y);
            float *d = out.ptr<float>(y);
            for (int x = 0; x < q.width() * 3; ++x) d[x] = s[x] / 255.0f;
        }
        return out;
    }
    const QImage c = q.format() == QImage::Format_RGBX64 ? q
                                                         : q.convertToFormat(QImage::Format_RGBX64);
    for (int y = 0; y < c.height(); ++y) {
        const quint16 *s = reinterpret_cast<const quint16 *>(c.constScanLine(y));
        float *d = out.ptr<float>(y);
        for (int x = 0; x < c.width(); ++x)
            for (int k = 0; k < 3; ++k) d[x * 3 + k] = s[x * 4 + k] / 65535.0f;
    }
    return out;
}

cv::Mat Luma(const cv::Mat &rgb)
{
    cv::Mat l;
    cv::transform(rgb, l, cv::Matx13f(1.0f / 3, 1.0f / 3, 1.0f / 3));
    return l;
}

double Correlation(const cv::Mat &a, const cv::Mat &b)
{
    cv::Scalar ma, sa, mb, sb;
    cv::meanStdDev(a, ma, sa);
    cv::meanStdDev(b, mb, sb);
    if (sa[0] < 1e-9 || sb[0] < 1e-9) return 0.0;
    cv::Mat da, db;
    cv::subtract(a, ma, da);
    cv::subtract(b, mb, db);
    return cv::mean(da.mul(db))[0] / (sa[0] * sb[0]);
}

/* camjpeg.py best_orientation: the JPEG turned the way that correlates best. */
bool BestOrientation(const cv::Mat &jpg, const cv::Mat &ren, cv::Mat &out)
{
    double best = -2.0;
    const double ra = double(ren.cols) / ren.rows;
    const cv::Size smallSize(256, std::max(1, int(256.0 * ren.rows / ren.cols)));
    cv::Mat rs;
    cv::resize(Luma(ren), rs, smallSize, 0, 0, cv::INTER_AREA);
    for (int k = 0; k < 4; ++k) {
        cv::Mat c;
        if (k == 0) c = jpg;
        else cv::rotate(jpg, c, k == 1 ? cv::ROTATE_90_COUNTERCLOCKWISE
                              : k == 2 ? cv::ROTATE_90_CLOCKWISE : cv::ROTATE_180);
        if (std::fabs(double(c.cols) / c.rows - ra) > 0.08) continue;
        cv::Mat cs;
        cv::resize(Luma(c), cs, smallSize, 0, 0, cv::INTER_AREA);
        const double r = Correlation(cs, rs);
        if (r > best) { best = r; out = c; }
    }
    return !out.empty();
}

/* camjpeg.py register: the homography that lays the render on the JPEG, by ECC on luma
   at 1024 px, and the correlation it reaches. */
bool Register(const cv::Mat &cam, const cv::Mat &ren, cv::Mat &full, double &corr)
{
    const double s = 1024.0 / std::max(cam.cols, cam.rows);
    const cv::Size sz(std::max(1, int(cam.cols * s)), std::max(1, int(cam.rows * s)));
    cv::Mat a, b;
    cv::resize(Luma(cam), a, sz, 0, 0, cv::INTER_AREA);
    cv::resize(Luma(ren), b, sz, 0, 0, cv::INTER_AREA);
    cv::Mat warp = cv::Mat::eye(3, 3, CV_32F);
    try {
        cv::findTransformECC(a, b, warp, cv::MOTION_HOMOGRAPHY,
                             cv::TermCriteria(cv::TermCriteria::COUNT |
                                              cv::TermCriteria::EPS, 200, 1e-6),
                             cv::noArray(), 5);
    } catch (const cv::Exception &) {
        warp = cv::Mat::eye(3, 3, CV_32F);
    }
    cv::Mat aw;
    cv::warpPerspective(b, aw, warp, a.size(), cv::INTER_LINEAR | cv::WARP_INVERSE_MAP);
    corr = Correlation(a, aw);
    const cv::Mat S = (cv::Mat_<float>(3, 3) << float(s), 0, 0, 0, float(s), 0, 0, 0, 1);
    full = S.inv() * warp * S;
    return true;
}

} // namespace

/* ---------------------------------------------------------------- survey */

std::vector<SurveyItem> Survey(const QStringList &paths, const Progress &progress,
                               const Aborted &aborted)
{
    std::vector<SurveyItem> out;
    int done = 0;
    for (const QString &path : paths) {
        if (aborted && aborted()) break;
        if (progress && (done % 8 == 0))
            progress(done, int(paths.size()), QFileInfo(path).fileName());
        ++done;
        const QFileInfo info(path);
        if (!RawFormat::Create(info.suffix().toLower())) continue;
        Metadata metadata;
        if (!metadata.loadImageMetadata(info, -1, 0, true, true, false, false,
                                        "cameramatch", /*isRemote*/true))
            continue;
        SurveyItem it;
        it.path = path;
        it.model = metadata.m.model;
        it.style = metadata.m.pictureStyle;
        it.adaptive = metadata.m.adaptiveTone;
        if (!it.model.isEmpty()) out.push_back(it);
    }
    if (progress) progress(int(paths.size()), int(paths.size()), QString());
    return out;
}

QString StyleName(const Group &g)
{
    return g.style.isEmpty() ? QStringLiteral("Camera") : g.style;
}

QList<Group> Groups(const std::vector<SurveyItem> &items)
{
    QMap<QString, Group> by;
    for (const SurveyItem &it : items) {
        const QString key = it.model + QLatin1Char('\t') + it.style;
        Group &g = by[key];
        g.model = it.model;
        g.style = it.style;
        g.styleRead = !it.style.isEmpty();
        /* Sony's DRO "Off" is the only adaptive state a look is fitted on; a maker whose
           adaptive tag is not read is taken as it comes, and the sheet says so. */
        if (it.adaptive.isEmpty() || it.adaptive == QLatin1String("Off"))
            g.usable << it.path;
        else
            ++g.adaptiveOn;
    }
    QList<Group> out;
    for (Group &g : by) {
        const QString p = ProfilePath(g.model, StyleName(g));
        if (!p.isEmpty() && QFileInfo::exists(p)) {
            g.existing = p;
            g.stale = IsStale(p);
        }
        out << g;
    }
    std::sort(out.begin(), out.end(), [](const Group &a, const Group &b) {
        return a.usable.size() > b.usable.size();
    });
    return out;
}

/* ---------------------------------------------------------------- one frame */

bool PrepareFrame(const QString &path, Frame &out, QString &why, const QAtomicInt *abort)
{
    out = Frame();
    out.path = path;
    const QFileInfo info(path);
    Metadata metadata;
    if (!metadata.loadImageMetadata(info, -1, 0, true, true, false, false, "cameramatch",
                                    /*isRemote*/true)) {
        why = QStringLiteral("cannot read metadata");
        return false;
    }
    const ImageMetadata m = metadata.m;
    std::unique_ptr<RawFormat> rawFormat = RawFormat::Create(info.suffix().toLower());
    if (!rawFormat) { why = QStringLiteral("not a raw"); return false; }

    /* The camera's JPEG first: cheap, and a frame without a large one is not worth a
       decode. */
    const QImage jpgImage = EmbeddedJpeg(path, m);
    if (jpgImage.isNull() || std::max(jpgImage.width(), jpgImage.height()) < 1400) {
        why = QStringLiteral("no large embedded JPEG");
        return false;
    }

    QFile file(path);
    if (!file.open(QIODevice::ReadOnly)) { why = QStringLiteral("cannot open"); return false; }
    QImage throwaway;
    const EditParams identity;
    std::shared_ptr<const WorkingImage> work;
    const RawRender::Choice winnow;             // the in-house engine
    const bool decoded = rawFormat->Decode(file, m, throwaway, &identity, abort, &work,
                                           false, {}, nullptr, nullptr, &winnow);
    file.close();
    throwaway = QImage();
    if (!decoded || !work || !work->isValid() || !work->sceneReferred ||
        work->space != ColorSpaceMath::ColorSpace::CameraNative) {
        why = QStringLiteral("decode failed");
        return false;
    }

    /* Shrunk by area to the JPEG's size (at most 2048 px): no upsampled side. */
    const int jl = std::max(jpgImage.width(), jpgImage.height());
    const int L = std::min(kLong, jl);
    const double s = double(L) / std::max(work->width, work->height);
    const cv::Size sz(std::max(2, int(std::lround(work->width * s))),
                      std::max(2, int(std::lround(work->height * s))));
    WorkingImage smallImage;
    copyMetadata(smallImage, *work);
    smallImage.width = sz.width;
    smallImage.height = sz.height;
    smallImage.rgb.resize(size_t(sz.width) * sz.height * 3);
    {
        const cv::Mat src(work->height, work->width, CV_32FC3,
                          const_cast<float *>(work->rgb.data()));
        cv::Mat dst(sz.height, sz.width, CV_32FC3, smallImage.rgb.data());
        AreaShrink(src, dst, sz);
    }
    work.reset();

    /* The lens profile, as a render applies it (distortion and vignetting; TCA moves
       no block mean). */
    {
        LensDb::Shot shot;
        shot.cameraMake = m.make;
        shot.cameraModel = m.model;
        shot.lens = m.lens;
        shot.focal = float(m.focalLengthNum);
        shot.aperture = float(m.apertureNum);
        const LensDb::Resolved r = LensDb::resolve(shot);
        LensProfile::Amounts a;
        a.tca = false;
        if (r.ok() && LensProfile::active(r.coeffs, a)) {
            std::vector<float> dst(smallImage.rgb.size());
            const double scale = LensProfile::autoScale(r.coeffs, a, smallImage.width,
                                                        smallImage.height);
            LensProfile::applyRegion(smallImage.rgb.data(), smallImage.width, smallImage.height,
                                     dst.data(), 0, 0, smallImage.width, smallImage.height,
                                     r.coeffs, a, scale);
            smallImage.rgb.swap(dst);
        }
    }

    /* Stage 0 under Winnow Standard as a DCP: the base the look composes onto. */
    out.base = CameraProfileStore::winnowStandard(smallImage.cam);
    if (!out.base) { why = QStringLiteral("no camera matrix"); return false; }
    out.cam = smallImage.cam;
    out.cam.profile.reset();
    CameraProfile::resolveAsShot(*out.base, out.cam);
    WorkingImage wimg = std::move(smallImage);
    wimg.cam = out.cam;
    wimg.cam.profile = out.base;
    Develop::ToWorkingSpace(wimg, &identity);
    wimg.cam.profile.reset();
    wimg.look.reset();

    /* Standard roll-off render: what the registration and the cuts read. */
    QImage ren16;
    OutputTransform ot;
    if (!ot.ToImage16(wimg, ren16, OutputTransform::Space::sRGB,
                      OutputTransform::ViewTransform::Filmic)) {
        why = QStringLiteral("render failed");
        return false;
    }
    const cv::Mat ren = ToFloat(ren16);
    ren16 = QImage();
    cv::Mat jpg;
    if (!BestOrientation(ToFloat(jpgImage), ren, jpg)) {
        why = QStringLiteral("JPEG shape does not match the raw");
        return false;
    }
    cv::Mat cam;
    cv::resize(jpg, cam, ren.size(), 0, 0, cv::INTER_AREA);
    cv::Mat full;
    double corr = 0.0;
    Register(cam, ren, full, corr);
    if (corr < kMinCorr) {
        why = QString("registration correlation %1").arg(corr, 0, 'f', 3);
        return false;
    }
    out.corr = float(corr);
    cv::Mat renW, xW;
    const cv::Mat xLin(wimg.height, wimg.width, CV_32FC3, wimg.rgb.data());
    cv::warpPerspective(ren, renW, full, cam.size(), cv::INTER_LINEAR | cv::WARP_INVERSE_MAP);
    cv::warpPerspective(xLin, xW, full, cam.size(), cv::INTER_LINEAR | cv::WARP_INVERSE_MAP);

    /* camjpeg.py blocks: means in linear light, texture / clip / border cut. */
    const int B = std::max(12, int(std::lround(kBlockAt2048 * double(L) / kLong)));
    const int bw = cam.cols / B, bh = cam.rows / B;
    struct Cand { Block b; double tex; bool inner; bool ok; };
    std::vector<Cand> cands;
    cands.reserve(size_t(bw) * bh);
    std::vector<double> innerTex;
    for (int by = 0; by < bh; ++by)
        for (int bx = 0; bx < bw; ++bx) {
            Cand c{};
            double sy[3] = {0, 0, 0}, sx[3] = {0, 0, 0};
            double mc = 0, mc2 = 0, mr = 0, mr2 = 0, maxc = 0, maxr = 0, minc = 1;
            for (int y = by * B; y < (by + 1) * B; ++y) {
                const float *pc = cam.ptr<float>(y);
                const float *pr = renW.ptr<float>(y);
                const float *px = xW.ptr<float>(y);
                for (int x = bx * B; x < (bx + 1) * B; ++x) {
                    double lc = 0, lr = 0;
                    for (int k = 0; k < 3; ++k) {
                        const double ec = pc[x * 3 + k], er = pr[x * 3 + k];
                        sy[k] += Dec(ec);
                        sx[k] += px[x * 3 + k];
                        lc += ec;
                        lr += er;
                        maxc = std::max(maxc, ec);
                        maxr = std::max(maxr, er);
                        minc = std::min(minc, ec);
                    }
                    lc /= 3.0;
                    lr /= 3.0;
                    mc += lc; mc2 += lc * lc; mr += lr; mr2 += lr * lr;
                }
            }
            const double np = double(B) * B;
            mc /= np; mr /= np;
            const double sc = std::sqrt(std::max(0.0, mc2 / np - mc * mc));
            const double sr = std::sqrt(std::max(0.0, mr2 / np - mr * mr));
            for (int k = 0; k < 3; ++k) {
                c.b.y[k] = float(sy[k] / np);
                c.b.x[k] = float(sx[k] / np);
            }
            c.b.rad = float(std::hypot((by + 0.5) / bh - 0.5, (bx + 0.5) / bw - 0.5));
            c.inner = by >= bh * 0.08 && by < bh * 0.92 && bx >= bw * 0.08 && bx < bw * 0.92;
            c.tex = std::max(sc, sr);
            c.ok = c.inner && maxc < 0.96 && maxr < 0.96 && minc > 0.02 && c.tex < 0.04;
            if (c.inner) innerTex.push_back(c.tex);
            cands.push_back(c);
        }
    if (innerTex.empty()) { why = QStringLiteral("no blocks"); return false; }
    std::vector<double> t = innerTex;
    const size_t q = size_t(double(t.size() - 1) * 0.6);
    std::nth_element(t.begin(), t.begin() + q, t.end());
    const double tex60 = t[q];
    for (const Cand &c : cands)
        if (c.ok && c.tex < tex60) out.blocks.push_back(c.b);
    if (int(out.blocks.size()) < kMinBlocks) {
        why = QString("only %1 usable blocks").arg(out.blocks.size());
        return false;
    }
    return true;
}

/* ---------------------------------------------------------------- files */

QString ProfilePath(const QString &model, const QString &style)
{
    const QString root = CameraProfileStore::cameraMatchRoot();
    if (root.isEmpty()) return QString();
    QString name = model + QLatin1Char(' ') + style;
    static const QString bad = QStringLiteral("/\\:*?\"<>|");
    for (QChar &ch : name)
        if (bad.contains(ch)) ch = QLatin1Char('_');
    return root + QLatin1Char('/') + name.simplified() + QStringLiteral(".dcp");
}

QString JsonPath(const QString &dcpPath)
{
    QString p = dcpPath;
    if (p.endsWith(QLatin1String(".dcp"), Qt::CaseInsensitive)) p.chop(4);
    return p + QStringLiteral(".json");
}

QJsonObject ReadJson(const QString &dcpPath)
{
    QFile f(JsonPath(dcpPath));
    if (!f.open(QIODevice::ReadOnly)) return QJsonObject();
    return QJsonDocument::fromJson(f.readAll()).object();
}

bool IsStale(const QString &dcpPath)
{
    const QJsonObject o = ReadJson(dcpPath);
    if (o.isEmpty()) return false;              // not ours to judge
    return o.value("fitVersion").toInt() != kFitVersion ||
           o.value("developEdited").toInt() != DevelopRevision::kEdited ||
           o.value("developIdentity").toInt() != DevelopRevision::kIdentity;
}

namespace {

QJsonArray MatrixJson(const double m[3][3])
{
    QJsonArray a;
    for (int i = 0; i < 3; ++i)
        for (int j = 0; j < 3; ++j) a.append(m[i][j]);
    return a;
}

bool Write(const Group &g, const GroupResult &r, const QStringList &files,
           const QString &borrowedFrom, QString &dcpPath, QString &err)
{
    dcpPath = ProfilePath(g.model, StyleName(g));
    if (dcpPath.isEmpty()) { err = QStringLiteral("no writable profile folder"); return false; }
    QDir().mkpath(QFileInfo(dcpPath).absolutePath());
    if (!Dcp::writeFile(*r.profile, dcpPath, &err)) return false;

    QJsonObject o;
    o["fitVersion"] = kFitVersion;
    o["developEdited"] = DevelopRevision::kEdited;
    o["developIdentity"] = DevelopRevision::kIdentity;
    o["fitted"] = QDateTime::currentDateTime().toString(Qt::ISODate);
    o["body"] = g.model;
    o["style"] = StyleName(g);
    o["frames"] = r.frames;
    o["blocks"] = r.blocks;
    o["folds"] = r.folds;
    o["dEWinnow"] = r.dEWinnow;
    o["dCWinnow"] = r.dCWinnow;
    o["dEFit"] = r.dEFit;
    o["dCFit"] = r.dCFit;
    o["dEHeldOut"] = r.dEHeld;
    o["dCHeldOut"] = r.dCHeld;
    o["exposureOffset"] = double(r.look.exposureOffset);
    o["radialDLCorner"] = r.radialDL;
    o["mono"] = r.look.mono;
    o["matrixProPhoto"] = MatrixJson(r.look.m);
    if (!borrowedFrom.isEmpty()) o["borrowedFrom"] = borrowedFrom;
    QJsonArray fr;
    for (const FrameScore &s : r.perFrame) {
        QJsonObject f;
        f["file"] = s.path;
        f["ev"] = double(s.ev);
        f["dE"] = std::isfinite(s.dE) ? s.dE : -1.0;
        fr.append(f);
    }
    o["perFrame"] = fr;
    o["sourceFiles"] = QJsonArray::fromStringList(files);
    QFile jf(JsonPath(dcpPath));
    if (!jf.open(QIODevice::WriteOnly | QIODevice::Truncate)) {
        err = QStringLiteral("cannot write ") + jf.fileName();
        return false;
    }
    jf.write(QJsonDocument(o).toJson());
    return true;
}

/* Usable frames in round-robin order across their folders, so the first kMaxFrames
   that prepare are spread over as many sessions as there are. */
QStringList RoundRobin(const QStringList &paths)
{
    QMap<QString, QStringList> byDir;
    for (const QString &p : paths) byDir[QFileInfo(p).absolutePath()] << p;
    for (QStringList &l : byDir) l.sort();
    QStringList out;
    for (int i = 0; out.size() < paths.size(); ++i)
        for (const QStringList &l : std::as_const(byDir))
            if (i < l.size()) out << l.at(i);
    return out;
}

std::vector<Frame> PrepareSome(const QStringList &paths, int maxFrames,
                               const Progress &progress, const Aborted &aborted,
                               const QAtomicInt *abort, QStringList &skipped,
                               QStringList &used, int progressBase, int progressTotal)
{
    std::vector<Frame> frames;
    int tried = 0;
    for (const QString &p : paths) {
        if (int(frames.size()) >= maxFrames || (aborted && aborted())) break;
        if (progress)
            progress(progressBase + int(frames.size()), progressTotal,
                     QString("Developing %1").arg(QFileInfo(p).fileName()));
        ++tried;
        Frame f;
        QString why;
        if (PrepareFrame(p, f, why, abort)) {
            frames.push_back(std::move(f));
            used << p;
        }
        else skipped << QFileInfo(p).fileName() + ": " + why;
    }
    return frames;
}

QString ResultLine(const GroupResult &r, const QString &borrowedFrom)
{
    QString s = borrowedFrom.isEmpty()
                    ? QString("Fitted on %1 frames: dE %2 held out (Winnow Standard %3)")
                          .arg(r.frames).arg(r.dEHeld, 0, 'f', 4).arg(r.dEWinnow, 0, 'f', 4)
                    : QString("Borrowed from %1: dE %2 on %3 frames (Winnow Standard %4)")
                          .arg(borrowedFrom).arg(r.dEFit, 0, 'f', 4).arg(r.frames)
                          .arg(r.dEWinnow, 0, 'f', 4);
    if (r.look.mono) s += QStringLiteral(", monochrome");
    if (borrowedFrom.isEmpty() && r.frames < kGoodFrames)
        s += QString(". Few frames: %1+ fit better").arg(kGoodFrames);
    return s;
}

} // namespace

Outcome RunGroup(const Group &g, const Progress &progress, const Aborted &aborted,
                 const QAtomicInt *abort)
{
    Outcome o;
    const int total = std::min<int>(kMaxFrames, int(g.usable.size())) + 1;
    QStringList used;
    std::vector<Frame> frames = PrepareSome(RoundRobin(g.usable), kMaxFrames, progress,
                                            aborted, abort, o.skipped, used, 0, total);
    if (aborted && aborted()) { o.line = QStringLiteral("Stopped."); return o; }
    if (int(frames.size()) < kMinFrames) {
        o.line = QString("Only %1 of %2 frames usable (%3 needed)")
                     .arg(frames.size()).arg(g.usable.size()).arg(kMinFrames);
        return o;
    }
    if (progress) progress(total - 1, total, QStringLiteral("Fitting"));
    o.result = FitGroup(frames, StyleName(g), aborted, [&](const QString &stage) {
        if (progress) progress(total - 1, total, stage);
    });
    if (!o.result.ok) { o.line = o.result.message; return o; }
    QString err;
    if (!Write(g, o.result, used, QString(), o.dcpPath, err)) { o.line = err; return o; }
    o.ok = true;
    o.line = ResultLine(o.result, QString());
    if (progress) progress(total, total, QString());
    return o;
}

QStringList DonorsFor(const QString &style, const QString &exceptModel)
{
    const QString root = CameraProfileStore::cameraMatchRoot();
    if (root.isEmpty()) return {};
    QList<QPair<int, QString>> found;
    const QStringList files = QDir(root).entryList({QStringLiteral("*.json")}, QDir::Files);
    for (const QString &f : files) {
        const QString path = root + QLatin1Char('/') + f;
        QFile jf(path);
        if (!jf.open(QIODevice::ReadOnly)) continue;
        const QJsonObject o = QJsonDocument::fromJson(jf.readAll()).object();
        if (o.value("style").toString() != style) continue;
        if (o.value("body").toString() == exceptModel) continue;
        if (o.contains("borrowedFrom")) continue;       // never borrow a borrowing
        found << qMakePair(o.value("frames").toInt(), path);
    }
    std::sort(found.begin(), found.end(),
              [](const auto &a, const auto &b) { return a.first > b.first; });
    QStringList out;
    for (const auto &p : found) out << p.second;
    return out;
}

Outcome Borrow(const Group &g, const QString &donorJson, const Progress &progress,
               const Aborted &aborted, const QAtomicInt *abort)
{
    Outcome o;
    QFile jf(donorJson);
    if (!jf.open(QIODevice::ReadOnly)) { o.line = QStringLiteral("Cannot read the donor fit."); return o; }
    const QJsonObject dj = QJsonDocument::fromJson(jf.readAll()).object();
    QString dcp = donorJson;
    dcp.chop(5);
    dcp += QStringLiteral(".dcp");
    Dcp::Profile donor;
    QString err;
    if (!Dcp::parseFile(dcp, donor, &err)) { o.line = err; return o; }
    double m[3][3];
    const QJsonArray ma = dj.value("matrixProPhoto").toArray();
    for (int i = 0; i < 9; ++i) m[i / 3][i % 3] = ma.size() == 9 ? ma.at(i).toDouble()
                                                                : (i % 4 == 0 ? 1.0 : 0.0);
    const Look look = LookFromProfile(donor, m);
    const QString donorBody = dj.value("body").toString();

    /* This body's own frames: the base to compose onto, and the honest score. */
    const int total = int(g.usable.size()) + 1;
    QStringList used;
    std::vector<Frame> frames = PrepareSome(RoundRobin(g.usable), kMaxFrames, progress,
                                            aborted, abort, o.skipped, used, 0, total);
    if (frames.empty()) {
        o.line = QStringLiteral("No frame of this body could be developed to borrow onto.");
        return o;
    }
    GroupResult &r = o.result;
    r.look = look;
    r.profile = MakeProfile(*frames.front().base, look, StyleName(g));
    r.frames = int(frames.size());
    for (const Frame &f : frames) r.blocks += int(f.blocks.size());
    if (progress) progress(total - 1, total, QStringLiteral("Scoring"));
    const std::vector<FrameScore> base = Score(frames, nullptr);
    r.dEWinnow = MeanDE(base);
    r.dCWinnow = MeanDC(base);
    r.perFrame = Score(frames, r.profile);
    r.dEFit = MeanDE(r.perFrame);
    r.dCFit = MeanDC(r.perFrame);
    r.ok = true;
    if (!Write(g, r, used, donorBody, o.dcpPath, err)) { o.line = err; return o; }
    o.ok = true;
    o.line = ResultLine(r, donorBody);
    if (progress) progress(total, total, QString());
    return o;
}

} // namespace CameraMatch
