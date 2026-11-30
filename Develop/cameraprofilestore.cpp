#include "Develop/cameraprofilestore.h"
#include "Main/global.h"
#include "Develop/workingimage.h"
#include "Develop/editparams.h"

#include "ImageFormats/Raw/cameramodel.h"
#include "ImageFormats/Raw/cameramatrix.h"
#include "Develop/greycard.h"

#include <QtConcurrent/QtConcurrent>
#include <QDir>
#include <QDirIterator>
#include <QMutexLocker>
#include <QRegularExpression>
#include <QStandardPaths>
#include <QMap>
#include <QSet>
#include <cmath>

CameraProfileStore &CameraProfileStore::instance()
{
    static CameraProfileStore s;
    return s;
}

CameraProfileStore::CameraProfileStore(QObject *parent) : QObject(parent) {}

QStringList CameraProfileStore::roots()
{
    QStringList out;
#ifdef Q_OS_MAC
    out << "/Library/Application Support/Adobe/CameraRaw/CameraProfiles"
        << QDir::homePath() + "/Library/Application Support/Adobe/CameraRaw/CameraProfiles";
#endif
#ifdef Q_OS_WIN
    const QString programData = qEnvironmentVariable("ProgramData", "C:/ProgramData");
    const QString appData = qEnvironmentVariable("APPDATA");
    out << programData + "/Adobe/CameraRaw/CameraProfiles";
    if (!appData.isEmpty()) out << appData + "/Adobe/CameraRaw/CameraProfiles";
#endif
    /*
        RAWTHERAPEE'S BUNDLE. RawTherapee ships its own dual-illuminant DCPs, and dcamprof
        (the open-source profiling tool behind many of them) emits standard DCPs too --
        both are ordinary .dcp files, so the existing reader takes them with no change at
        all. This is the cheapest way to widen coverage for the makers Adobe serves
        thinly, and it costs nothing when RawTherapee is not installed. ~100 files against
        a sweep already doing ~4400.
    */
#ifdef Q_OS_MAC
    out << "/Applications/RawTherapee.app/Contents/Resources/dcpprofiles"
        << QDir::homePath() + "/Library/Application Support/RawTherapee/dcpprofiles";
#endif
#ifdef Q_OS_WIN
    const QString programFiles = qEnvironmentVariable("ProgramFiles", "C:/Program Files");
    const QString localAppData = qEnvironmentVariable("LOCALAPPDATA");
    /* The install folder is version-suffixed ("RawTherapee 5.10"), so the PARENT is swept
       and the recursive *.dcp filter finds whatever is under it. */
    out << programFiles + "/RawTherapee";
    if (!localAppData.isEmpty()) out << localAppData + "/RawTherapee/dcpprofiles";
#endif
#ifdef Q_OS_LINUX
    // no Adobe Camera Raw on Linux: the distro RawTherapee package + per-user folder
    out << "/usr/share/rawtherapee/dcpprofiles"
        << QDir::homePath() + "/.config/RawTherapee/dcpprofiles";
#endif

    /* Winnow's own folder, for profiles the user made or was given. Listed LAST because
       the sweep keeps the FIRST profile of a given name for a camera (see scan()): a
       user-supplied profile does not displace an installed one of the same name. */
    const QString own = ownRoot();
    if (!own.isEmpty()) out << own;
    return out;
}

QString CameraProfileStore::ownRoot()
{
    const QString app = QStandardPaths::writableLocation(QStandardPaths::AppDataLocation);
    return app.isEmpty() ? QString() : app + "/CameraProfiles";
}

QString CameraProfileStore::cameraMatchRoot()
{
    const QString own = ownRoot();
    return own.isEmpty() ? QString() : own + QStringLiteral("/Winnow Camera Match");
}

bool CameraProfileStore::isCameraMatchPath(const QString &path)
{
    const QString root = cameraMatchRoot();
    return !root.isEmpty() && path.startsWith(root + QLatin1Char('/'));
}

void CameraProfileStore::rescan()
{
    {
        QMutexLocker lock(&mutex);
        /* Nothing is mid-sweep to collide with: the first sweep set started and ran;
           a second one only replaces the index wholesale at its end. */
        started = true;
        bases.clear();
        const QString own = ownRoot();
        for (auto it = parsed.begin(); it != parsed.end();) {
            if (!own.isEmpty() && it.key().startsWith(own)) it = parsed.erase(it);
            else ++it;
        }
    }
    (void)QtConcurrent::run([this] { scan(); });
}

QString CameraProfileStore::key(const QString &model)
{
    static const QRegularExpression ws("\\s+");
    return model.simplified().replace(ws, " ").toUpper();
}

void CameraProfileStore::ensureIndex()
{
    {
        QMutexLocker lock(&mutex);
        if (started) return;
        started = true;
    }
    /* Detached: nothing waits on the result, and the panel is told by signal. A failed or
       empty sweep is not an error -- a machine with no profiles installed simply offers
       the built-in entry. */
    (void)QtConcurrent::run([this] { scan(); });
}

bool CameraProfileStore::indexReady() const
{
    QMutexLocker lock(&mutex);
    return ready;
}

void CameraProfileStore::scan()
{
    QHash<QString, QList<Entry>> built;
    /*
        ONE MENU ROW PER PROFILE NAME PER CAMERA. The roots overlap in practice -- Adobe's
        installer puts the same "Camera *" profiles in the machine-wide folder AND in the
        user's, so a D850 offered every "Camera ..." entry twice -- and two rows that name
        the same profile are not a choice: a profile is stored and resolved BY NAME, so
        both rows render identically and only one of them can ever be the one found again.
        The FIRST wins, which is why the roots are ordered as they are.
    */
    QSet<QString> seen;                     // model key + '\n' + profile name

    const QStringList allRoots = roots();
    /* BY NAME, NOT BY POSITION. Winnow's own root is last in roots() today, but "last"
       is an ordering decision made for a different reason (name collisions), and it
       stops being Winnow's root the moment the platform hands back no writable app-data
       location -- ownRoot() is then empty, it is never appended, and the last entry
       becomes RawTherapee's. Creating a folder inside ANOTHER application's install is
       not a cosmetic slip, so the one root this sweep may create says so itself. */
    const QString own = ownRoot();
    for (const QString &root : allRoots) {
        QDir dir(root);
        /* Winnow's OWN folder is created rather than merely checked: a folder the user is
           told to drop profiles into has to exist before they can find it. The others are
           other applications' and are never created. */
        if (!dir.exists() && !own.isEmpty() && root == own) dir.mkpath(".");
        if (!dir.exists()) continue;
        QDirIterator it(root, QStringList() << "*.dcp", QDir::Files,
                        QDirIterator::Subdirectories);
        while (it.hasNext()) {
            const QString path = it.next();
            QString model, name;
            if (!Dcp::peek(path, model, name)) continue;
            /* A profile with no ProfileName is legal; fall back to the file's base name so
               it is still selectable rather than showing an empty menu row. */
            if (name.isEmpty()) name = QFileInfo(path).completeBaseName();
            const QString k = key(model);
            const QString seenKey = k + QLatin1Char('\n') + name;
            if (seen.contains(seenKey)) continue;
            seen.insert(seenKey);
            built[k] << Entry{name, path};
        }
    }

    for (auto it = built.begin(); it != built.end(); ++it)
        std::sort(it->begin(), it->end(),
                  [](const Entry &a, const Entry &b) {
                      return a.name.localeAwareCompare(b.name) < 0;
                  });

    {
        QMutexLocker lock(&mutex);
        index = built;
        ready = true;
    }
    /* Queued: scan() runs on a worker and the panel's slots touch widgets. */
    QMetaObject::invokeMethod(this, "indexChanged", Qt::QueuedConnection);
}

const QList<CameraProfileStore::Entry> *
CameraProfileStore::lookupLocked(const QString &cameraModel, QString *matchedKey) const
{
    if (matchedKey) matchedKey->clear();
    if (cameraModel.isEmpty()) return nullptr;

    /*
        THE MODEL, THEN ITS MAKER ALIASES. Winnow's canonical model follows libraw, which
        files the OM bodies under "Olympus"; Adobe ships their profiles under "OM Digital
        Solutions". Neither spelling is wrong, so both are tried -- the canonical one
        first, so a maker that does agree is never sent down the alias path.
    */
    QStringList candidates;
    candidates << cameraModel << cameraModelAliases(cameraModel);

    for (const QString &candidate : std::as_const(candidates)) {
        const QString k = key(candidate);
        if (k.isEmpty()) continue;
        auto exact = index.constFind(k);
        if (exact != index.constEnd()) {
            if (matchedKey) *matchedKey = k;
            return &exact.value();
        }
    }

    /* LONGEST PREFIX, the same rule xyzToCamForModel uses: makers ship variants whose
       names extend a base model ("Sony ILCE-9M2" over "Sony ILCE-9"), and a profile for
       the base is a far better answer than no profile at all. Longest wins so a more
       specific profile is never displaced by a shorter one. Run only after EVERY
       candidate has failed to match exactly, so an alias's exact hit always beats the
       canonical spelling's partial one. */
    const QList<Entry> *best = nullptr;
    int bestLen = 0;
    for (const QString &candidate : std::as_const(candidates)) {
        const QString k = key(candidate);
        if (k.isEmpty()) continue;
        for (auto it = index.constBegin(); it != index.constEnd(); ++it) {
            if (it.key().size() <= bestLen) continue;
            if (k.startsWith(it.key())) {
                best = &it.value();
                bestLen = it.key().size();
                if (matchedKey) *matchedKey = it.key();
            }
        }
    }
    if (!best && matchedKey) matchedKey->clear();
    return best;
}

namespace {

/* The part of a profile a BASE renders with -- everything except the look. Two profiles
   agreeing here render identically once their looks are stripped, which is what makes one
   shared base entry correct rather than an approximation. */
QString baseSignature(const Dcp::Profile &p)
{
    QString s;
    for (int c = 0; c < 2; ++c) {
        const Dcp::Calibration &cal = p.cal[c];
        s += QString::number(cal.illuminant) + ':';
        const Dcp::Matrix3 *m[3] = {&cal.color, &cal.forward, &cal.calibration};
        const bool have[3] = {cal.haveColor, cal.haveForward, cal.haveCalibration};
        for (int k = 0; k < 3; ++k) {
            if (!have[k]) { s += "-|"; continue; }
            for (int i = 0; i < 3; ++i)
                for (int j = 0; j < 3; ++j)
                    s += QString::number(double(m[k]->m[i][j]), 'f', 6) + ' ';
            s += '|';
        }
        s += QString::number(cal.hueSatMap.entries()) + ';';
    }
    for (int i = 0; i < 3; ++i) s += QString::number(double(p.analogBalance[i]), 'f', 6) + ' ';
    return s;
}

/*
    The part of a group's profile names they all end with, cut back to a word boundary.

    "Camera BW v2" / "Camera NT v2" / ... share " v2", which is exactly the distinction
    between Adobe's two generations and so exactly what the two bases must be called apart
    by. The word-boundary rule is what stops "Camera ST" and "Camera NT" contributing a
    shared trailing "T" and producing "Camera BaseT".
*/
QString commonSuffix(const QStringList &names)
{
    if (names.isEmpty()) return QString();
    QString suf = names.first();
    for (const QString &n : names) {
        int i = 0;
        while (i < suf.size() && i < n.size() &&
               suf.at(suf.size() - 1 - i) == n.at(n.size() - 1 - i)) ++i;
        suf = suf.right(i);
    }
    const int sp = suf.indexOf(QLatin1Char(' '));
    return sp < 0 ? QString() : suf.mid(sp);
}

} // namespace

QList<CameraProfileStore::Entry> CameraProfileStore::deriveBases(const QList<Entry> &real)
{
    /* Group this camera's CURVE-BEARING profiles by what a base render would use. */
    QMap<QString, QStringList> names;       // signature -> member profile names
    QMap<QString, QString> source;          // signature -> a member's path
    for (const Entry &e : real) {
        if (e.isBase) continue;
        /* A Camera Match profile's base is Winnow Standard, not a maker's. */
        if (isCameraMatchPath(e.path)) continue;
        Dcp::Profile p;
        if (!Dcp::parseFile(e.path, p)) continue;
        if (p.toneCurve.empty()) continue;  // no tone curve -> no base worth offering
        const QString sig = baseSignature(p);
        names[sig] << e.name;
        if (!source.contains(sig)) source.insert(sig, e.path);
    }
    if (names.isEmpty()) return {};

    /* Name them. One group is the overwhelmingly common case (413 of 431 installed
       cameras) and is simply "Camera Base"; two generations become "Camera Base" and
       "Camera Base v2". A camera odd enough to yield two groups with the SAME name falls
       back to naming one after a member, so every row stays selectable and distinct --
       a duplicate name would make one of them unreachable, since a profile is stored and
       resolved BY NAME. */
    QList<Entry> out;
    QSet<QString> used;
    for (const Entry &e : real) used.insert(e.name);
    for (auto it = names.begin(); it != names.end(); ++it) {
        QStringList members = it.value();
        members.sort();
        QString name = QStringLiteral("Camera Base") + commonSuffix(members);
        if (used.contains(name)) name += QStringLiteral(" (") + members.first() + QLatin1Char(')');
        if (used.contains(name)) continue;          // still colliding: drop it rather than
        used.insert(name);                          // shadow a real profile
        out << Entry{name, source.value(it.key()), true};
    }
    return out;
}

QList<CameraProfileStore::Entry> CameraProfileStore::forModel(const QString &cameraModel)
{
    QList<Entry> out = forModelAll(cameraModel);
    /* Camera Match (greycard trial C4) is behind the trial switch: off, its profiles are
       not offered, and a recipe naming one renders as a profile not installed. */
    if (!G::greycard.trialsOn())
        out.removeIf([](const Entry &e) { return isCameraMatchPath(e.path); });
    return out;
}

QList<CameraProfileStore::Entry> CameraProfileStore::forModelAll(const QString &cameraModel)
{
    QList<Entry> real;
    QString matchedKey;
    {
        QMutexLocker lock(&mutex);
        if (!ready) return {};
        const QList<Entry> *hit = lookupLocked(cameraModel, &matchedKey);
        if (!hit) return {};
        real = *hit;
        auto cached = bases.constFind(matchedKey);
        if (cached != bases.constEnd()) return sorted(real + cached.value());
    }

    /* Derived OUTSIDE the lock -- it parses ~9-18 files. Two threads racing wastes one
       derivation and then agrees on the result, which is cheaper than holding the mutex
       across file I/O that every other reader would queue behind. */
    const QList<Entry> derived = deriveBases(real);

    QMutexLocker lock(&mutex);
    bases.insert(matchedKey, derived);
    return sorted(real + derived);
}

QList<CameraProfileStore::Entry> CameraProfileStore::sorted(QList<Entry> list)
{
    std::sort(list.begin(), list.end(), [](const Entry &a, const Entry &b) {
        return a.name.localeAwareCompare(b.name) < 0;
    });
    return list;
}

std::shared_ptr<const Dcp::Profile> CameraProfileStore::profile(const QString &cameraModel,
                                                               const QString &profileName)
{
    if (profileName.isEmpty()) return nullptr;

    /* forModel takes the mutex itself, so it must be called before this one does. It also
       derives the bases, which is what makes a base name resolvable here at all. */
    const QList<Entry> all = forModel(cameraModel);
    QString path;
    bool isBase = false;
    for (const Entry &e : all)
        if (e.name == profileName) { path = e.path; isBase = e.isBase; break; }
    if (path.isEmpty()) {
        /* The recipe names a profile this machine does not have (Adobe's profiles not
           installed, or a recipe from another computer): the render uses the built-in
           look and the colors differ. Not while the store is still scanning. */
        bool isReady;
        {
            QMutexLocker lock(&mutex);
            isReady = ready;
        }
        if (isReady)
            G::issueDedup("Warning", "Camera profile \"" + profileName + "\" not found for "
                          + cameraModel + ", so the built-in look is used",
                          "CameraProfileStore::profile");
        return nullptr;
    }

    /* A base is a DIFFERENT profile from the file it came from, so it cannot share that
       file's cache slot. */
    const QString cacheKey = isBase ? path + QStringLiteral("\n#base") : path;
    {
        QMutexLocker lock(&mutex);
        auto cached = parsed.constFind(cacheKey);
        if (cached != parsed.constEnd()) return cached.value();
    }

    /* Parsed OUTSIDE the lock: half a millisecond of file I/O, and this can be reached
       from a render thread while the GUI thread is asking for the menu. A second thread
       racing to parse the same profile wastes one parse and then agrees on the result --
       cheaper than serialising every reader behind file I/O. */
    /*  A FILE THAT DOES NOT PARSE IS CACHED AS NULL, so a render does not read and fail
        on it again (every render of the image asks). The cache lives for the session:
        a profile replaced on disk is read again after a restart. */
    Dcp::Profile p;
    if (!Dcp::parseFile(path, p)) {
        G::issueDedup("Warning", "Camera profile could not be read, so the built-in look "
                      "is used", "CameraProfileStore::profile", -1, path);
        QMutexLocker lock(&mutex);
        parsed.insert(cacheKey, nullptr);
        return nullptr;
    }
    if (isBase) {
        /* THE STRIP. Everything creative goes; the characterisation stays. Done here, so
           that the render path has no notion of a profile being partly applied -- it is
           handed a profile that simply has no look. */
        p.lookTable = Dcp::Table3D();
        p.toneCurve.clear();
        p.baselineExposureOffset = 0.0f;
        p.name = profileName;
    }
    auto sp = std::make_shared<const Dcp::Profile>(std::move(p));

    QMutexLocker lock(&mutex);
    auto cached = parsed.constFind(cacheKey);
    if (cached != parsed.constEnd()) return cached.value();
    parsed.insert(cacheKey, sp);
    return sp;
}

std::shared_ptr<const Dcp::Profile> CameraProfileStore::resolve(const CameraColor &cam,
                                                                const QString &profileName)
{
    /* Winnow Standard is nullptr -- the built-in matrix -- unless the greycard trial
       C1/C2 replaces it with a synthesised profile (winnowStandard; nullptr when off).
       That includes a name that no longer resolves, which renders as Winnow Standard. */
    if (profileName == QLatin1String(EditParams::kBuiltInProfile)) return winnowStandard(cam);
    if (profileName == QLatin1String(EditParams::kEmbeddedProfile)) return cam.embeddedProfile;
    if (profileName.isEmpty())
        return defaultsToEmbedded(cam) ? cam.embeddedProfile : winnowStandard(cam);
    if (auto p = profile(cam.cameraModel, profileName)) return p;
    return winnowStandard(cam);
}

std::shared_ptr<const Dcp::Profile> CameraProfileStore::winnowStandard(const CameraColor &cam)
{
/*
    GREYCARD TRIAL C1 + C2 (Develop/greycard.h, notes/GreycardPlan.md): Winnow Standard
    as an in-memory DNG camera profile -- ColorMatrix only, no ForwardMatrix, no tables,
    no curve -- so it renders through CameraProfile::camToWorking like any DCP:

      C2  the white balance is INSIDE the matrix, re-derived per temperature (the
          chosen white's camera neutral, then the DNG no-ForwardMatrix chain: invert the
          color matrix, adapt that white to D50), instead of libraw's fixed matrix with
          working-space gains in front of it.
      C1  two calibrations, StdA and D65, interpolated in mired at that temperature.

    The matrices are the ones Winnow Standard already uses, so the two renderings differ
    only in HOW they are applied: a raw's D65 matrix is cam.xyzToCam (cameramatrix.cpp),
    paired with its StdA partner from cameramatrixa.cpp; a DNG's are its own
    ColorMatrix1/2 (and AnalogBalance / CameraCalibration) from IFD 0.

    Riding the profile path is what makes everything downstream agree for free: the
    as-shot re-solve (CameraProfile::resolveAsShot), buildPointCoeffs skipping the
    working-space gains, the mask layers getting theirs back once stage 0 is spent, and
    the Temp readout. nullptr -- the shipping built-in path -- when the trial is off, or
    for a camera with no matrix to build from.

    Built per call: a handful of 3x3 copies, against a render. Not cached, so a toggle in
    Preferences can never meet a stale entry.
*/
    using SC = G::Greycard::StandardColor;
    const SC mode = G::greycard.effectiveStandardColor();
    if (mode == SC::Off) return nullptr;
    return synthesizeStandard(cam, mode == SC::DualIlluminant);
}

std::shared_ptr<const Dcp::Profile> CameraProfileStore::synthesizeStandard(
    const CameraColor &cam, bool dual)
{
    if (!cam.valid) return nullptr;

    auto p = std::make_shared<Dcp::Profile>();
    p->uniqueCameraModel = cam.cameraModel;
    p->name = QStringLiteral("Winnow Standard (greycard trial)");

    if (cam.embeddedProfile) {
        /* A DNG. Winnow Standard reads ColorMatrix2 (else 1) and AnalogBalance from the
           file (dng.cpp), so the file's own pair is the dual-illuminant version of it. */
        const Dcp::Profile &e = *cam.embeddedProfile;
        for (int i = 0; i < 3; ++i) p->analogBalance[i] = e.analogBalance[i];
        auto copyCal = [](const Dcp::Calibration &from, Dcp::Calibration &to) {
            to.illuminant = from.illuminant;
            to.haveColor = from.haveColor;
            to.color = from.color;
            to.haveCalibration = from.haveCalibration;
            to.calibration = from.calibration;
        };
        if (dual && e.dual()) {
            copyCal(e.cal[0], p->cal[0]);
            copyCal(e.cal[1], p->cal[1]);
        }
        else {
            copyCal(e.cal[1].haveColor ? e.cal[1] : e.cal[0], p->cal[0]);
        }
    }
    else {
        /* A proprietary raw: cam.xyzToCam IS the libraw D65 matrix (every decoder fills it
           from xyzToCamForModel), unless the model has none -- then there is nothing
           to characterise and the shipping path stands. */
        float table[3][3];
        if (!xyzToCamForModel(cam.cameraModel, table)) return nullptr;
        Dcp::Calibration &d65 = p->cal[dual ? 1 : 0];
        d65.illuminant = 21;                                        // D65
        d65.haveColor = true;
        for (int i = 0; i < 3; ++i)
            for (int j = 0; j < 3; ++j) d65.color.m[i][j] = cam.xyzToCam[i][j];

        /* The StdA partner only where it was published WITH this D65 matrix (the
           generator checks), and only if the decoder really used the table's matrix. A
           body without one renders single-illuminant (CameraWb) -- still the trial's
           chain, minus the interpolation. */
        bool sameD65 = true;
        for (int i = 0; i < 3; ++i)
            for (int j = 0; j < 3; ++j)
                if (std::fabs(table[i][j] - cam.xyzToCam[i][j]) > 2e-4f) sameD65 = false;
        float a[3][3];
        if (dual && sameD65 && xyzToCamStdAForModel(cam.cameraModel, a)) {
            Dcp::Calibration &stdA = p->cal[0];
            stdA.illuminant = 17;                                   // Standard light A
            stdA.haveColor = true;
            for (int i = 0; i < 3; ++i)
                for (int j = 0; j < 3; ++j) stdA.color.m[i][j] = a[i][j];
        }
        else if (dual) {
            p->cal[0] = d65;
            p->cal[1] = Dcp::Calibration();
        }
    }
    if (!p->cal[0].haveColor) return nullptr;
    p->valid = true;
    return p;
}

bool CameraProfileStore::defaultsToEmbedded(const CameraColor &cam)
{
    /* The gain table map is the test, not the profile alone: plenty of DNGs carry a
       profile in IFD 0 (every Adobe-converted one does), and for those the default stays
       Winnow Standard as it always was. A file with a gain map was rendered by its maker
       as a whole -- map, then its profile's curve -- and opens that way. */
    return cam.gainMap != nullptr && cam.embeddedProfile != nullptr;
}
