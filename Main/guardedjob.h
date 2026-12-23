#ifndef GUARDEDJOB_H
#define GUARDEDJOB_H

#include "Main/global.h"
#include <QMetaObject>
#include <QObject>
#include <QString>
#include <exception>
#include <new>
#include <utility>

/*  A DEVELOP WORKER THAT THROWS DROPS ITS RESULT, NOT THE APP. The render, decode and
    denoise jobs run on pool threads, where an exception (bad_alloc on a huge image,
    cv::Exception from a stage, Ort::Exception) reached QThreadPool and ended in
    std::terminate. guardedJob wraps one job: body runs inside try/catch, and on an
    exception the job is logged and onFail is posted to the GUI thread to do what the
    job's own completion would have done for a failed result -- clear its in-flight
    flag, re-arm a pending render, or tell the caller (done(false, ...)) -- so nothing
    waits for a result that is never coming. onFail must not assume body got anywhere. */
template <class Body, class OnFail>
auto guardedJob(QObject *ctx, const char *task, const char *src,
                       const QString &fPath, Body body, OnFail onFail)
{
    return [ctx, task, src, fPath, body = std::move(body),
            onFail = std::move(onFail)]() mutable {
        QString why;
        try {
            body();
            return;
        }
        catch (const std::bad_alloc &) { why = "out of memory"; }
        catch (const std::exception &e) { why = QString::fromUtf8(e.what()); }
        catch (...) { why = "unknown exception"; }
        G::issueDedup("Error", QString("%1 failed and was dropped: %2").arg(task, why),
                      src, -1, fPath);
        QMetaObject::invokeMethod(ctx, std::move(onFail));
    };
}

#endif // GUARDEDJOB_H
