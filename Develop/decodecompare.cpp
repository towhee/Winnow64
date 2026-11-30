#include "Develop/decodecompare.h"
#include "Develop/workingimagecache.h"
#include "Develop/rawrender.h"
#include "ImageFormats/Raw/rawformat.h"
#include "ImageFormats/Raw/pmrid.h"
#include "ImageFormats/Raw/greycarddenoise.h"
#include "Utilities/versionkey.h"
#include "Main/global.h"
#include <QFile>
#include <QFileInfo>
#include <QImage>
#include <QMutexLocker>

/*
    See decodecompare.h. The job is one runnable on a one-thread pool of its own, so it
    never holds up developRenderPool (also one thread), which the renders need.
*/

using GC = G::Greycard;

DecodeCompare::DecodeCompare(QObject *parent) : QObject(parent)
{
    pool.setMaxThreadCount(1);
    /* A raw decode runs deep recursion in some unpackers and OpenCV underneath: the
       same stack the develop pool's threads get (512 KB is the pool default). */
    pool.setStackSize(8 * 1024 * 1024);
}

DecodeCompare::~DecodeCompare()
{
    stop();
    pool.waitForDone();
}

QString DecodeCompare::resultKey(bool denoised, const QString &decodeKey)
{
    return denoised ? "d" + GC::denoisedPart(decodeKey) : "c" + GC::cleanPart(decodeKey);
}

QList<DecodeCompare::Task> DecodeCompare::tasksFor(bool denoise) const
{
/*
    Demosaics first (they are quick and are what is flipped most), then PMRID once per
    demosaic, then the network once. Keys from the current A2 settings, so a change
    there is a different task set.
*/
    QList<Task> t;
    const GC::DemosaicAlgo algos[] = {GC::DemosaicAlgo::Ahd, GC::DemosaicAlgo::Rcd,
                                      GC::DemosaicAlgo::Dual};
    for (GC::DemosaicAlgo d : algos)
        t.append({false, G::greycard.decodeKeyWith(d, GC::DenoiseTier::Off)});
    if (denoise) {
        for (GC::DemosaicAlgo d : algos)
            t.append({true, G::greycard.decodeKeyWith(d, GC::DenoiseTier::Off)});
        t.append({true, G::greycard.decodeKeyWith(GC::DemosaicAlgo::Ahd,
                                                  G::greycard.denoiseNetTier)});
    }
    return t;
}

void DecodeCompare::ensure(const ImageMetadata &m, bool denoise)
{
    const QList<Task> tasks = tasksFor(denoise);
    QString sig = m.fPath + QString("|iso=%1").arg(m.ISONum);
    for (const Task &t : tasks) sig += (t.denoise ? "|D" : "|C") + t.key;

    std::shared_ptr<QAtomicInt> abort;
    quint64 gen;
    {
        QMutexLocker lock(&mutex);
        if (sig == signature) return;               // done, or being done
        /* A different image (or ISO): forget the old one. The same image with more to
           do (Denoise raw turned on, an A2 switch): keep what is made. */
        if (m.fPath != fPath || m.ISONum != iso) results.clear();
        if (abortFlag) abortFlag->storeRelease(1);  // the old job stops at its next poll
        abortFlag = std::make_shared<QAtomicInt>(0);
        abort = abortFlag;
        gen = ++generation;
        fPath = m.fPath;
        iso = m.ISONum;
        signature = sig;
        running = true;
        for (const Task &t : tasks) {
            const QString k = resultKey(t.denoise, t.key);
            Result &r = results[k];
            if (r.state != State::Done) r = Result();
        }
    }
    if (G::isLogger) G::log("DecodeCompare::ensure", m.fPath);
    emit changed();
    pool.start([this, gen, m, tasks, abort]() { run(gen, m, tasks, abort); });
}

void DecodeCompare::stop()
{
    {
        QMutexLocker lock(&mutex);
        if (abortFlag) abortFlag->storeRelease(1);
        abortFlag.reset();
        ++generation;
        results.clear();
        fPath.clear();
        signature.clear();
        running = false;
    }
    emit changed();
}

QString DecodeCompare::path() const
{
    QMutexLocker lock(&mutex);
    return fPath;
}

bool DecodeCompare::isRunning() const
{
    QMutexLocker lock(&mutex);
    return running;
}

void DecodeCompare::setResult(quint64 gen, const QString &key, const Result &r)
{
    {
        QMutexLocker lock(&mutex);
        if (gen != generation) return;              // stopped, or another image now
        results[key] = r;
    }
    emit changed();
}

void DecodeCompare::setProgress(quint64 gen, const QString &key, int percent)
{
    {
        QMutexLocker lock(&mutex);
        if (gen != generation) return;
        Result &r = results[key];
        /* Every 5 %: the table repaints on each change. */
        if (r.state == State::Running && percent / 5 == r.percent / 5) return;
        r.state = State::Running;
        r.percent = percent;
    }
    emit changed();
}

void DecodeCompare::run(quint64 gen, ImageMetadata m, QList<Task> tasks,
                        std::shared_ptr<QAtomicInt> abort)
{
    const QString src = VersionKey::sourceOf(m.fPath);
    const QString ext = QFileInfo(src).suffix().toLower();
    const RawRender::Choice winnow;                 // the compare is of Winnow's engine

    for (const Task &t : tasks) {
        if (abort->loadAcquire()) break;
        const QString key = resultKey(t.denoise, t.key);
        {
            QMutexLocker lock(&mutex);
            if (gen != generation) return;
            if (results.value(key).state == State::Done) continue;   // kept from before
        }

        /* Known up front not to run here: say so rather than decode for nothing. */
        Result r;
        const GC::DenoiseTier tier = t.key.contains("|dn")
            ? static_cast<GC::DenoiseTier>(t.key.mid(t.key.indexOf("|dn") + 3, 1).toInt())
            : GC::DenoiseTier::Off;
        if (t.denoise && tier == GC::DenoiseTier::Off && !PMRID::IsSupportedBuild()) {
            r.state = State::Skipped;
            r.note = "PMRID not in this build";
            setResult(gen, key, r);
            continue;
        }
        if (t.denoise && tier != GC::DenoiseTier::Off &&
            !GreycardDenoise::IsSupportedBuild(static_cast<GreycardDenoise::Tier>(tier))) {
            r.state = State::Skipped;
            r.note = "model not downloaded";
            setResult(gen, key, r);
            continue;
        }

        setProgress(gen, key, 0);
        std::unique_ptr<RawFormat> rf = RawFormat::Create(ext);
        QFile file(src);
        if (!rf || !file.open(QIODevice::ReadOnly)) {
            r.state = State::Failed;
            r.note = rf ? "cannot open the file" : "no Winnow decoder";
            setResult(gen, key, r);
            continue;
        }
        RawFormat::TrialRun trial;
        trial.decodeKey = t.key;
        std::shared_ptr<const WorkingImage> work;
        bool applied = false;
        QImage unused;
        auto prog = [this, gen, key](int done, int total) {
            if (total > 0) setProgress(gen, key, int(100LL * done / total));
        };
        /* No recipe: with one (even an identity one) a clean decode would also make the
           saved-edit denoised base whenever Auto run is on. */
        const bool ok = rf->Decode(file, m, unused, nullptr, abort.get(), &work, t.denoise,
                                   prog, nullptr, &applied, &winnow, &trial);
        file.close();
        if (abort->loadAcquire()) break;

        const RawFormat::DenoiseTiming &dt = trial.timing;
        if (!ok || !work) {
            r.state = State::Failed;
            r.note = rf->lastError();
        }
        else if (t.denoise && !applied) {
            r.state = State::Failed;
            r.note = tier == GC::DenoiseTier::Off ? "PMRID did not run"
                                                  : "network did not run";
        }
        else {
            r.state = State::Done;
            r.base = work;
            if (!t.denoise) {
                r.ms = dt.cleanDemosaicMs + dt.dualNoiseMs;
                /* Filed under its own tag (WorkingImage::rawRenderTag, the clean part of
                   t.key), which is what a render asks for once the radio selects it. */
                WorkingImageCache::instance().put(m.fPath, work);
            }
            else if (tier == GC::DenoiseTier::Off) {
                r.ms = dt.pmridMs + dt.denDemosaicMs + dt.dualNoiseMs;
            }
            else {
                r.ms = dt.pmridMs;                  // the network denoises and demosaics
            }
            if (G::isLogger)
                G::log("DecodeCompare::run",
                       QString("%1 %2: %3 ms (decode %4 ms)")
                           .arg(t.denoise ? "denoised" : "clean", t.key)
                           .arg(r.ms, 0, 'f', 0).arg(dt.totalMs, 0, 'f', 0));
        }
        setResult(gen, key, r);
    }
    {
        QMutexLocker lock(&mutex);
        if (gen != generation) return;
        running = false;
        /* An aborted job leaves no signature: the next ensure() starts again and keeps
           whatever finished. */
        if (abort->loadAcquire()) signature.clear();
    }
    emit changed();
}

std::shared_ptr<const WorkingImage> DecodeCompare::denoised(const QString &path, int isoNum,
                                                            const QString &variant) const
{
    QMutexLocker lock(&mutex);
    if (path != fPath || isoNum != iso) return nullptr;
    const auto it = results.constFind("d" + variant);
    return it == results.constEnd() ? nullptr : it->base;
}

QList<DecodeCompare::Row> DecodeCompare::rows() const
{
    QMutexLocker lock(&mutex);
    QList<Row> out;
    const GC::DemosaicAlgo curDm = G::greycard.demosaicAlgo;
    const bool curNet = G::greycard.denoiseTier != GC::DenoiseTier::Off;
    auto rowOf = [&](Variant v, const QString &label, bool denoised, const QString &key,
                     bool current) {
        Row row;
        row.variant = v;
        row.label = label;
        row.current = current;
        const auto it = results.constFind(resultKey(denoised, key));
        if (it == results.constEnd()) {
            row.state = State::Skipped;
            row.note = denoised ? "Denoise raw off" : QString();
        }
        else {
            row.state = it->state;
            row.ms = it->ms;
            row.percent = it->percent;
            row.note = it->note;
        }
        out.append(row);
    };
    rowOf(Variant::Ahd, "AHD", false,
          G::greycard.decodeKeyWith(GC::DemosaicAlgo::Ahd, GC::DenoiseTier::Off),
          curDm == GC::DemosaicAlgo::Ahd);
    rowOf(Variant::Rcd, "RCD", false,
          G::greycard.decodeKeyWith(GC::DemosaicAlgo::Rcd, GC::DenoiseTier::Off),
          curDm == GC::DemosaicAlgo::Rcd);
    rowOf(Variant::Dual, "Dual", false,
          G::greycard.decodeKeyWith(GC::DemosaicAlgo::Dual, GC::DenoiseTier::Off),
          curDm == GC::DemosaicAlgo::Dual);
    rowOf(Variant::Pmrid, QString("PMRID + %1").arg(GC::demosaicName(curDm)), true,
          G::greycard.decodeKeyWith(curDm, GC::DenoiseTier::Off), !curNet);
    rowOf(Variant::Network,
          QString("Network (%1)").arg(GreycardDenoise::TierName(
              static_cast<GreycardDenoise::Tier>(G::greycard.denoiseNetTier))),
          true, G::greycard.decodeKeyWith(GC::DemosaicAlgo::Ahd, G::greycard.denoiseNetTier),
          curNet);
    return out;
}
