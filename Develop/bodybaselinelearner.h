#ifndef BODYBASELINELEARNER_H
#define BODYBASELINELEARNER_H

#include <QAtomicInt>
#include <QMutex>
#include <QThread>
#include <QWaitCondition>

/*
    THE BODY BASELINE LEARNER -- greycard plan C6, the measuring half of
    Develop/bodybaseline.h (the store). One background thread for the whole app, started
    by MW and stopped on quit.

    It sleeps until BodyBaseline::Notice wakes it with a body Adobe's table does not
    list, then measures that body's files ONE AT A TIME, at the lowest priority, and
    only while the app is quiet: no folder load starting or running, every row's
    metadata read, no memory overrun latched, no greycard trial on (a trial changes the
    render being measured), and 5 s since the last such file was noticed. A frame is the
    same measurement Camera Match makes (CameraMatch::PrepareFrame + SolveExposure: the
    in-house decode with the lens profile, the largest embedded JPEG registered onto
    it, the Exposure that lands the default render's median Oklab L on the camera's).
    A frame is skipped when the maker's adaptive tone setting is on (Sony DRO today,
    ImageMetadata::adaptiveTone): it brightens the camera's JPEG scene by scene.

    A full-resolution decode holds several hundred MB to over 1 GB while it runs, which
    is why it is one at a time and waits for the folder load (the memory governor's
    budget is for the ImageCache's own decoders; see notes/Documentation.md).
*/
class BodyBaselineLearner : public QThread
{
    Q_OBJECT
public:
    static BodyBaselineLearner *instance();
    void startLearning();               // GUI thread, once at startup
    void stopLearning();                // GUI thread, on quit; waits for the thread

signals:
    /* Queued to the GUI thread: the body's value is now learned. */
    void learned(const QString &model, float ev, int frames);

protected:
    void run() override;

private:
    BodyBaselineLearner();
    void wake();
    bool quiet() const;
    bool measure(const QString &path, float &ev, QString &why);

    QMutex mutex;
    QWaitCondition cond;
    bool woken = false;
    QAtomicInt abortFlag;
};

#endif // BODYBASELINELEARNER_H
