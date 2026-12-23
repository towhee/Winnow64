#ifndef JXLRUNNER_H
#define JXLRUNNER_H

/* Only where libjxl is (WINNOW_HAVE_JXL). */
#include <QFuture>
#include <QThreadPool>
#include <QtConcurrent/QtConcurrentRun>
#include <atomic>
#include <jxl/parallel_runner.h>

namespace JxlRunner {

/*
    libjxl's parallel runner on Winnow's global QThreadPool, instead of shipping
    jxl_threads on every platform: one task per pool thread, each pulling indices off a
    shared counter. libjxl may keep per-thread state, so thread_id is the task number,
    never reused while the call runs. waitForFinished runs a task that has not started
    yet inline, so a call from a pool thread cannot starve.
*/
inline JxlParallelRetCode poolRunner(void * /*runnerOpaque*/, void *jxlOpaque,
                                     JxlParallelRunInit init, JxlParallelRunFunction func,
                                     uint32_t start, uint32_t end)
{
    const uint32_t n = end > start ? end - start : 0;
    int threads = qMax(1, QThreadPool::globalInstance()->maxThreadCount());
    if (uint32_t(threads) > n) threads = qMax<int>(1, int(n));
    const JxlParallelRetCode r = init(jxlOpaque, size_t(threads));
    if (r != JXL_PARALLEL_RET_SUCCESS) return r;
    if (threads == 1) {
        for (uint32_t v = start; v < end; ++v) func(jxlOpaque, v, 0);
        return JXL_PARALLEL_RET_SUCCESS;
    }
    std::atomic<uint32_t> next{start};
    QList<QFuture<void>> futures;
    futures.reserve(threads);
    for (int t = 0; t < threads; ++t) {
        futures.append(QtConcurrent::run(QThreadPool::globalInstance(),
                                         [&next, end, func, jxlOpaque, t]() {
            for (uint32_t v = next.fetch_add(1); v < end; v = next.fetch_add(1))
                func(jxlOpaque, v, size_t(t));
        }));
    }
    for (QFuture<void> &f : futures) f.waitForFinished();
    return JXL_PARALLEL_RET_SUCCESS;
}

} // namespace JxlRunner

#endif // JXLRUNNER_H
