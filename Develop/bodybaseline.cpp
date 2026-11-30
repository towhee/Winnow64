#include "Develop/bodybaseline.h"

#include <QDir>
#include <QElapsedTimer>
#include <QFile>
#include <QFileInfo>
#include <QHash>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QMutex>
#include <QSaveFile>
#include <QStandardPaths>
#include <algorithm>
#include <cmath>
#include <limits>

#include "Develop/baselineexposure.h"
#include "Develop/editparams.h"
#include "Utilities/versionkey.h"

namespace BodyBaseline {

namespace {

struct Body {
    bool learned = false;
    float ev = 0.0f;
    QStringList framePaths;         // measured, in order
    std::vector<float> frameEv;     // their total baseline EV
    QStringList tried;              // every file tried, measured or skipped
};

struct State {
    QMutex mutex;
    bool loaded = false;
    bool pathSet = false;
    QString storeFile;                          // "" after ResetForTest("") = no store
    QHash<QString, Body> bodies;                // canonical model -> record (persisted)
    QHash<QString, QString> fileModel;          // file -> its unlisted model (session)
    QHash<QString, QStringList> files;          // unlisted model -> files noticed
    QStringList order;                          // unlisted models, first noticed first
    QHash<QString, bool> listed;                // model -> in Adobe's table
    std::function<void()> wake;
    QElapsedTimer sinceNotice;
};

State &S()
{
    static State s;
    return s;
}

QString defaultStoreFile()
{
    const QString app = QStandardPaths::writableLocation(QStandardPaths::AppDataLocation);
    return app.isEmpty() ? QString() : app + QStringLiteral("/BodyBaselines.json");
}

/* Under the mutex. */
void loadLocked(State &s)
{
    if (s.loaded) return;
    s.loaded = true;
    if (!s.pathSet) {
        s.storeFile = defaultStoreFile();
        s.pathSet = true;
    }
    if (s.storeFile.isEmpty()) return;
    QFile f(s.storeFile);
    if (!f.open(QIODevice::ReadOnly)) return;
    const QJsonObject root = QJsonDocument::fromJson(f.readAll()).object();
    const QJsonObject bodies = root.value("bodies").toObject();
    for (auto it = bodies.begin(); it != bodies.end(); ++it) {
        const QJsonObject o = it.value().toObject();
        Body b;
        b.learned = o.contains("ev");
        b.ev = float(o.value("ev").toDouble());
        for (const QJsonValue &v : o.value("frames").toArray()) {
            const QJsonObject fo = v.toObject();
            b.framePaths << fo.value("file").toString();
            b.frameEv.push_back(float(fo.value("ev").toDouble()));
        }
        for (const QJsonValue &v : o.value("tried").toArray()) b.tried << v.toString();
        /* A hand-edited or damaged value is not trusted with every render of a body. */
        if (b.learned && !(b.ev >= -5.0f && b.ev <= 5.0f)) b.learned = false;
        s.bodies.insert(it.key(), b);
    }
}

/* Under the mutex. */
void saveLocked(const State &s)
{
    if (s.storeFile.isEmpty()) return;
    QJsonObject bodies;
    for (auto it = s.bodies.constBegin(); it != s.bodies.constEnd(); ++it) {
        const Body &b = it.value();
        QJsonObject o;
        if (b.learned) o["ev"] = double(b.ev);
        QJsonArray frames;
        for (size_t i = 0; i < b.frameEv.size(); ++i) {
            QJsonObject fo;
            fo["file"] = b.framePaths.value(int(i));
            fo["ev"] = std::round(double(b.frameEv[i]) * 1000.0) / 1000.0;
            frames.append(fo);
        }
        o["frames"] = frames;
        o["tried"] = QJsonArray::fromStringList(b.tried);
        bodies[it.key()] = o;
    }
    QJsonObject root;
    root["version"] = 1;
    root["bodies"] = bodies;
    QDir().mkpath(QFileInfo(s.storeFile).absolutePath());
    QSaveFile f(s.storeFile);
    if (!f.open(QIODevice::WriteOnly)) return;
    f.write(QJsonDocument(root).toJson(QJsonDocument::Indented));
    f.commit();
}

/* Under the mutex. */
bool isListedLocked(State &s, const QString &model)
{
    auto it = s.listed.constFind(model);
    if (it != s.listed.constEnd()) return it.value();
    float ev = 0.0f;
    const bool l = BaselineExposure::Lookup(model, ev);
    s.listed.insert(model, l);
    return l;
}

bool needsFramesLocked(const State &s, const QString &model)
{
    const Body b = s.bodies.value(model);
    return !b.learned && b.tried.size() < kMaxTries;
}

QString sourcePath(const QString &fPath)
{
    return VersionKey::isVersion(fPath) ? VersionKey::sourceOf(fPath) : fPath;
}

} // namespace

/* ---------------------------------------------------------------- lookups */

bool Learned(const QString &model, float &ev)
{
    if (model.isEmpty()) return false;
    State &s = S();
    QMutexLocker lock(&s.mutex);
    loadLocked(s);
    auto it = s.bodies.constFind(model);
    if (it == s.bodies.constEnd() || !it->learned) return false;
    ev = it->ev;
    return true;
}

float Current(const QString &model)
{
    float ev = 0.0f;
    return Learned(model, ev) ? ev : BaselineExposure::kUnlistedEv;
}

QString UnlistedModelOf(const QString &fPath)
{
    if (fPath.isEmpty()) return QString();
    State &s = S();
    QMutexLocker lock(&s.mutex);
    return s.fileModel.value(sourcePath(fPath));
}

QString KeyPart(const QString &fPath)
{
    const QString model = UnlistedModelOf(fPath);
    float ev = 0.0f;
    if (model.isEmpty() || !Learned(model, ev)) return QString();
    return QStringLiteral("|bl=%1").arg(double(ev), 0, 'f', 2);
}

/* ---------------------------------------------------------------- notice */

void Notice(const QString &fPath, const QString &model, const QString &ext)
{
    if (fPath.isEmpty() || model.isEmpty()) return;
    if (ext.compare(QLatin1String("dng"), Qt::CaseInsensitive) == 0) return;
    State &s = S();
    std::function<void()> wake;
    {
        QMutexLocker lock(&s.mutex);
        if (isListedLocked(s, model)) return;
        const QString src = sourcePath(fPath);
        if (s.fileModel.contains(src)) return;
        loadLocked(s);
        s.fileModel.insert(src, model);
        s.files[model].append(src);
        if (!s.order.contains(model)) s.order.append(model);
        if (!needsFramesLocked(s, model)) return;
        s.sinceNotice.restart();
        wake = s.wake;
    }
    if (wake) wake();
}

/* ---------------------------------------------------------------- pin */

float ResolvePin(const QString &fPath, float pin, bool identity)
{
    const QString model = UnlistedModelOf(fPath);
    if (model.isEmpty()) return pin;
    /* Unedited: no recipe is written, and the default render follows the body. */
    if (identity) return EditParams::kBaselineFollow;
    if (pin == EditParams::kBaselineFollow) return Current(model);
    /* Legacy stays Legacy: it already renders at kUnlistedEv everywhere (it is what an
       absent key reads back as on any machine), and rewriting it would change the
       recipe's bytes -- and with them the History stamp (HistoryEntry::recipeStamp), so
       the image's saved History would be discarded as stale. */
    return pin;
}

/* ---------------------------------------------------------------- learner */

void SetWake(std::function<void()> wake)
{
    State &s = S();
    QMutexLocker lock(&s.mutex);
    s.wake = std::move(wake);
}

qint64 MsSinceNotice()
{
    State &s = S();
    QMutexLocker lock(&s.mutex);
    return s.sinceNotice.isValid() ? s.sinceNotice.elapsed()
                                   : std::numeric_limits<qint64>::max();
}

QStringList PendingModels()
{
    State &s = S();
    QMutexLocker lock(&s.mutex);
    loadLocked(s);
    QStringList out;
    for (const QString &m : s.order) {
        if (!needsFramesLocked(s, m)) continue;
        const QStringList &tried = s.bodies.value(m).tried;
        for (const QString &f : s.files.value(m))
            if (!tried.contains(f)) { out << m; break; }
    }
    return out;
}

QString NextCandidate(const QString &model)
{
    State &s = S();
    QMutexLocker lock(&s.mutex);
    loadLocked(s);
    const Body b = s.bodies.value(model);
    /* Spread across folders, as CameraMatch::RunGroup does: one shoot (one light, one
       scene type) should not make the whole median. The folder tried least so far
       first, and within it a stride through the files rather than the first few. */
    QHash<QString, int> triedPerDir;
    for (const QString &t : b.tried) ++triedPerDir[QFileInfo(t).absolutePath()];
    QHash<QString, QStringList> untried;
    for (const QString &f : s.files.value(model))
        if (!b.tried.contains(f)) untried[QFileInfo(f).absolutePath()] << f;
    if (untried.isEmpty()) return QString();
    QString bestDir;
    int bestN = std::numeric_limits<int>::max();
    for (auto it = untried.constBegin(); it != untried.constEnd(); ++it) {
        const int n = triedPerDir.value(it.key());
        if (n < bestN || (n == bestN && it.key() < bestDir)) { bestN = n; bestDir = it.key(); }
    }
    const QStringList &c = untried[bestDir];
    return c.at(int((qint64(bestN) * 7 + c.size() / 2) % c.size()));
}

bool RecordTry(const QString &model, const QString &fPath, bool ok, float ev, int *frames)
{
    State &s = S();
    QMutexLocker lock(&s.mutex);
    loadLocked(s);
    Body &b = s.bodies[model];
    if (b.learned) return false;            // never changed once learned
    if (!b.tried.contains(fPath)) b.tried << fPath;
    if (ok) {
        b.framePaths << fPath;
        b.frameEv.push_back(ev);
    }
    const int n = int(b.frameEv.size());
    const bool enough = n >= kFrames || (b.tried.size() >= kMaxTries && n >= kMinFrames);
    if (enough) {
        b.learned = true;
        b.ev = float(std::round(double(Median(b.frameEv)) * 100.0) / 100.0);
    }
    saveLocked(s);
    if (enough && frames) *frames = n;
    return enough;
}

/* ---------------------------------------------------------------- pure */

float Median(std::vector<float> v)
{
    if (v.empty()) return 0.0f;
    std::sort(v.begin(), v.end());
    const size_t m = v.size() / 2;
    return v.size() % 2 ? v[m] : 0.5f * (v[m - 1] + v[m]);
}

void ResetForTest(const QString &storeFile)
{
    State &s = S();
    QMutexLocker lock(&s.mutex);
    s.bodies.clear();
    s.fileModel.clear();
    s.files.clear();
    s.order.clear();
    s.listed.clear();
    s.storeFile = storeFile;
    s.pathSet = true;
    s.loaded = false;
    s.sinceNotice.invalidate();
}

} // namespace BodyBaseline
