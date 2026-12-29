#ifndef DEVELOPSCHEMA_H
#define DEVELOPSCHEMA_H

#include <QJsonArray>
#include <QJsonObject>
#include <QString>
#include <QStringList>
#include <QVector>
#include <algorithm>

/*
    The develop settings SCHEMA VERSION and its migration chain.

    One version number covers every store a develop recipe lives in: the XMP sidecar,
    the History snapshots in index.db (both EditStack JSON, read through
    EditStack::fromJson), the develop presets and the copy / paste clipboard (both read
    through DevelopPresets::read). All of them use the EditStack JSON field names, which
    is what lets ONE ordered list of steps serve them all.

    AUTO-MIGRATE ON LOAD (decided 2026-10-28). Only the newest develop maths exists in
    the code. When a build renames, rescales or redefines a setting, changes its default,
    or retunes an op so the same value renders differently, it bumps kVersion and appends
    ONE Step that rewrites old values so the old look is reproduced (or approximated)
    under the new meaning. A recipe stamped with an older version runs through every
    newer step, in order, before any value reaches EditParams.

    THE RULES
      - Steps are append-only. Never edit or delete a released step: a sidecar written
        three versions ago still depends on it.
      - Steps run on RAW JSON, before paramsFromJson, so a step can tell an ABSENT key
        (which meant the old default) from a present one. When a DEFAULT changes, the
        step writes the old default into a full recipe that lacks the key.
      - A preset is PARTIAL on purpose (an absent key means "don't touch"), so a step
        must not insert keys when `partial` is true.
      - A step only remaps values. If the op's PIXELS changed, also bump
        DevelopRevision::kEdited (Develop/developrevision.h) so cached previews of edited
        images are rebuilt.
      - Never reuse a retired key name (cameraProfileLook, maskHaloMode).
      - `summary` is shown to the user ("What changed" in the Develop panel), so write
        it for a photographer, not a programmer.

    A recipe stamped NEWER than this build (written by a later Winnow) is passed
    through untouched; EditStack::fromBase64 reports it.

    Header-only, Qt Core only: editstack.h includes it, and so does every unit test that
    reads a sidecar.
*/

namespace DevelopSchema {

/* The schema version this build reads and writes. Must equal the `to` of the last
   released step (tst_developschema checks). */
constexpr int kVersion = 7;

struct Step {
    int         to;         // the version this step produces (previous + 1)
    const char *date;       // when it shipped, yyyy-mm-dd
    const char *summary;    // one user-facing line for "What changed"
    /* Rewrites one EditParams JSON object (a sidecar scope's "params", or a preset's
       params / globals). May be null. `partial` = a preset: do not insert keys. */
    void (*params)(QJsonObject &params, bool partial);
    /* Rewrites the stack root (geometry, fill, scope fields outside "params",
       mask components). Sidecar / History only. May be null. */
    void (*stack)(QJsonObject &stack);
};

/* THE RELEASED STEPS, oldest first. A step looks like

       { 2, "2026-11-03", "Shadows recalibrated; your values were converted to match",
         [](QJsonObject &p, bool) {
             if (p.contains("shadows"))
                 p["shadows"] = p.value("shadows").toDouble() * 0.8;
         },
         nullptr },
*/
inline const QVector<Step> &releasedSteps()
{
    static const QVector<Step> steps = {
        /*
            2: TONE MAPPING'S DEFAULT BECAME "AUTO" (EditParams::kDefaultViewTransform).
            viewTransform is always written, so every recipe from before carries the old
            default, 1 (Standard roll-off), whether or not anyone chose it. It becomes
            Auto, which renders exactly Standard roll-off on every file except one whose
            gain table map already tone-maps it (iPhone ProRAW), where Standard roll-off
            was the over-exposed render this change exists to fix. Recipes and History
            only: a PRESET that stores Tone mapping stored it on purpose, so it is left.
        */
        { 2, "2026-11-09",
          "Tone mapping now follows each image's default: iPhone ProRAW opens with its own "
          "profile curve, every other raw with Standard roll-off as before",
          [](QJsonObject &params, bool partial) {
              if (!partial && params.value("viewTransform").toInt(-1) == 1)
                  params["viewTransform"] = 6;
          },
          nullptr },
        /*
            3: PIXEL LAYERS (EditScope::kind / pixels). Nothing old changes meaning, so
            the step converts nothing. It exists for the STAMP: a build that stops at 2
            would read a pixel layer as an empty mask and drop its pixels on the next
            write, and a recipe stamped 3 makes it say so ("Written by a newer version of
            Winnow"). Only a recipe that HAS such a layer is stamped 3 (stampFor).
        */
        { 3, "2026-12-23", "Image layers", nullptr, nullptr },
        /*
            4: LASSO AND MARQUEE (MaskTool). Converts nothing, for the same reason: a
            build that stops at 3 drops a submask whose tool it does not know. Stamped
            only on a recipe that has one.
        */
        { 4, "2026-12-23", "Lasso and Marquee masks", nullptr, nullptr },
        /*
            5: BRUSH STROKES ON A PIXEL LAYER in one ordered list (PixelContent::strokes).
            Converts nothing. The eraser's first format (eraseStrokes, eraseAsset) was
            never in a release and is not read; those names must not be used again.
        */
        { 5, "2026-12-23", "Brush strokes on image and paint layers", nullptr, nullptr },
        /*
            6: TEXT AND SHAPES (PixelContent::drawing), one or several on a layer.
            Converts nothing: a build that stops at 5 finds a layer with no pixels, and
            drops it. One by itself, without the list round it, was never in a release
            but is read.
        */
        { 6, "2026-12-23", "Text and shape layers", nullptr, nullptr },
        /*
            7: THE LIGHTING MASK (MaskTool::Lighting). Converts nothing, as 4.
        */
        { 7, "2026-12-29", "Lighting masks", nullptr, nullptr },
    };
    return steps;
}

/* Test hook: tst_developschema substitutes its own chain to exercise the machinery
   while no real step exists. Null in the app. */
inline const QVector<Step> *&testSteps()
{
    static const QVector<Step> *p = nullptr;
    return p;
}

inline const QVector<Step> &steps()
{
    return testSteps() ? *testSteps() : releasedSteps();
}

/* The version a recipe is brought up to and stamped with: kVersion in the app, the
   last injected step's `to` under test. */
inline int current()
{
    const QVector<Step> &s = steps();
    if (testSteps()) return s.isEmpty() ? 1 : s.last().to;
    return kVersion;
}

/* A step that rewrites nothing: it only marks a format older builds cannot read whole. */
inline bool convertsNothing(const Step &st) { return !st.params && !st.stack; }

/* The version to STAMP on a recipe being written: the oldest one whose build reads it
   whole. That is the newest version that changed a VALUE, or the version its contents
   need when that is later (EditStack::formatNeeded): a recipe with no layers and no Lasso
   is written exactly as before, and an older Winnow does not warn about it. */
inline int stampFor(int needed = 1)
{
    int v = std::min(needed, current());
    for (const Step &st : steps())
        if (st.to <= current() && !convertsNothing(st)) v = std::max(v, st.to);
    return v;
}

/* Runs every step newer than `from` on one params object. Returns the version it is
   now at (`from` unchanged when it is already current or newer). */
inline int migrateParams(QJsonObject &params, int from, bool partial)
{
    const int cur = current();
    if (from >= cur) return from;
    for (const Step &st : steps())
        if (st.to > from && st.to <= cur && st.params) st.params(params, partial);
    return cur;
}

/* Brings a whole EditStack JSON object up to current(), in place, and restamps its
   "version". Steps are applied one at a time to the root AND every scope's params, so
   a later step always sees the output of the earlier ones. Returns the version the
   stack was migrated FROM, or 0 when nothing was done (current, or newer, or only
   behind by steps that convert nothing). An absent "version" is 1: the stamp has been
   written since the first sidecar. */
inline int migrateStack(QJsonObject &stack)
{
    const int from = stack.value("version").toInt(1);
    const int cur = current();
    if (from >= cur) return 0;
    bool converted = false;
    for (const Step &st : steps()) {
        if (st.to <= from || st.to > cur || convertsNothing(st)) continue;
        converted = true;
        if (st.stack) st.stack(stack);
        if (!st.params) continue;
        QJsonArray scopes = stack.value("scopes").toArray();
        for (int i = 0; i < scopes.size(); ++i) {
            QJsonObject scope = scopes[i].toObject();
            QJsonObject params = scope.value("params").toObject();
            st.params(params, false);
            scope["params"] = params;
            scopes[i] = scope;
        }
        stack["scopes"] = scopes;
    }
    stack["version"] = cur;
    return converted ? from : 0;
}

/* The user-facing lines for every step a recipe stamped `from` went through, oldest
   first, each prefixed with its date. */
inline QStringList summariesSince(int from)
{
    QStringList out;
    const int cur = current();
    for (const Step &st : steps())
        if (st.to > from && st.to <= cur && !convertsNothing(st))
            out << QString::fromLatin1(st.date) + "  " + QString::fromUtf8(st.summary);
    return out;
}

} // namespace DevelopSchema

#endif // DEVELOPSCHEMA_H
