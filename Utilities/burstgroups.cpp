#include "Utilities/burstgroups.h"

#include <QHash>
#include <algorithm>
#include <numeric>

namespace BurstGroups {

Result group(const QVector<Frame> &frames)
{
/*
    Sort by (camera, time), walk each camera's frames, cut at a 2 s gap. Ties keep input
    order (stable_sort), so the same input always numbers its bursts the same way.
*/
    Result out;
    const int n = frames.size();
    out.id.fill(0, n);
    out.size.fill(0, n);
    if (n < 2) return out;

    QVector<int> order(n);
    std::iota(order.begin(), order.end(), 0);
    std::stable_sort(order.begin(), order.end(), [&frames](int a, int b) {
        const Frame &fa = frames.at(a);
        const Frame &fb = frames.at(b);
        if (fa.camera != fb.camera) return fa.camera < fb.camera;
        return fa.ms < fb.ms;
    });

    /*  Runs as [begin, end) into order. A run of one is not a burst. */
    struct Run { int begin; int end; qint64 start; };
    QVector<Run> runs;
    int begin = 0;
    for (int i = 1; i <= n; ++i) {
        const bool cut = i == n
            || frames.at(order.at(i)).camera != frames.at(order.at(i - 1)).camera
            || frames.at(order.at(i)).ms - frames.at(order.at(i - 1)).ms >= kGapMs;
        if (!cut) continue;
        if (i - begin >= 2) runs.append({begin, i, frames.at(order.at(begin)).ms});
        begin = i;
    }

    /*  Numbered by start time across cameras, so burst 3 follows burst 2 in the
        timeline, whichever body took it. */
    std::stable_sort(runs.begin(), runs.end(),
                     [](const Run &a, const Run &b) { return a.start < b.start; });
    for (int b = 0; b < runs.size(); ++b) {
        const Run &r = runs.at(b);
        for (int i = r.begin; i < r.end; ++i) {
            out.id[order.at(i)] = b + 1;
            out.size[order.at(i)] = r.end - r.begin;
        }
    }
    out.bursts = runs.size();
    return out;
}

static inline bool digits(const QChar *p, int count, int &v)
{
    v = 0;
    for (int i = 0; i < count; ++i) {
        const ushort c = p[i].unicode();
        if (c < '0' || c > '9') return false;
        v = v * 10 + (c - '0');
    }
    return true;
}

bool parseCreated(const QString &s, qint64 &ms)
{
    // yyyy-MM-dd hh:mm:ss[.zzz]
    if (s.size() < 19) return false;
    const QChar *p = s.constData();
    if (p[4] != '-' || p[7] != '-' || (p[10] != ' ' && p[10] != 'T')
        || p[13] != ':' || p[16] != ':') return false;
    int y, mo, d, h, mi, se, z = 0;
    if (!digits(p, 4, y) || !digits(p + 5, 2, mo) || !digits(p + 8, 2, d)
        || !digits(p + 11, 2, h) || !digits(p + 14, 2, mi) || !digits(p + 17, 2, se))
        return false;
    if (s.size() >= 23 && p[19] == '.') {
        if (!digits(p + 20, 3, z)) return false;
    }
    if (mo < 1 || mo > 12 || d < 1 || d > 31) return false;

    /*  Days since 0000-03-01 (Howard Hinnant's days_from_civil, shifted to a positive
        epoch): exact across month and year ends, which is where a midnight burst would
        otherwise split. */
    const int yy = y - (mo <= 2 ? 1 : 0);
    const int era = yy / 400;
    const int yoe = yy - era * 400;
    const int doy = (153 * (mo + (mo > 2 ? -3 : 9)) + 2) / 5 + d - 1;
    const int doe = yoe * 365 + yoe / 4 - yoe / 100 + doy;
    const qint64 days = qint64(era) * 146097 + doe;
    ms = ((days * 24 + h) * 60 + mi) * 60000LL + se * 1000LL + z;
    return true;
}

}   // namespace BurstGroups
