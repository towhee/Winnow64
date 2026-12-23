#ifndef LAYERUTIL_H
#define LAYERUTIL_H

#include <QByteArray>
#include <QFuture>
#include <QThreadPool>
#include <QVector>
#include <QtConcurrent>
#include <atomic>

/*
    WHAT THE STROKES AND THE DRAWINGS OF A LAYER SHARE (layerstrokes.cpp,
    layerdrawing.cpp): many small jobs at once, and small numbers in few bytes.
*/
namespace LayerUtil {

/* fn(k) for k in 0..n-1 over the global pool, each k once, in any order. */
template <class Fn>
void EachOf(int n, Fn fn)
{
    const int threads = qMin(n, QThreadPool::globalInstance()->maxThreadCount());
    if (threads < 2) {
        for (int k = 0; k < n; ++k) fn(k);
        return;
    }
    std::atomic<int> next{0};
    auto work = [&next, &fn, n] {
        for (int k = next.fetch_add(1); k < n; k = next.fetch_add(1)) fn(k);
    };
    QVector<QFuture<void>> futures;
    futures.reserve(threads);
    for (int i = 0; i < threads; ++i)
        futures.append(QtConcurrent::run(QThreadPool::globalInstance(), work));
    for (QFuture<void> &f : futures) f.waitForFinished();
}

/* Signed, seven bits a byte: the steps along a curve are small. */
inline void PutVar(QByteArray &out, qint64 v)
{
    quint64 z = (quint64(v) << 1) ^ quint64(v >> 63);
    while (z > 127) { out.append(char(quint8((z & 127) | 128))); z >>= 7; }
    out.append(char(z));
}

/* False at the end of the bytes, or when they are not one of these. */
inline bool GetVar(const QByteArray &in, qsizetype &at, qint64 &v)
{
    quint64 z = 0;
    for (int shift = 0; shift < 64; shift += 7) {
        if (at >= in.size()) return false;
        const quint8 b = quint8(in.at(at++));
        z |= quint64(b & 127) << shift;
        if (!(b & 128)) {
            v = qint64(z >> 1) ^ -qint64(z & 1);
            return true;
        }
    }
    return false;
}

} // namespace LayerUtil

#endif // LAYERUTIL_H
