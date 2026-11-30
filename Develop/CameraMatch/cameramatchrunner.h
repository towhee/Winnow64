#ifndef CAMERAMATCHRUNNER_H
#define CAMERAMATCHRUNNER_H

#include <QAtomicInt>
#include <QJsonObject>
#include <QList>
#include <QString>
#include <QStringList>
#include <functional>
#include <vector>

#include "Develop/CameraMatch/cameramatch.h"

/*
    CAMERA MATCH RUNNER -- greycard trial C4, plan 4.1.1 steps 1-5 and 8: from raw files
    to fitted profiles on disk. No GUI; the sheet (cameramatchsheet.*) and the headless
    Winnow --cameramatch both drive it from a worker thread.

      Survey        each raw's body (canonical model) and picture style / adaptive
                    setting from its MakerNote (ImageMetadata::pictureStyle,
                    adaptiveTone; Sony today), without decoding
      Groups        body x style; frames with the adaptive setting on (Sony DRO) are
                    counted and left out, since a scene-adaptive tone map is not a look
      PrepareFrame  one raw to a Frame: the in-house decode (Winnow's engine, whatever
                    the app default), shrunk to the camera JPEG's size (at most 2048 px)
                    by area, the lens profile (distortion and vignetting: the camera's
                    JPEG has them), stage 0 under Winnow Standard as a DCP, a Standard
                    roll-off render for the registration; the largest embedded JPEG,
                    turned to the render's orientation, registered by ECC homography on
                    luma at 1024 px (rejected under 0.85 correlation, as camjpeg.py),
                    then blocks of 32 px at 2048 with camjpeg.py's texture, clip and
                    border cuts
      RunGroup      up to kMaxFrames usable frames, taken round-robin across folders, so
                    one folder cannot make the whole fit; FitGroup; the .dcp and its
                    .json written
      Borrow        a group too small takes another body's fit of the same style (its
                    look and M, composed onto THIS body's Winnow Standard) and says so
*/
namespace CameraMatch {

constexpr int kMaxFrames = 40;

struct SurveyItem {
    QString path;
    QString model;          // canonical, maker-prefixed (ImageMetadata::model)
    QString style;          // "" when the maker's style is not read
    QString adaptive;       // "" when not read; "Off" when off
};

struct Group {
    QString model;
    QString style;
    QStringList usable;     // adaptive setting off (or not read)
    int adaptiveOn = 0;     // left out: an adaptive tone setting was on
    bool styleRead = true;  // false: the maker's style tags are not read yet
    QString existing;       // a Camera Match profile already written for it, or ""
    bool stale = false;     // ...fitted under an older develop or fit
};

/* progress(done, total, what). Return false from aborted() to keep going. */
using Progress = std::function<void(int, int, const QString &)>;
using Aborted = std::function<bool()>;

std::vector<SurveyItem> Survey(const QStringList &paths, const Progress &progress,
                               const Aborted &aborted);
QList<Group> Groups(const std::vector<SurveyItem> &items);

/* A group's display style: the maker's style name, or "Camera" when it is not read. */
QString StyleName(const Group &g);

bool PrepareFrame(const QString &path, Frame &out, QString &why,
                  const QAtomicInt *abort = nullptr);

struct Outcome {
    bool ok = false;
    QString line;           // the sheet's one result line
    QString dcpPath;
    GroupResult result;
    QStringList skipped;    // "file: why"
};

Outcome RunGroup(const Group &g, const Progress &progress, const Aborted &aborted,
                 const QAtomicInt *abort = nullptr);

/* Fits of this style on OTHER bodies, as their .json paths, best (most frames) first. */
QStringList DonorsFor(const QString &style, const QString &exceptModel);
Outcome Borrow(const Group &g, const QString &donorJson, const Progress &progress,
               const Aborted &aborted, const QAtomicInt *abort = nullptr);

/* Where a body + style's profile goes, and its JSON beside it. */
QString ProfilePath(const QString &model, const QString &style);
QString JsonPath(const QString &dcpPath);
QJsonObject ReadJson(const QString &dcpPath);

/* A profile this wrote under an older develop revision or fit version: "refit". */
bool IsStale(const QString &dcpPath);

} // namespace CameraMatch

#endif // CAMERAMATCHRUNNER_H
