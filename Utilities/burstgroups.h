#ifndef BURSTGROUPS_H
#define BURSTGROUPS_H

#include <QString>
#include <QVector>

/*
    BURSTS: runs of frames taken in quick succession by one camera -- a focus stack, an
    exposure bracket or an action burst. Winnow cannot tell those apart (it reads neither
    the focus distance nor the drive mode), so it finds the run and leaves the purpose to
    the person.

    THE ONE RULE, shared by the datamodel's Burst columns (DataModel::rebuildBursts) and
    the Focus Stack command's Auto Group (MW::groupFocusStacks), so "what the Bursts
    filter shows" and "what Focus Stack stacks" cannot disagree:

    - frames are sorted by capture time, per camera;
    - a burst continues while the gap to the previous frame of the SAME camera is under
      kGapMs (2 s); a gap of 2 s or more starts a new one;
    - two frames with the same file name (base name, no extension, no folder, case
      ignored) are ONE picture: 2010-07-16.jpg and 2010-07-16.tif, wherever each sits,
      count once. A frame whose name is already in its run joins that burst but adds
      nothing to its size, so a run is a burst only with two or more distinct names;
    - a run of one picture is not a burst.

    Pure, so it is unit-tested without a model (tests/unit/tst_burstgroups.cpp).
    Notes/Documentation.md "Bursts" describes the whole feature.
*/
namespace BurstGroups {

constexpr qint64 kGapMs = 2000;     // >= 2 s between frames starts a new burst

struct Frame
{
    qint64 ms = 0;          // capture time, ms on any fixed scale (see parseCreated)
    QString camera;         // frames of different cameras are never one burst
    QString name;           // file base name (nameKey): same name = same picture
};

struct Result
{
    /*  Per input frame, in input order: the burst it is in (1..bursts, numbered in
        order of each burst's first frame) or 0, and its burst's picture count (distinct
        names) or 0. */
    QVector<int> id;
    QVector<int> size;
    int bursts = 0;
};

Result group(const QVector<Frame> &frames);

/*  A path's file name without folder or extension, case folded: the Frame::name that
    makes 2010-07-16.jpg and /other/2010-07-16.TIF one picture. */
QString nameKey(const QString &path);

/*  The datamodel's capture-date text, "yyyy-MM-dd hh:mm:ss" with an optional ".zzz",
    as milliseconds since 0000-03-01 (wall clock, no time zone: only differences
    matter). QDateTime::fromString over a 250,000-row Library is far slower than this.
    False, ms untouched, for anything else. */
bool parseCreated(const QString &s, qint64 &ms);

}   // namespace BurstGroups

#endif // BURSTGROUPS_H
