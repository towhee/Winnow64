#ifndef BODYBASELINE_H
#define BODYBASELINE_H

#include <QString>
#include <QStringList>
#include <functional>
#include <vector>

/*
    PER-BODY BASELINE EXPOSURE, LEARNED FROM THE CAMERA'S OWN JPEG -- greycard plan C6
    (notes/GreycardPlan.md). Adobe's table (Develop/baselineexposure.h) gives every body
    it lists the brightness Lightroom adds before anything else; a body it does not list
    (a camera newer than the table) gets the flat BaselineExposure::kUnlistedEv. This
    replaces that guess with a measurement: for kFrames of the body's own raws, the
    Exposure that lands Winnow's default render on the camera's embedded JPEG (median
    Oklab L, CameraMatch::SolveExposure), added to the baseline the render used. The
    median over the frames becomes the body's value, once, and is never changed after:
    every unedited render of the body depends on it.

    THIS FILE IS THE STORE: Qt Core only, so develop.cpp and Metadata can ask it from any
    thread. Develop/bodybaselinelearner.* is the background thread that measures (it
    needs the decoder and Camera Match), registered through SetWake.

      Notice           every raw row the data model takes in (GUI thread): a file of an
                       unlisted body is remembered, and the learner is woken while the
                       body still needs frames. A DNG never contributes: it states its
                       own BaselineExposure, which wins anyway.
      Learned/Current  the learned value / learned-or-kUnlistedEv, by canonical model.
      UnlistedModelOf  the body of a file Notice saw, when that body is unlisted.
      KeyPart          folded into Metadata::defaultRenderKey, so an unedited image's
                       cached previews miss once its body is learned.
      ResolvePin       the Global scope's EditParams::baselinePin an image should carry
                       (DevelopProperties::resolveBaselinePin): an edited image of an
                       unlisted body is pinned to what it was edited under.

    STORED in <AppData>/BodyBaselines.json: per body the frames measured (path and EV),
    the files tried, and the value once learned. Local to the machine -- a sidecar
    carries its own pin, so a recipe looks the same wherever it is opened.
*/
namespace BodyBaseline {

constexpr int kFrames = 8;          // frames whose median becomes the value
constexpr int kMinFrames = 5;       // ...or this many, once kMaxTries are spent
constexpr int kMaxTries = 40;       // files tried per body (skips included)
constexpr float kMaxSolve = 2.5f;   // a frame's solve beyond this is not a baseline

/* Any thread. */
bool Learned(const QString &model, float &ev);
float Current(const QString &model);
QString UnlistedModelOf(const QString &fPath);
QString KeyPart(const QString &fPath);

/* GUI thread, per row: cheap (a hash lookup per call, the table scan once per model). */
void Notice(const QString &fPath, const QString &model, const QString &ext);

/*
    The pin the Global scope of fPath's stack should carry, given its current pin and
    whether the stack is identity. A file Notice has not seen as an unlisted body keeps
    its pin unchanged (inert there: the table or the file wins).
*/
float ResolvePin(const QString &fPath, float pin, bool identity);

/* ---- The learner's side ---- */

/* Called (GUI thread, from Notice) when a body has work. Set once by the learner. */
void SetWake(std::function<void()> wake);
/* Milliseconds since Notice last saw a file of a body that needs frames (the learner
   waits for a quiet folder load). */
qint64 MsSinceNotice();
/* Bodies still needing frames that have an untried file, oldest-noticed first. */
QStringList PendingModels();
/* An untried file of the body, spread across folders, or "". */
QString NextCandidate(const QString &model);
/*
    Records one try (persisted). ok: ev is the frame's total baseline EV. Returns true
    when this try made the body learned; frames is then how many it was learned from.
*/
bool RecordTry(const QString &model, const QString &fPath, bool ok, float ev,
               int *frames = nullptr);

/* ---- Pure, for tests ---- */
float Median(std::vector<float> v);

/* Tests: use this store file instead of <AppData>/BodyBaselines.json and forget every
   noticed file. An empty path stores nothing. */
void ResetForTest(const QString &storeFile);

} // namespace BodyBaseline

#endif // BODYBASELINE_H
