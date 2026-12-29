#ifndef SKYPAINT_H
#define SKYPAINT_H

/*
    PAINT MISSED SKY, the part between the Sky submask and the engine
    (Develop/skyfill.h): where the strokes are kept, and the finished coverage a painted
    Sky submask renders with.

    THE STROKES live in the Sky submask's own paramsJson, under "strokes", in the Brush
    tool's format -- so they are saved, turned with the photo, copied, and undone with the
    submask, and an unpainted Sky submask is stored exactly as before.

    THE COVERAGE is a SkyRef of its own: the photo's Sky mask with what the strokes found
    joined in. buildMaskBuffer samples it in place of the plain one, so the submask's
    Feather, Edge, Invert and op, the overlay, the render and an export all follow without
    knowing about painting. It belongs to one plain ref (`base`): when that is rebuilt or
    dropped, for whatever reason, the painted ones made from it stop matching.

    Header-only, no Q_OBJECT. Built on the GUI thread (MW::ensureSkyFill); componentRef
    is also called by the render worker, so the store is mutex-guarded.
*/

#include "Develop/skymask.h"
#include "Develop/skyfill.h"
#include "Develop/brushstamp.h"
#include <QByteArray>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QList>

namespace SkyPaint {

using Ref = std::shared_ptr<const SkyMask::SkyRef>;

inline QJsonArray strokesOf(const QString &paramsJson)
{
    if (paramsJson.isEmpty()) return {};
    return QJsonDocument::fromJson(paramsJson.toUtf8()).object().value("strokes").toArray();
}

inline bool hasStrokes(const QString &paramsJson) { return !strokesOf(paramsJson).isEmpty(); }

/* paramsJson with these strokes. None = the key is gone, so taking the last stroke back
   leaves the submask as it was before painting. */
inline QString withStrokes(const QString &paramsJson, const QJsonArray &strokes)
{
    QJsonObject o = QJsonDocument::fromJson(paramsJson.toUtf8()).object();
    if (strokes.isEmpty()) o.remove("strokes");
    else                   o["strokes"] = strokes;
    if (o.isEmpty()) return QString();
    return QString::fromUtf8(QJsonDocument(o).toJson(QJsonDocument::Compact));
}

inline QString keyOf(const QString &path, const QJsonArray &strokes)
{
    return path + "|" + QString::fromUtf8(QJsonDocument(strokes)
                                              .toJson(QJsonDocument::Compact));
}

/* ---- The store: the painted refs last used, newest last. An Undo or Redo finds its
        ref here instead of recomputing. ~11 MB each. ---- */

struct Entry { QString key; Ref base, ref; };
inline constexpr int kKept = 10;
inline QMutex &mutex() { static QMutex m; return m; }
inline QList<Entry> &store() { static QList<Entry> s; return s; }

inline Ref get(const QString &key, const Ref &base)
{
    QMutexLocker lk(&mutex());
    for (int i = int(store().size()) - 1; i >= 0; --i) {
        if (store().at(i).key != key) continue;
        if (store().at(i).base != base) { store().removeAt(i); continue; }
        store().append(store().takeAt(i));
        return store().last().ref;
    }
    return nullptr;
}

inline void put(const QString &key, const Ref &base, const Ref &ref)
{
    QMutexLocker lk(&mutex());
    store().append({key, base, ref});
    while (store().size() > kKept) store().removeFirst();
}

/* The coverage a Sky submask renders with: painted if it has strokes. *ready is cleared
   (never set) when the painted one is not built yet; the plain mask stands in. */
inline Ref componentRef(const QString &path, const QString &paramsJson, bool *ready = nullptr)
{
    const Ref base = SkyMask::getRef(path);
    if (!base || !base->valid()) { if (ready) *ready = false; return nullptr; }
    const QJsonArray strokes = strokesOf(paramsJson);
    if (strokes.isEmpty()) return base;
    if (Ref r = get(keyOf(path, strokes), base)) return r;
    if (ready) *ready = false;
    return base;
}

/* ---- The builder ---- */

/* What is kept between strokes for ONE plain ref: the photo as the engine needs it, and
   each stroke's result, so a new stroke costs only itself. */
struct Session {
    Ref base;
    SkyFill::Guide guide;
    QHash<QByteArray, SkyFill::Patch> patches;
    qint64 patchBytes = 0;
};
inline constexpr qint64 kPatchBudget = 96LL * 1024 * 1024;

struct Report {
    int  computed = 0;          // strokes worked out now, not taken from the session
    bool lastComputed = false;  // the newest stroke was one of them, and paints
    double lastGain = 0.0;      // what it added, as a share of the frame
};

/* One stroke's identity for the engine: where it went and how wide. It is a region to
   search, so the Brush's softness settings are ignored. */
inline QJsonObject region(const QJsonObject &stroke)
{
    return QJsonObject{{"pts", stroke.value("pts")}, {"size", stroke.value("size")},
                       {"flow", 100}, {"feather", 0}};
}

inline cv::Mat raster(const QJsonObject &region, int w, int h)
{
    const double s = std::min(1.0, 2048.0 / std::max(w, h));
    cv::Mat out = cv::Mat::zeros(std::max(1, int(h * s)), std::max(1, int(w * s)), CV_32F);
    std::vector<float> scratch;
    BrushStamp::rasterize(QJsonArray{region}, out.ptr<float>(), scratch, out.cols,
                          out.rows, 0);
    return out;
}

/* Strokes the session does not hold yet: what build() will have to work out. */
inline int pending(const Session &s, const QJsonArray &strokes)
{
    int n = 0;
    for (const QJsonValue &v : strokes) {
        const QJsonObject o = v.toObject();
        if (!o.value("erase").toBool(false)
            && !s.patches.contains(QJsonDocument(region(o)).toJson(QJsonDocument::Compact)))
            ++n;
    }
    return n;
}

/* The painted ref for these strokes, in order: paint joins, erase takes painted sky away.
   The plain ref itself when the photo gives no sky colors to match. */
inline Ref build(Session &s, const QJsonArray &strokes, Report *report = nullptr)
{
    if (!s.base || !s.base->valid()) return nullptr;
    if (!s.guide.valid()) return s.base;
    const int w = s.base->w, h = s.base->h;
    const cv::Mat sky(h, w, CV_8U, const_cast<uint8_t *>(s.base->cov.data()));
    cv::Mat added = cv::Mat::zeros(h, w, CV_8U);
    Report r;
    for (int i = 0; i < strokes.size(); ++i) {
        const QJsonObject o = strokes.at(i).toObject();
        const QJsonObject where = region(o);
        if (o.value("erase").toBool(false)) {
            SkyFill::erase(added, raster(where, w, h));
            continue;
        }
        const QByteArray key = QJsonDocument(where).toJson(QJsonDocument::Compact);
        auto it = s.patches.constFind(key);
        if (it == s.patches.constEnd()) {
            const SkyFill::Patch p = SkyFill::paint(s.guide, sky, raster(where, w, h));
            const qint64 bytes = qint64(p.value.total());
            if (s.patchBytes + bytes > kPatchBudget) { s.patches.clear(); s.patchBytes = 0; }
            s.patchBytes += bytes;
            it = s.patches.insert(key, p);
            ++r.computed;
            r.lastComputed = i == strokes.size() - 1;
            if (r.lastComputed) r.lastGain = SkyFill::gain(p, sky);
        }
        SkyFill::join(added, it.value());
    }
    if (report) *report = r;
    auto out = std::make_shared<SkyMask::SkyRef>();
    out->w = w; out->h = h;
    out->cov.resize(size_t(w) * size_t(h));
    cv::Mat cov(h, w, CV_8U, out->cov.data());
    cv::max(sky, added, cov);
    out->noSky = s.base->noSky;
    out->degrees = s.base->degrees;
    return out;
}

}   // namespace SkyPaint

#endif // SKYPAINT_H
