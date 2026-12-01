#include "Utilities/inference/roremfill.h"
#include "Utilities/inference/inferencesession.h"
#include "Utilities/modelstore.h"
#include "Develop/fillspot.h"
#include "Utilities/popup.h"
#include "Main/global.h"

#include <QCryptographicHash>
#include <QDataStream>
#include <QDateTime>
#include <QDir>
#include <QElapsedTimer>
#include <QFile>
#include <QFileInfo>
#include <QStandardPaths>
#include <QHash>
#include <QMetaObject>
#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstring>
#include <map>
#include <memory>
#include <mutex>

#include "opencv2/core.hpp"
#include "opencv2/imgproc.hpp"

/*
    Inpaint's Fast and Best engines (RORem). See the header; the numbers are greycard's
    remove.rs constants.
*/

namespace RoremFill {
namespace {

constexpr int    kMax = 1024;
constexpr int    kFactor = 4;            // the most a window is taken down (scale.rs)
constexpr float  kScale = 0.13025f;      // SDXL's VAE latent scale
constexpr int    kEulerSteps = 25;
constexpr int    kLcmSteps = 4;
constexpr double kStrength = 0.99;
constexpr int    kTrain = 1000;
constexpr int    kLcmOriginal = 50;
constexpr double kLcmTimeScale = 10.0;
constexpr double kLcmSigmaData = 0.5;
constexpr int    kMargin = 32;           // fill.rs MARGIN
constexpr int    kStep = 8;
constexpr int    kRing = 24;
constexpr int    kLowpass = 8;
constexpr double kSpread = 0.1;
constexpr int    kSamples = 16;
constexpr float  kCorrelation = 0.5f;
constexpr float  kFlat = 0.005f;
constexpr int    kBlock = 8;
constexpr size_t kPrompt = size_t(77) * 2048, kPooled = 1280;

std::vector<double> alphasCumprod()
{
    std::vector<double> acp(kTrain);
    const double b0 = std::sqrt(0.00085), b1 = std::sqrt(0.012);
    double prod = 1.0;
    for (int i = 0; i < kTrain; ++i) {
        const double b = b0 + (b1 - b0) * i / double(kTrain - 1);
        prod *= 1.0 - b * b;
        acp[i] = prod;
    }
    return acp;
}

/* IEEE half to float (the prompt files are raw little-endian fp16). */
float halfToFloat(uint16_t h)
{
    const uint32_t sign = uint32_t(h & 0x8000) << 16;
    uint32_t exp = (h >> 10) & 0x1f, man = h & 0x3ff, bits;
    if (exp == 0) {
        if (man == 0) bits = sign;
        else {
            exp = 127 - 15 + 1;
            while (!(man & 0x400)) { man <<= 1; --exp; }
            bits = sign | (exp << 23) | ((man & 0x3ff) << 13);
        }
    }
    else if (exp == 31) bits = sign | 0x7f800000u | (man << 13);
    else bits = sign | ((exp - 15 + 127) << 23) | (man << 13);
    float f;
    std::memcpy(&f, &bits, 4);
    return f;
}

bool readF16(const QString &path, size_t n, std::vector<float> &out)
{
    QFile f(path);
    if (!f.open(QIODevice::ReadOnly)) return false;
    const QByteArray b = f.readAll();
    if (size_t(b.size()) != 2 * n) return false;
    out.resize(n);
    const uchar *p = reinterpret_cast<const uchar *>(b.constData());
    for (size_t i = 0; i < n; ++i) out[i] = halfToFloat(uint16_t(p[2 * i] | p[2 * i + 1] << 8));
    return true;
}

int mirror(int i, int len)
{
    if (i < len) return i;
    if (len < 2) return 0;
    const int period = 2 * (len - 1);
    const int k = i % period;
    return k < len ? k : period - k;
}

/* ---- held sessions --------------------------------------------------------- */

struct Held {
    QString path;
    std::unique_ptr<InferenceSession> s;
    InferenceSession *open(const QString &p)
    {
        if (p.isEmpty()) return nullptr;
        if (path != p || !s) {
            s.reset();
            path = p;
            QElapsedTimer t; t.start();
            s = std::make_unique<InferenceSession>(p, InferenceDevice::CPU);
            if (G::isLogger || G::isFlowLogger)
                G::log("RoremFill", QString("opened %1 in %2 s")
                       .arg(p.section('/', -1)).arg(t.elapsed() / 1000.0, 0, 'f', 1));
        }
        return s->IsLoaded() ? s.get() : nullptr;
    }
};

std::mutex gMutex;
Held gUnet, gEnc, gDec;

/* Cancel (see the header): the epoch, and the run in progress for running(). Starts
   at 1 so a job stamped 0 is never stale. */
std::atomic<quint64> gEpoch{1};
std::mutex gRunMutex;
QString gRunPath, gRunJson;             // empty: no run (gRunMutex)
/* This render thread's last apply was cancelled (takeCancelled). */
thread_local bool tCancelled = false;
std::vector<float> gPromptEmb, gPooled, gTimeIds;

/* ---- what stays loaded --------------------------------------------------------- */

enum class Resident { None, Unet, UnetDecoder, All };
std::atomic<quint64> gMachineMB{0};

/* greycard's tiers (remove.rs RESIDENT_*): bounds 15 / 23 / 30 GiB. */
Resident resident()
{
    const QByteArray env = qgetenv("WINNOW_FILL_RESIDENT").toLower();
    if (env == "none") return Resident::None;
    if (env == "unet") return Resident::Unet;
    if (env == "decoder") return Resident::UnetDecoder;
    if (env == "all") return Resident::All;
    const double gib = gMachineMB.load() / 1024.0;
    if (gib <= 0.0 || gib < 15.0) return Resident::None;
    if (gib < 23.0) return Resident::Unet;
    if (gib < 30.0) return Resident::UnetDecoder;
    return Resident::All;
}

/* After a fill: let go of what this machine's tier does not keep. gMutex held. */
void trim()
{
    const Resident r = resident();
    if (r != Resident::All) gEnc = Held();
    if (r == Resident::None || r == Resident::Unet) gDec = Held();
    if (r == Resident::None) gUnet = Held();
}

/* ---- kept fills -------------------------------------------------------------- */

struct Kept {
    /* The window as fractions of the frame, the fill at its run size (rw x rh RGB 0..1),
       and the detail it was made at (run px per frame px). */
    double fx0 = 0, fy0 = 0, fx1 = 0, fy1 = 0;
    int rw = 0, rh = 0;
    double detail = 0.0;
    std::vector<float> rgb;
};
std::map<QString, Kept> gKept;          // key: path | paramsJson (it names the engine)
constexpr size_t kKeptCapacity = 24;

/* ---- kept fills on disk ---------------------------------------------------------
   One file per fill: "WFIL", the format, the window's fractions, the detail, the run
   size, then the fill as 16-bit RGB. The name hashes the source file's path, size and
   date and the spot's paramsJson, so a changed original never finds an old fill. */
constexpr quint32 kFileMagic = 0x4c494657;     // "WFIL" little-endian
constexpr quint32 kFileFormat = 1;
constexpr int     kFilesCapacity = 400;        // oldest removed past this

QString diskName(const QString &cachePath, const QString &paramsJson)
{
    const QFileInfo fi(cachePath);
    const QByteArray id = (cachePath + '|' + QString::number(fi.size()) + '|'
                           + QString::number(fi.lastModified().toMSecsSinceEpoch()) + '|'
                           + paramsJson + '|' + QString::number(kFileFormat)).toUtf8();
    return QString::fromLatin1(QCryptographicHash::hash(id, QCryptographicHash::Sha1)
                               .toHex()) + ".wfill";
}

bool readKept(const QString &cachePath, const QString &paramsJson, Kept &k)
{
    if (cachePath.isEmpty()) return false;
    QFile f(fillsDir() + '/' + diskName(cachePath, paramsJson));
    if (!f.open(QIODevice::ReadOnly)) return false;
    QDataStream in(&f);
    in.setByteOrder(QDataStream::LittleEndian);
    quint32 magic = 0, format = 0;
    qint32 rw = 0, rh = 0;
    in >> magic >> format >> k.fx0 >> k.fy0 >> k.fx1 >> k.fy1 >> k.detail >> rw >> rh;
    if (in.status() != QDataStream::Ok || magic != kFileMagic || format != kFileFormat
        || rw < 1 || rh < 1 || rw > 4 * kMax || rh > 4 * kMax)
        return false;
    const size_t n = size_t(rw) * rh * 3;
    const QByteArray b = f.read(qint64(n * 2));
    if (size_t(b.size()) != n * 2) return false;
    k.rw = rw;  k.rh = rh;
    k.rgb.resize(n);
    const uchar *p = reinterpret_cast<const uchar *>(b.constData());
    for (size_t i = 0; i < n; ++i) k.rgb[i] = (p[2 * i] | p[2 * i + 1] << 8) / 65535.0f;
    f.close();
    f.open(QIODevice::ReadWrite);                // touch: the prune keeps recent fills
    f.setFileTime(QDateTime::currentDateTime(), QFileDevice::FileModificationTime);
    return true;
}

void writeKept(const QString &cachePath, const QString &paramsJson, const Kept &k)
{
    if (cachePath.isEmpty()) return;
    QDir dir(fillsDir());
    if (!dir.mkpath(".")) return;
    QFile f(dir.filePath(diskName(cachePath, paramsJson)));
    if (!f.open(QIODevice::WriteOnly)) return;
    QDataStream out(&f);
    out.setByteOrder(QDataStream::LittleEndian);
    out << kFileMagic << kFileFormat << k.fx0 << k.fy0 << k.fx1 << k.fy1 << k.detail
        << qint32(k.rw) << qint32(k.rh);
    QByteArray b(qsizetype(k.rgb.size() * 2), Qt::Uninitialized);
    uchar *p = reinterpret_cast<uchar *>(b.data());
    for (size_t i = 0; i < k.rgb.size(); ++i) {
        const int v = int(std::lround(std::clamp(k.rgb[i], 0.0f, 1.0f) * 65535.0f));
        p[2 * i] = uchar(v & 0xff);
        p[2 * i + 1] = uchar(v >> 8);
    }
    f.write(b);
    f.close();
    const QFileInfoList all = dir.entryInfoList({"*.wfill"}, QDir::Files, QDir::Time);
    for (int i = kFilesCapacity; i < all.size(); ++i) QFile::remove(all.at(i).filePath());
}

void progress(const QString &text, int done, int of)
{
    if (!G::popup) return;
    QMetaObject::invokeMethod(G::popup, [text, done, of] {
        if (done == 0) {
            G::popup->setProgressVisible(true);
            G::popup->setProgressMax(std::max(1, of));
            G::popup->setProgress(0);
            G::popup->showPopupNow(text, 0, true, 1.0);
        }
        else G::popup->setProgress(done);
    }, Qt::QueuedConnection);
}

void progressDone(bool cancelled)
{
    if (!G::popup) return;
    /* Queued behind the run's own progress posts, so a cancel's note is not wiped by a
       step that landed after Esc. */
    QMetaObject::invokeMethod(G::popup, [cancelled] {
        G::popup->setProgressVisible(false);
        if (cancelled) G::popup->showPopup("Inpaint cancelled", 1500);
        else G::popup->reset();
    }, Qt::QueuedConnection);
}

bool run1(InferenceSession *s, const char *in, const char *out, int c, int side,
          const std::vector<float> &data, std::vector<float> &result)
{
    Tensor t;
    t.type = ElemType::F16;
    t.shape = {1, c, side, side};
    t.data = data;
    std::vector<Tensor> o;
    if (!s->Run({in}, {t}, {out}, o) || o.empty()) return false;
    result = std::move(o[0].data);
    return true;
}

/* One removal of a window (w x h RGB 0..1, the hole 0/1) at the square `size`: the
   fill, cut back to the window. */
bool generate(const std::vector<float> &image, const std::vector<uint8_t> &hole,
              int w, int h, int size, Steps st, uint64_t seed, quint64 jobEpoch,
              std::vector<float> &out, QString &why, bool &cancelled)
{
    /* Checked before every model call: a cancel stops the run at the next step. */
    cancelled = false;
    auto stop = [&] {
        if (isStale(jobEpoch, gEpoch.load())) cancelled = true;
        return cancelled;
    };
    if (stop()) return false;
    const QString s(size == 512 ? "512" : "1024");
    using M = ModelStore::Model;
    const M unetM = st == Steps::Lcm4 ? (size == 512 ? M::RoremLcmUnet512 : M::RoremLcmUnet1024)
                                      : (size == 512 ? M::RoremUnet512 : M::RoremUnet1024);
    InferenceSession *enc = gEnc.open(ModelStore::path(size == 512 ? M::RoremVaeEnc512
                                                                   : M::RoremVaeEnc1024));
    if (!enc) { why = "the VAE encoder did not load"; return false; }
    if (stop()) return false;

    /* Start and conditioning, mirrored to the square. */
    const std::vector<float> start = prefilled(image, hole, w, h);
    const size_t n = size_t(size) * size;
    std::vector<float> picture(3 * n), masked(3 * n);
    std::vector<uint8_t> square(n);
    for (int y = 0; y < size; ++y) {
        const int sy = mirror(y, h);
        for (int x = 0; x < size; ++x) {
            const size_t si = size_t(sy) * w + mirror(x, w), d = size_t(y) * size + x;
            const bool m = hole[si] != 0;
            square[d] = m;
            for (int c = 0; c < 3; ++c) {
                const float v = std::clamp(start[si * 3 + c], 0.0f, 1.0f) * 2.0f - 1.0f;
                const float o = std::clamp(image[si * 3 + c], 0.0f, 1.0f) * 2.0f - 1.0f;
                picture[c * n + d] = v;
                masked[c * n + d] = m ? 0.0f : o;
            }
        }
    }
    const int l = size / 8;
    const size_t ln = size_t(4) * l * l;
    const std::vector<float> lmask = latentMask(square, size);

    std::vector<float> imageLat, maskedLat;
    if (!run1(enc, "image", "latent", 3, size, picture, imageLat)
        || !run1(enc, "image", "latent", 3, size, masked, maskedLat)
        || imageLat.size() != ln || maskedLat.size() != ln) {
        why = "the VAE encoder failed";
        return false;
    }
    for (float &v : imageLat) v *= kScale;
    for (float &v : maskedLat) v *= kScale;

    if (stop()) return false;
    InferenceSession *unet = gUnet.open(ModelStore::path(unetM));
    if (!unet) { why = "the UNet did not load"; return false; }

    Tensor prompt, pooled, ids, ts, sample;
    prompt.type = pooled.type = ids.type = sample.type = ElemType::F16;
    prompt.shape = {1, 77, 2048};  prompt.data = gPromptEmb;
    pooled.shape = {1, int64_t(kPooled)};  pooled.data = gPooled;
    ids.shape = {1, 6};
    for (float v : gTimeIds) ids.data.push_back(v * float(size) / 1024.0f);
    ts.shape = {1};
    sample.shape = {1, 9, l, l};

    int calls = 0;
    const int of = st == Steps::Lcm4 ? int(lcmTimesteps(kLcmSteps, kStrength).size())
                                     : [] { std::vector<float> a, b;
                                            schedule(kEulerSteps, kStrength, a, b);
                                            return int(a.size()); }();
    progress(QString("Inpainting (%1) ...").arg(st == Steps::Lcm4 ? "Fast" : "Best"),
             0, of + 2);
    auto callUnet = [&](const std::vector<float> &x, float t, std::vector<float> &eps) {
        if (stop()) return false;
        sample.data.clear();
        sample.data.reserve(9 * size_t(l) * l);
        sample.data.insert(sample.data.end(), x.begin(), x.end());
        sample.data.insert(sample.data.end(), lmask.begin(), lmask.end());
        sample.data.insert(sample.data.end(), maskedLat.begin(), maskedLat.end());
        ts.data = {t};
        std::vector<Tensor> o;
        if (!unet->Run({"sample", "timestep", "encoder_hidden_states", "text_embeds",
                        "time_ids"}, {sample, ts, prompt, pooled, ids}, {"out_sample"}, o)
            || o.empty() || o[0].data.size() != ln)
            return false;
        eps = std::move(o[0].data);
        progress(QString(), ++calls, of + 2);
        return true;
    };

    const int noises = st == Steps::Lcm4 ? of : 1;
    const std::vector<float> noise = normals(size_t(noises) * ln, seed);
    std::vector<float> x(ln), eps;
    if (st == Steps::Euler25) {
        std::vector<float> tsv, sig;
        schedule(kEulerSteps, kStrength, tsv, sig);
        for (size_t k = 0; k < ln; ++k) x[k] = imageLat[k] + noise[k] * sig[0];
        for (size_t i = 0; i < tsv.size(); ++i) {
            const float sc = 1.0f / std::sqrt(sig[i] * sig[i] + 1.0f);
            std::vector<float> input(ln);
            for (size_t k = 0; k < ln; ++k) input[k] = x[k] * sc;
            if (!callUnet(input, tsv[i], eps)) {
                if (!cancelled) why = "the UNet failed";
                return false;
            }
            const float dt = sig[i + 1] - sig[i];
            for (size_t k = 0; k < ln; ++k) x[k] += dt * eps[k];
        }
    }
    else {
        const std::vector<int> tsv = lcmTimesteps(kLcmSteps, kStrength);
        static const std::vector<double> acp = alphasCumprod();
        const double a0 = acp[tsv[0]];
        for (size_t k = 0; k < ln; ++k)
            x[k] = float(std::sqrt(a0)) * imageLat[k] + float(std::sqrt(1.0 - a0)) * noise[k];
        for (size_t i = 0; i < tsv.size(); ++i) {
            if (!callUnet(x, float(tsv[i]), eps)) {
                if (!cancelled) why = "the UNet failed";
                return false;
            }
            const double a = acp[tsv[i]];
            const double t = tsv[i] * kLcmTimeScale, sd2 = kLcmSigmaData * kLcmSigmaData;
            const float cSkip = float(sd2 / (t * t + sd2));
            const float cOut = float(t / std::sqrt(t * t + sd2));
            const float sa = float(std::sqrt(a)), sb = float(std::sqrt(1.0 - a));
            const bool more = i + 1 < tsv.size();
            const double an = more ? acp[tsv[i + 1]] : 0.0;
            const float *fresh = more ? noise.data() + (i + 1) * ln : nullptr;
            for (size_t k = 0; k < ln; ++k) {
                const float x0 = (x[k] - sb * eps[k]) / sa;
                const float den = cOut * x0 + cSkip * x[k];
                x[k] = fresh ? float(std::sqrt(an)) * den + float(std::sqrt(1.0 - an)) * fresh[k]
                             : den;
            }
        }
    }
    for (float v : x)
        if (!std::isfinite(v)) { why = "the latents are not finite"; return false; }
    for (float &v : x) v /= kScale;

    if (stop()) return false;
    InferenceSession *dec = gDec.open(ModelStore::path(size == 512 ? M::RoremVaeDec512
                                                                   : M::RoremVaeDec1024));
    if (!dec) { why = "the VAE decoder did not load"; return false; }
    if (stop()) return false;
    std::vector<float> planes;
    if (!run1(dec, "latent", "image", 4, l, x, planes) || planes.size() != 3 * n) {
        why = "the VAE decoder failed";
        return false;
    }
    progress(QString(), of + 2, of + 2);
    out.resize(size_t(w) * h * 3);
    for (int y = 0; y < h; ++y)
        for (int xx = 0; xx < w; ++xx)
            for (int c = 0; c < 3; ++c)
                out[(size_t(y) * w + xx) * 3 + c] =
                    std::clamp((planes[c * n + size_t(y) * size + xx] + 1.0f) * 0.5f, 0.0f, 1.0f);
    return plausible(image, hole, out, w, h, &why);
}

/* The window's RGB 0..1 from an ARGB32 frame. */
std::vector<float> cutRgb(const QImage &img, const QRect &r)
{
    std::vector<float> v(size_t(r.width()) * r.height() * 3);
    for (int y = 0; y < r.height(); ++y) {
        const QRgb *row = reinterpret_cast<const QRgb *>(img.constScanLine(r.y() + y)) + r.x();
        for (int x = 0; x < r.width(); ++x) {
            float *o = v.data() + (size_t(y) * r.width() + x) * 3;
            o[0] = qRed(row[x]) / 255.0f;
            o[1] = qGreen(row[x]) / 255.0f;
            o[2] = qBlue(row[x]) / 255.0f;
        }
    }
    return v;
}

std::vector<float> resized(const std::vector<float> &rgb, int w, int h, int ow, int oh)
{
    if (w == ow && h == oh) return rgb;
    cv::Mat src(h, w, CV_32FC3, const_cast<float *>(rgb.data())), dst;
    cv::resize(src, dst, cv::Size(ow, oh), 0, 0, ow < w ? cv::INTER_AREA : cv::INTER_CUBIC);
    return std::vector<float>(dst.ptr<float>(), dst.ptr<float>() + size_t(ow) * oh * 3);
}

std::vector<uint8_t> resizedHole(const std::vector<uint8_t> &hole, int w, int h, int ow, int oh)
{
    if (w == ow && h == oh) return hole;
    cv::Mat src(h, w, CV_8U, const_cast<uint8_t *>(hole.data())), f, dst;
    src.convertTo(f, CV_32F);
    cv::resize(f, dst, cv::Size(ow, oh), 0, 0, cv::INTER_AREA);
    std::vector<uint8_t> out(size_t(ow) * oh);
    for (int y = 0; y < oh; ++y)
        for (int x = 0; x < ow; ++x) out[size_t(y) * ow + x] = dst.at<float>(y, x) > 0.0f;
    return out;
}

} // namespace

/* ---- public ---------------------------------------------------------------------- */

QVector<ModelStore::Model> models()
{
    using M = ModelStore::Model;
    return {M::RoremUnet512, M::RoremUnet1024, M::RoremUnetData, M::RoremVaeEnc512,
            M::RoremVaeEnc1024, M::RoremVaeDec512, M::RoremVaeDec1024,
            M::RoremPromptEmbeds, M::RoremTextEmbeds, M::RoremTimeIds,
            M::RoremLcmUnet512, M::RoremLcmUnet1024, M::RoremLoraData};
}

bool canRun()
{
    return InferenceSession::BackendCompiledIn();
}

bool isAvailable()
{
    return canRun() && ModelStore::isAvailable(models());
}

Steps steps(int engine)
{
    return engine == FillSpotGeom::Best ? Steps::Euler25 : Steps::Lcm4;
}

void setMachineMemoryMB(quint64 mb)
{
    gMachineMB = mb;
}

QString fillsDir()
{
    return QStandardPaths::writableLocation(QStandardPaths::CacheLocation) + "/Fills";
}

void release()
{
    std::lock_guard<std::mutex> lock(gMutex);
    gUnet = Held();
    gEnc = Held();
    gDec = Held();
}

quint64 epoch()
{
    return gEpoch.load();
}

void cancel()
{
    gEpoch.fetch_add(1);
}

bool running(QString *cachePath, QString *paramsJson)
{
    std::lock_guard<std::mutex> lock(gRunMutex);
    if (gRunPath.isEmpty()) return false;
    if (cachePath) *cachePath = gRunPath;
    if (paramsJson) *paramsJson = gRunJson;
    return true;
}

bool takeCancelled()
{
    const bool was = tCancelled;
    tCancelled = false;
    return was;
}

bool isStale(quint64 jobEpoch, quint64 current)
{
    return jobEpoch != 0 && jobEpoch < current;
}

Result apply(QImage &img, const FillSpot &spot, const QString &cachePath, quint64 jobEpoch)
{
    if (!spot.enabled || img.isNull()) return Result::Declined;
    const FillSpotGeom::Parsed p = FillSpotGeom::parse(spot.paramsJson);
    if (p.kind != FillSpotGeom::Object || !FillSpotGeom::isGenerative(p.engine)
        || !p.valid())
        return Result::Declined;
    if (!isAvailable()) {
        G::issueDedup("Warning", "Inpaint Fast/Best: the model files are not all "
                      "downloaded (filled with Patch)", "RoremFill::apply");
        return Result::Declined;
    }
    std::lock_guard<std::mutex> lock(gMutex);
    if (img.format() != QImage::Format_ARGB32 && img.format() != QImage::Format_RGB32)
        img = img.convertToFormat(QImage::Format_ARGB32);
    const int W = img.width(), H = img.height();

    /* The hole at this render's size, and its window. */
    FillSpotGeom::Coverage cov;
    FillSpotGeom::rasterize(p, W, H, cov);
    if (cov.empty()) return Result::Declined;
    const QRect holeBox(QPoint(cov.bx0, cov.by0), QPoint(cov.bx1, cov.by1));
    /* The box with a pixel of known picture round it: depth() counts past its edge as
       neither, and a hole that fills its own box would have no known side at all. */
    const int bw = holeBox.width() + 2, bh = holeBox.height() + 2;
    std::vector<uint8_t> boxHole(size_t(bw) * bh, 0);
    for (int y = 0; y < holeBox.height(); ++y)
        for (int x = 0; x < holeBox.width(); ++x)
            boxHole[size_t(y + 1) * bw + x + 1] =
                cov.at(holeBox.x() + x, holeBox.y() + y) > 0.0f;
    const float d = depth(boxHole, bw, bh);
    const QRect win = window(holeBox, d, W, H);
    const int ww = win.width(), wh = win.height();
    const int longer = std::max(ww, wh);
    if (longer > kFactor * kMax) {
        G::issueDedup("Warning", QString("Inpaint Fast/Best: a window of %1 x %2 is past "
                      "four times 1024; filled with Patch")
                      .arg(ww).arg(wh), "RoremFill::apply", -1, cachePath);
        return Result::Declined;
    }
    std::vector<uint8_t> hole(size_t(ww) * wh);
    for (int y = 0; y < wh; ++y)
        for (int x = 0; x < ww; ++x)
            hole[size_t(y) * ww + x] = cov.at(win.x() + x, win.y() + y) > 0.0f;

    /* The run's size: the window taken down to 1024 on its longer side. */
    const double take = longer > kMax ? double(kMax) / longer : 1.0;
    const int rw = std::max(8, int(std::lround(ww * take)));
    const int rh = std::max(8, int(std::lround(wh * take)));
    const int size = std::max(rw, rh) <= 512 ? 512 : 1024;
    const Steps st = steps(p.engine);
    const QString key = cachePath + '|' + spot.paramsJson;

    /* Kept (in memory, then on disk), or made now. */
    auto it = gKept.find(key);
    const double want = double(rw) / W;      // run px per frame px
    if (it == gKept.end() || it->second.detail < want * 0.9) {
        Kept k;
        if (readKept(cachePath, spot.paramsJson, k) && k.detail >= want * 0.9) {
            if (gKept.size() >= kKeptCapacity) gKept.clear();
            it = gKept.insert_or_assign(key, std::move(k)).first;
        }
    }
    if (it == gKept.end() || it->second.detail < want * 0.9) {
        /* Built before a cancel: start no run (see the header). A KEPT fill above is
           still pasted -- it costs nothing, and dropping it would flash an earlier,
           finished inpaint out of the frame. */
        if (isStale(jobEpoch, gEpoch.load())) {
            tCancelled = true;
            return Result::Cancelled;
        }
        if (gPromptEmb.empty()) {
            using M = ModelStore::Model;
            if (!readF16(ModelStore::path(M::RoremPromptEmbeds), kPrompt, gPromptEmb)
                || !readF16(ModelStore::path(M::RoremTextEmbeds), kPooled, gPooled)
                || !readF16(ModelStore::path(M::RoremTimeIds), 6, gTimeIds)) {
                gPromptEmb.clear();
                G::issueDedup("Error", "Inpaint Fast/Best: the prompt files did not read",
                              "RoremFill::apply");
                return Result::Declined;
            }
        }
        std::vector<float> small = resized(cutRgb(img, win), ww, wh, rw, rh);
        std::vector<uint8_t> smallHole = resizedHole(hole, ww, wh, rw, rh);
        QElapsedTimer t; t.start();
        std::vector<float> fill;
        QString why;
        const uint64_t seed = uint64_t(qHash(spot.paramsJson)) << 32 ^ 0x5eedULL;
        bool cancelled = false;
        {
            std::lock_guard<std::mutex> runLock(gRunMutex);
            gRunPath = cachePath;
            gRunJson = spot.paramsJson;
        }
        const bool ok = generate(small, smallHole, rw, rh, size, st, seed, jobEpoch, fill,
                                 why, cancelled);
        {
            std::lock_guard<std::mutex> runLock(gRunMutex);
            gRunPath.clear();
            gRunJson.clear();
        }
        trim();
        progressDone(cancelled);
        if (cancelled) {
            tCancelled = true;
            G::log("RoremFill::apply", QString("cancelled after %1 s")
                   .arg(t.elapsed() / 1000.0, 0, 'f', 1));
            return Result::Cancelled;
        }
        if (!ok) {
            G::issueDedup("Warning", "Inpaint Fast/Best: " + why + " (filled with Patch)",
                          "RoremFill::apply", -1, cachePath);
            return Result::Declined;
        }
        G::log("RoremFill::apply", QString("a window of %1x%2 run at %3x%4 in a %5 square, "
               "%6, %7 s").arg(ww).arg(wh).arg(rw).arg(rh).arg(size)
               .arg(st == Steps::Lcm4 ? "LCM 4" : "Euler 25")
               .arg(t.elapsed() / 1000.0, 0, 'f', 1));
        if (gKept.size() >= kKeptCapacity) gKept.clear();
        Kept k;
        k.fx0 = double(win.x()) / W;  k.fy0 = double(win.y()) / H;
        k.fx1 = double(win.x() + ww) / W;  k.fy1 = double(win.y() + wh) / H;
        k.rw = rw;  k.rh = rh;  k.detail = want;  k.rgb = std::move(fill);
        writeKept(cachePath, spot.paramsJson, k);
        it = gKept.insert_or_assign(key, std::move(k)).first;
    }

    /* Paste: the kept fill over the kept window at this size, leveled to its pixels. */
    const Kept &k = it->second;
    const QRect at(QPoint(int(std::lround(k.fx0 * W)), int(std::lround(k.fy0 * H))),
                   QPoint(int(std::lround(k.fx1 * W)) - 1, int(std::lround(k.fy1 * H)) - 1));
    const QRect r = at.intersected(QRect(0, 0, W, H));
    if (r.width() < 2 || r.height() < 2) return Result::Declined;
    const std::vector<float> here = cutRgb(img, r);
    std::vector<uint8_t> hh(size_t(r.width()) * r.height());
    for (int y = 0; y < r.height(); ++y)
        for (int x = 0; x < r.width(); ++x)
            hh[size_t(y) * r.width() + x] = cov.at(r.x() + x, r.y() + y) > 0.0f;
    std::vector<float> fill = resized(k.rgb, k.rw, k.rh, at.width(), at.height());
    if (r != at) {      // the frame cut the kept window: take the part inside
        std::vector<float> part(size_t(r.width()) * r.height() * 3);
        for (int y = 0; y < r.height(); ++y)
            std::memcpy(part.data() + size_t(y) * r.width() * 3,
                        fill.data() + (size_t(y + r.y() - at.y()) * at.width()
                                       + (r.x() - at.x())) * 3,
                        size_t(r.width()) * 3 * sizeof(float));
        fill.swap(part);
    }
    const double up = double(r.width()) / std::max(1, k.rw);
    const Level lv = level(here, hh, fill, r.width(), r.height(),
                           std::max(4, int(std::lround(kRing * up))),
                           std::max(2, int(std::lround(kLowpass * up))));

    /* The weight: the hole, feathered outward by a little (the model's answer runs on
       past it in the window, and a hard paste would show the VAE's softness as a
       step). */
    cv::Mat wt(r.height(), r.width(), CV_32F);
    for (int y = 0; y < r.height(); ++y)
        for (int x = 0; x < r.width(); ++x) wt.at<float>(y, x) = hh[size_t(y) * r.width() + x];
    const int fe = std::max(1, int(std::lround(2.0 * up)));
    cv::Mat grown;
    cv::dilate(wt, grown, cv::getStructuringElement(cv::MORPH_ELLIPSE,
                                                    {2 * fe + 1, 2 * fe + 1}));
    cv::GaussianBlur(grown, grown, cv::Size(0, 0), fe);
    cv::max(grown, wt, wt);

    for (int y = 0; y < r.height(); ++y) {
        QRgb *row = reinterpret_cast<QRgb *>(img.scanLine(r.y() + y)) + r.x();
        for (int x = 0; x < r.width(); ++x) {
            const float a = std::clamp(wt.at<float>(y, x), 0.0f, 1.0f);
            if (a <= 0.0f) continue;
            const size_t i = (size_t(y) * r.width() + x) * 3;
            int v[3];
            for (int c = 0; c < 3; ++c) {
                const float dv = std::clamp(fill[i + c] * lv.gain[c] + lv.offset[c], 0.0f, 1.0f);
                const float pv = here[i + c];
                v[c] = int(std::lround((pv + (dv - pv) * a) * 255.0f));
            }
            row[x] = qRgba(std::clamp(v[0], 0, 255), std::clamp(v[1], 0, 255),
                           std::clamp(v[2], 0, 255), qAlpha(row[x]));
        }
    }
    return Result::Filled;
}

/* ---- pure parts -------------------------------------------------------------- */

void schedule(int steps, double strength, std::vector<float> &timesteps,
              std::vector<float> &sigmas)
{
    const std::vector<double> acp = alphasCumprod();
    const int ratio = kTrain / steps;
    std::vector<int> all;
    for (int i = steps - 1; i >= 0; --i) all.push_back(i * ratio + 1);
    const int start = steps - std::min(steps, int(steps * strength));
    timesteps.clear();
    sigmas.clear();
    for (size_t i = start; i < all.size(); ++i) {
        timesteps.push_back(float(all[i]));
        sigmas.push_back(float(std::sqrt((1.0 - acp[all[i]]) / acp[all[i]])));
    }
    sigmas.push_back(0.0f);
}

std::vector<int> lcmTimesteps(int steps, double strength)
{
    const int k = kTrain / kLcmOriginal;
    std::vector<int> origin;
    for (int i = kLcmOriginal; i >= 1; --i) origin.push_back(i * k - 1);
    std::vector<int> all;
    for (int i = 0; i < steps; ++i) all.push_back(origin[size_t(i) * origin.size() / steps]);
    const int start = steps - std::min(steps, int(steps * strength));
    return std::vector<int>(all.begin() + start, all.end());
}

std::vector<float> normals(size_t n, uint64_t seed)
{
    uint64_t state = seed;
    auto next = [&state] {
        state += 0x9e3779b97f4a7c15ULL;
        uint64_t z = state;
        z = (z ^ (z >> 30)) * 0xbf58476d1ce4e5b9ULL;
        z = (z ^ (z >> 27)) * 0x94d049bb133111ebULL;
        z ^= z >> 31;
        return (double(z >> 11) + 0.5) / double(1ULL << 53);
    };
    std::vector<float> out(n);
    for (size_t i = 0; i < n; ++i) {
        const double u = next(), v = next();
        out[i] = float(std::sqrt(-2.0 * std::log(u)) * std::cos(2.0 * M_PI * v));
    }
    return out;
}

std::vector<float> latentMask(const std::vector<uint8_t> &hole, int size)
{
    const int l = size / 8;
    std::vector<float> out(size_t(l) * l, 0.0f);
    for (int by = 0; by < l; ++by)
        for (int bx = 0; bx < l; ++bx) {
            bool in = false;
            for (int y = by * 8; y < by * 8 + 8 && !in; ++y)
                for (int x = bx * 8; x < bx * 8 + 8; ++x)
                    if (hole[size_t(y) * size + x]) { in = true; break; }
            out[size_t(by) * l + bx] = in ? 1.0f : 0.0f;
        }
    return out;
}

QRect window(const QRect &holeBox, float depth, int frameW, int frameH)
{
    const int margin = std::max(kMargin,
                                std::min(std::max(holeBox.width(), holeBox.height()) / 2,
                                         int(std::ceil(2.0f * depth))));
    auto span = [margin](int start, int len, int frame, int &a, int &n) {
        start = std::min(start, frame);
        const int end = std::min(start + len, frame);
        a = std::max(0, start - margin);
        int b = std::min(end + margin, frame);
        const int want = std::min((b - a + kStep - 1) / kStep * kStep, frame);
        const int grow = want - (b - a);
        const int right = std::min(grow, frame - b);
        b += right;
        a -= grow - right;
        n = b - a;
    };
    int x, w, y, h;
    span(holeBox.x(), holeBox.width(), frameW, x, w);
    span(holeBox.y(), holeBox.height(), frameH, y, h);
    return QRect(x, y, w, h);
}

float depth(const std::vector<uint8_t> &hole, int w, int h)
{
    /* Chamfer 3-4 over two sweeps; outside the box counts as neither (fill.rs depth). */
    const uint32_t far = UINT32_MAX / 2;
    std::vector<uint32_t> d(size_t(w) * h);
    for (size_t i = 0; i < d.size(); ++i) d[i] = hole[i] ? far : 0;
    auto at = [&](int x, int y) -> uint32_t {
        if (x < 0 || y < 0 || x >= w || y >= h) return far;
        return d[size_t(y) * w + x];
    };
    for (int y = 0; y < h; ++y)
        for (int x = 0; x < w; ++x) {
            uint32_t &v = d[size_t(y) * w + x];
            if (!v) continue;
            v = std::min({v, at(x - 1, y) + 3, at(x, y - 1) + 3, at(x - 1, y - 1) + 4,
                          at(x + 1, y - 1) + 4});
        }
    uint32_t best = 0;
    for (int y = h - 1; y >= 0; --y)
        for (int x = w - 1; x >= 0; --x) {
            uint32_t &v = d[size_t(y) * w + x];
            if (!v) continue;
            v = std::min({v, at(x + 1, y) + 3, at(x, y + 1) + 3, at(x + 1, y + 1) + 4,
                          at(x - 1, y + 1) + 4});
            best = std::max(best, v);
        }
    return best >= far ? float(std::max(w, h)) : best / 3.0f;
}

std::vector<float> prefilled(const std::vector<float> &rgb, const std::vector<uint8_t> &hole,
                             int w, int h)
{
    /* Push: halve until one pixel, a coarse pixel the sum of the fine ones it covers and
       its weight held to 1. Pull: from the top down, each level's own colors where it
       knows them and the coarser level's, bilinear, where it does not (start.rs). */
    struct Lvl { int w, h; std::vector<double> c; std::vector<double> a; };
    std::vector<Lvl> levels;
    Lvl base{w, h, std::vector<double>(size_t(w) * h * 3), std::vector<double>(size_t(w) * h)};
    for (size_t i = 0; i < base.a.size(); ++i) {
        base.a[i] = hole[i] ? 0.0 : 1.0;
        for (int c = 0; c < 3; ++c) base.c[i * 3 + c] = rgb[i * 3 + c] * base.a[i];
    }
    levels.push_back(std::move(base));
    while (levels.back().w > 1 || levels.back().h > 1) {
        const Lvl &f = levels.back();
        Lvl n{(f.w + 1) / 2, (f.h + 1) / 2, {}, {}};
        n.c.assign(size_t(n.w) * n.h * 3, 0.0);
        n.a.assign(size_t(n.w) * n.h, 0.0);
        for (int y = 0; y < f.h; ++y)
            for (int x = 0; x < f.w; ++x) {
                const size_t s = size_t(y) * f.w + x, d = size_t(y / 2) * n.w + x / 2;
                n.a[d] += f.a[s];
                for (int c = 0; c < 3; ++c) n.c[d * 3 + c] += f.c[s * 3 + c];
            }
        for (size_t i = 0; i < n.a.size(); ++i)
            if (n.a[i] > 1.0) {
                for (int c = 0; c < 3; ++c) n.c[i * 3 + c] /= n.a[i];
                n.a[i] = 1.0;
            }
        levels.push_back(std::move(n));
    }
    const Lvl &top = levels.back();
    if (top.a[0] <= 0.0) return rgb;
    std::vector<double> full = {top.c[0] / top.a[0], top.c[1] / top.a[0], top.c[2] / top.a[0]};
    int fw = 1, fh = 1;
    for (int li = int(levels.size()) - 2; li >= 0; --li) {
        const Lvl &L = levels[li];
        auto tap = [](int x, int len, int &i0, int &i1, double &t) {
            double p = (x + 0.5) / 2.0 - 0.5;
            p = std::clamp(p, 0.0, double(len - 1));
            i0 = int(std::floor(p));
            i1 = std::min(i0 + 1, len - 1);
            t = p - i0;
        };
        std::vector<double> next(size_t(L.w) * L.h * 3);
        for (int y = 0; y < L.h; ++y) {
            int y0, y1; double ty;
            tap(y, fh, y0, y1, ty);
            for (int x = 0; x < L.w; ++x) {
                int x0, x1; double tx;
                tap(x, fw, x0, x1, tx);
                const size_t i = size_t(y) * L.w + x;
                const double a = L.a[i];
                for (int c = 0; c < 3; ++c) {
                    const double t0 = full[(size_t(y0) * fw + x0) * 3 + c] * (1 - tx)
                                    + full[(size_t(y0) * fw + x1) * 3 + c] * tx;
                    const double b0 = full[(size_t(y1) * fw + x0) * 3 + c] * (1 - tx)
                                    + full[(size_t(y1) * fw + x1) * 3 + c] * tx;
                    next[i * 3 + c] = L.c[i * 3 + c] + (1.0 - a) * (t0 * (1 - ty) + b0 * ty);
                }
            }
        }
        full.swap(next);
        fw = L.w;
        fh = L.h;
    }
    std::vector<float> out = rgb;
    for (size_t i = 0; i < hole.size(); ++i)
        if (hole[i])
            for (int c = 0; c < 3; ++c) out[i * 3 + c] = float(full[i * 3 + c]);
    return out;
}

Level level(const std::vector<float> &image, const std::vector<uint8_t> &hole,
            const std::vector<float> &decoded, int w, int h, int ring, int lowpass)
{
    Level lv;
    /* The ring: known pixels within `ring` of the hole, a square's reach. */
    cv::Mat hm(h, w, CV_8U);
    for (int y = 0; y < h; ++y)
        for (int x = 0; x < w; ++x) hm.at<uchar>(y, x) = hole[size_t(y) * w + x] ? 255 : 0;
    cv::Mat grown;
    cv::dilate(hm, grown, cv::getStructuringElement(cv::MORPH_RECT,
                                                    {2 * ring + 1, 2 * ring + 1}));
    cv::Mat ringM = grown & ~hm;
    const int n = cv::countNonZero(ringM);
    if (n == 0) return lv;

    /* Both box-blurred over the known pixels alone. */
    cv::Mat known = ~hm, kf;
    known.convertTo(kf, CV_32F, 1.0 / 255.0);
    auto blurKnown = [&](const std::vector<float> &rgb) {
        cv::Mat m(h, w, CV_32FC3, const_cast<float *>(rgb.data())), mk, s, cnt;
        std::vector<cv::Mat> ch(3);
        cv::split(m, ch);
        for (cv::Mat &c : ch) {
            cv::Mat cc = c.mul(kf);
            cv::boxFilter(cc, cc, CV_32F, {2 * lowpass + 1, 2 * lowpass + 1},
                          {-1, -1}, false, cv::BORDER_CONSTANT);
            c = cc;
        }
        cv::boxFilter(kf, cnt, CV_32F, {2 * lowpass + 1, 2 * lowpass + 1}, {-1, -1}, false,
                      cv::BORDER_CONSTANT);
        cnt = cv::max(cnt, 1e-6f);
        for (cv::Mat &c : ch) c = c / cnt;
        return ch;
    };
    const std::vector<cv::Mat> a = blurKnown(decoded), b = blurKnown(image);
    for (int c = 0; c < 3; ++c) {
        double sx = 0, sy = 0, sxx = 0, sxy = 0;
        for (int y = 0; y < h; ++y)
            for (int x = 0; x < w; ++x) {
                if (!ringM.at<uchar>(y, x)) continue;
                const double xv = a[c].at<float>(y, x), yv = b[c].at<float>(y, x);
                sx += xv; sy += yv; sxx += xv * xv; sxy += xv * yv;
            }
        const double k = n, mx = sx / k, my = sy / k, var = sxx / k - mx * mx;
        const bool wide = var >= kSpread * kSpread
                          && n >= kSamples * (2 * lowpass + 1) * (2 * lowpass + 1);
        double gain = wide ? (sxy / k - mx * my) / var : 1.0;
        if (gain < 0.9 || gain > 1.1) gain = 1.0;
        lv.gain[c] = float(gain);
        lv.offset[c] = float(my - gain * mx);
    }
    return lv;
}

bool plausible(const std::vector<float> &image, const std::vector<uint8_t> &hole,
               const std::vector<float> &decoded, int w, int h, QString *why)
{
    for (float v : decoded)
        if (!std::isfinite(v)) { if (why) *why = "the removal is not finite"; return false; }
    double off = 0, detail = 0;
    size_t n = 0, pairs = 0;
    const int bw = (w + kBlock - 1) / kBlock, bh = (h + kBlock - 1) / kBlock;
    struct B { double a[3] = {0, 0, 0}, b[3] = {0, 0, 0}; size_t count = 0; };
    std::vector<B> blocks(size_t(bw) * bh);
    auto p = [&](size_t i, int c) { return std::clamp(image[i * 3 + c], 0.0f, 1.0f); };
    for (int y = 0; y < h; ++y)
        for (int x = 0; x < w; ++x) {
            const size_t i = size_t(y) * w + x;
            if (hole[i]) continue;
            B &bl = blocks[size_t(y / kBlock) * bw + x / kBlock];
            ++bl.count;
            for (int c = 0; c < 3; ++c) {
                bl.a[c] += p(i, c);
                bl.b[c] += decoded[i * 3 + c];
                off += std::abs(p(i, c) - decoded[i * 3 + c]);
                if (x + 1 < w) { detail += std::abs(p(i, c) - p(i + 1, c)); ++pairs; }
                if (y + 1 < h) { detail += std::abs(p(i, c) - p(i + w, c)); ++pairs; }
            }
            n += 3;
        }
    const double meanOff = n ? off / n : 0.0, meanDetail = pairs ? detail / pairs : 0.0;
    if (meanOff > 0.02 + 2.0 * meanDetail) {
        if (why) *why = QString("the picture outside the hole came back as something else "
                                "(off by %1 on average, where its detail is %2)")
                            .arg(meanOff, 0, 'f', 3).arg(meanDetail, 0, 'f', 3);
        return false;
    }
    double s[3][5] = {};
    double k = 0;
    for (size_t j = 0; j < blocks.size(); ++j) {
        const B &bl = blocks[j];
        const int bx = int(j % bw) * kBlock, by = int(j / bw) * kBlock;
        const size_t area = size_t(std::min(w - bx, kBlock)) * std::min(h - by, kBlock);
        if (bl.count == 0 || 2 * bl.count < area) continue;
        k += 1;
        for (int c = 0; c < 3; ++c) {
            const double a = bl.a[c] / bl.count, b = bl.b[c] / bl.count;
            s[c][0] += a; s[c][1] += b; s[c][2] += a * a; s[c][3] += b * b; s[c][4] += a * b;
        }
    }
    double cv_ = 0, va = 0, vb = 0;
    if (k > 0)
        for (auto &q : s) {
            va += q[2] - q[0] * q[0] / k;
            vb += q[3] - q[1] * q[1] / k;
            cv_ += q[4] - q[0] * q[1] / k;
        }
    const bool flat = k < 2 || std::sqrt(std::max(0.0, va) / (3 * k)) < kFlat;
    if (!flat) {
        const double r = vb <= 1e-12 ? 0.0 : cv_ / std::sqrt(va * vb);
        if (std::isnan(r) || r < kCorrelation) {
            if (why) *why = QString("the picture outside the hole came back as something "
                                    "else (a correlation of %1 with it)").arg(r, 0, 'f', 3);
            return false;
        }
    }
    return true;
}

} // namespace RoremFill
