#include "Develop/bodybaselinelearner.h"

#include <QFileInfo>
#include <cmath>

#include "Develop/CameraMatch/cameramatch.h"
#include "Develop/CameraMatch/cameramatchrunner.h"
#include "Develop/bodybaseline.h"
#include "Develop/develop.h"
#include "Develop/editparams.h"
#include "Develop/greycard.h"
#include "Main/global.h"

namespace {
/* Quiet time after the last unlisted file is noticed: a folder load notices hundreds
   of rows in a burst, and its own decoders come first. */
constexpr qint64 kQuietMs = 5000;
/* Fewer usable blocks than camjpeg.py accepts says the frame cannot place a median. */
constexpr size_t kMinBlocks = 150;
/* Between frames, so a run of decodes never monopolises a core or the disk. */
constexpr unsigned long kGapMs = 1500;
}

BodyBaselineLearner *BodyBaselineLearner::instance()
{
    static BodyBaselineLearner *p = new BodyBaselineLearner;    // lives until exit
    return p;
}

BodyBaselineLearner::BodyBaselineLearner()
{
    setObjectName("BodyBaselineLearner");
    /* The raw decode and the demosaic recurse deeper than a 512 KB pool-thread stack;
       8 MB as for every other full decode off the GUI thread. */
    setStackSize(8 * 1024 * 1024);
}

void BodyBaselineLearner::startLearning()
{
    if (isRunning()) return;
    BodyBaseline::SetWake([this] { wake(); });
    start(QThread::LowestPriority);
    wake();                             // bodies noticed before the thread existed
}

void BodyBaselineLearner::stopLearning()
{
    BodyBaseline::SetWake({});
    if (!isRunning()) return;
    abortFlag.storeRelaxed(1);
    requestInterruption();
    wake();
    wait();
}

void BodyBaselineLearner::wake()
{
    QMutexLocker lock(&mutex);
    woken = true;
    cond.wakeOne();
}

bool BodyBaselineLearner::quiet() const
{
    return !G::stop.load() && !G::isModifyingDatamodel.load() &&
           G::allMetadataAttempted.load() && !G::memoryOverrunFlag.load() &&
           !G::greycard.active() && BodyBaseline::MsSinceNotice() >= kQuietMs;
}

bool BodyBaselineLearner::measure(const QString &path, float &ev, QString &why)
{
    /* The maker's adaptive tone setting brightens the camera's JPEG per scene; such a
       frame measures the scene, not the body. Read without decoding. */
    const std::vector<CameraMatch::SurveyItem> s = CameraMatch::Survey({path}, {}, {});
    if (s.empty()) { why = "no metadata"; return false; }
    const QString &adaptive = s.front().adaptive;
    if (!adaptive.isEmpty() && adaptive != QLatin1String("Off")) {
        why = "adaptive tone " + adaptive;
        return false;
    }
    CameraMatch::Frame f;
    if (!CameraMatch::PrepareFrame(path, f, why, &abortFlag)) return false;
    if (f.blocks.size() < kMinBlocks) {
        why = QString("only %1 blocks").arg(f.blocks.size());
        return false;
    }
    const float solve = CameraMatch::SolveExposure(f, nullptr);
    if (!(std::fabs(solve) <= BodyBaseline::kMaxSolve)) {
        why = QString("exposure solve %1 EV").arg(double(solve), 0, 'f', 2);
        return false;
    }
    /* The frame's blocks were developed with the baseline a default render of this body
       uses now (no pin: identity params), so the body's value is that plus the solve. */
    const EditParams identity;
    ev = Develop::BaselineEv(f.cam, &identity) + solve;
    return true;
}

void BodyBaselineLearner::run()
{
    while (!isInterruptionRequested()) {
        {
            QMutexLocker lock(&mutex);
            /* Woken by Notice; otherwise look again every few seconds while a body is
               pending (the quiet gate may have held it back). */
            if (!woken) cond.wait(&mutex, 3000);
            woken = false;
        }
        if (isInterruptionRequested()) break;
        const QStringList pending = BodyBaseline::PendingModels();
        if (pending.isEmpty()) {
            QMutexLocker lock(&mutex);
            if (!woken) cond.wait(&mutex);      // nothing to do until Notice
            continue;
        }
        if (!quiet()) continue;

        const QString model = pending.first();
        const QString path = BodyBaseline::NextCandidate(model);
        if (path.isEmpty()) continue;
        float ev = 0.0f;
        QString why;
        const bool ok = measure(path, ev, why);
        if (isInterruptionRequested()) break;   // an aborted decode is not a skip
        int frames = 0;
        if (BodyBaseline::RecordTry(model, path, ok, ev, &frames)) {
            float learnedEv = 0.0f;
            BodyBaseline::Learned(model, learnedEv);
            G::issue("Info", QString("Learned baseline exposure %1 EV for %2 from %3 "
                                     "camera JPEGs")
                                 .arg(double(learnedEv), 0, 'f', 2).arg(model).arg(frames),
                     "BodyBaselineLearner::run");
            emit learned(model, learnedEv, frames);
        }
        else if (!ok && G::isLogger) {
            G::log("BodyBaselineLearner::run",
                   QFileInfo(path).fileName() + " skipped: " + why);
        }
        QThread::msleep(kGapMs);
    }
}
