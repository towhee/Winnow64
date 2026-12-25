#ifndef DEVELOPPRESETS_H
#define DEVELOPPRESETS_H

#include <QObject>
#include <QSettings>
#include <QString>
#include <QStringList>
#include <QVariantHash>
#include <QVector>
#include "Develop/editstack.h"

/*
    Develop presets (Lightroom's Presets panel) -- the persistent store.

    A preset is a NAMED, PARTIAL develop recipe: the subset of settings the user ticked
    in the New Preset dialog, captured from ONE scope of one image. It is deliberately
    partial, and that is the whole design: applying a preset MERGES it, writing only the
    keys it actually holds and leaving every other setting on the target image alone (a
    Temp-only preset moves Temp and nothing else). An absent key means "don't touch", so
    read() only populates what QSettings really contains.

    Values are stored RAW -- the EditParams field values under their EditStack JSON key
    names (denoise 0..1, not the slider's 0..100) -- so applying is a straight assignment
    back into an EditParams, mirroring EditStack::paramsFromJson.

    QSettings layout:

        Develop Presets/<name>/version      = schema version of the keys below
        Develop Presets/<name>/sourceScope  = "Global" | "Sky" | ...   (display only)
        Develop Presets/<name>/Global/<key> = the per-IMAGE settings
        Develop Presets/<name>/Edits/<key>  = the captured scope's EditParams values
        Develop Presets/<name>/Global/spots = array of FillSpot paramsJson
        Develop Presets/<name>/Global/autoWhiteBalance, autoTone = true when ticked
        Develop Presets/<name>/Annotation/<key> = what a text, shapes or paint look like

    CATEGORIES. The panel groups presets under user-named header categories, in a
    user-chosen order (drag to reorder). That organisation lives under its OWN root,
    so the preset data above -- a published format -- is untouched by it:

        Develop Preset Layout/categories    = array of { name, presets, collapsed }

    "User Presets" (kUserCategory) is PERMANENT: layout() always contains it, it cannot
    be renamed or deleted, and it is where every user preset not placed anywhere else
    lands -- presets saved before categories existed, a deleted category's presets, a
    preset written without a category. layout() reconciles the stored list against the
    presets that really exist on every call, so the two can never disagree for long.

    "Winnow" (kWinnowCategory) is RESERVED (added 2026-11-07): the presets that ship with
    the app. They are not in QSettings at all; they are read from the resource
    ":/Develop/Presets/winnowpresets.json" at construction, in the file's order, and
    layout() always puts them under Winnow (only Winnow's position and fold state come
    from the stored layout). Everyone can apply them; only G::isRory can add, update,
    rename, delete, reorder or move them in or out of Winnow, and every such edit
    rewrites winnowpresets.json in the source tree (WINNOW_SOURCE_DIR, else the
    desktop), so the next build -- and the next release -- carries it. Without
    G::isRory the store refuses those edits (canEditWinnow) and the panel greys them with the
    reason. Earlier builds used Winnow as the catch-all category, so a user preset
    still filed there moves to User Presets, and a user preset that shares a shipped
    preset's name is dropped if identical or renamed "<name> (user)" if not
    (reconcileWithWinnow).

    VERSION / MIGRATION. A preset lives in QSettings indefinitely and is applied by a
    straight assignment of its stored value into an EditParams field, so a preset key is
    effectively a PUBLISHED FORMAT. Adding keys is always safe (an absent key is a no-op:
    read() reports only what QSettings holds), but renaming one silently drops that
    adjustment from every existing preset, and RESCALING or redefining one silently
    corrupts them -- the old number is written into the new field unchanged. So: add
    freely, never rename or rescale in place. When that is genuinely unavoidable, bump
    kVersion and convert in migrate(), which runs inside read() before any value reaches
    assignParam. Presets written before the version key existed read back as kVersion1
    (see read()) -- they are v1 by definition, since v1 is the schema they were written
    against. See notes/Documentation.txt "Stale presets and history (schema drift)".

    "Global" holds the items that belong to no scope: the raw decode engine, the raw NR
    pair and the tone splits (all scope 0 by definition), plus the per-image geometry
    (crop / straighten / warp) and the spot heals. "Edits" holds the adjustments, which
    may have come from any scope -- sourceScope records which, for display only. The
    scope that RECEIVES them is chosen at apply time (the active scope), not here.

    Mask geometry is never stored: it is specific to the source image's content, so a
    mask-scope preset carries its adjustments but not its mask.

    "Annotation" (added 2026-12-25) holds the rows of a text's, a shape's or paint's
    panel, such as its font and color. The keys, and how they are applied, are in
    Develop/Layers/annotationstyle.h. The words, and where an annotation is, are not
    stored, for the same reason as a mask. An older build does not read the group.
*/

struct DevelopPreset {
    QString           name;
    int               version = 1;   // schema of the stored keys; see kVersion
    QString           sourceScope;   // scope it was captured from (display only)
    QString           sourceImage;   // file name it was captured from (display only)
    QVariantHash      globals;       // demosaicEngine, raw NR, tone splits, geometry
    QVariantHash      params;        // EditParams JSON key -> raw value
    QVector<FillSpot> spots;
    QVariantHash      annotation;    // AnnotationStyle's keys

    /* Nothing was ticked. Applying it is a no-op, so the callers use this to say
       "nothing copied yet" rather than silently pasting nothing. */
    bool isEmpty() const { return !hasDevelop() && annotation.isEmpty(); }
    /* Has it anything for a photo, a mask or a layer, and not only for annotations? */
    bool hasDevelop() const
        { return !globals.isEmpty() || !params.isEmpty() || !spots.isEmpty(); }

    /* AUTO SETTINGS (added 2026-10-27): two Global keys that are COMMANDS rather than
       values -- applying the preset runs Auto white balance / Auto tone on each image it
       lands on (AutoTone::ApplyPresetAutos). Stored as bool true; absent = off, so every
       older preset reads as having neither. */
    static constexpr const char *kAutoWhiteBalance = "autoWhiteBalance";
    static constexpr const char *kAutoTone         = "autoTone";
    bool autoWhiteBalance() const { return globals.value(kAutoWhiteBalance).toBool(); }
    bool autoTone() const         { return globals.value(kAutoTone).toBool(); }
    bool hasAutos() const         { return autoWhiteBalance() || autoTone(); }
    static bool isAutoKey(const QString &k)
        { return k == QLatin1String(kAutoWhiteBalance) || k == QLatin1String(kAutoTone); }
};

/* One header category of the Presets panel, in display order. */
struct PresetCategory {
    QString     name;
    QStringList presets;            // preset names, in display order
    bool        collapsed = false;  // header folded in the panel
};

class DevelopPresets : public QObject
{
    Q_OBJECT
public:
    explicit DevelopPresets(QSettings *setting, QObject *parent = nullptr);

    QStringList   names() const;                  // user + Winnow, case-insensitive sort
    bool          contains(const QString &name) const;
    DevelopPreset read(const QString &name) const;
    /* Overwrites any preset of that name. category empty = leave an existing preset
       where it is (a new one goes to the end of User Presets); otherwise the preset
       moves to the end of that category, which is created if it does not exist yet.
       Returns false, writing nothing, when the edit touches Winnow and !canEdit. */
    bool          write(const DevelopPreset &p, const QString &category = QString());
    bool          rename(const QString &from, const QString &to);
    void          remove(const QString &name);

    /* ---- The reserved Winnow presets (see the class comment) --------------------- */
    bool isWinnowPreset(const QString &name) const;     // case-insensitive
    static bool isWinnowCategory(const QString &category);
    /* Winnow presets and the Winnow category can be edited only by G::isRory. */
    static bool canEditWinnow();

    /* ---- Categories (see the class comment) ---------------------------------------
       All of these keep the preset data alone; only the layout is rewritten. Every
       mutation except setCategoryCollapsed emits changed() -- folding a header is the
       view's own business, so the list does not rebuild for it. */
    static constexpr const char *kWinnowCategory = "Winnow";
    static constexpr const char *kUserCategory   = "User Presets";
    QVector<PresetCategory> layout() const;         // reconciled, display order
    QStringList categoryNames() const;              // display order
    QString     categoryOf(const QString &preset) const;
    bool        hasCategory(const QString &name) const;     // case-insensitive
    bool        addCategory(const QString &name);           // false: empty or exists
    /* Neither Winnow nor User Presets can be renamed or removed. */
    bool        renameCategory(const QString &from, const QString &to);
    void        removeCategory(const QString &name);        // presets -> User Presets
    /* toIndex is the insertion point counted BEFORE the item is taken out, i.e. the
       gap the user dropped on; the store corrects for the removal. */
    void        moveCategory(const QString &name, int toIndex);
    void        movePreset(const QString &preset, const QString &category, int toIndex);
    void        setCategoryCollapsed(const QString &name, bool collapsed);

    /* ---- The develop CLIPBOARD (Copy / Paste Develop Settings) --------------------
       Copy captures exactly what a preset captures -- the same checklist, the same
       partial recipe -- it just has no name, so it goes to a single slot that every Copy
       overwrites, and Paste merges it with the same mergePreset(). It lives under its own
       QSettings root, so it inherits the version / migrate path and can never turn up in
       names().

       SESSION SCOPED. QSettings is the container, not a promise of persistence: the
       constructor calls clearClipboard(), so the buffer starts every run empty and Paste
       is unavailable until this session's first Copy. (Lightroom's buffer does survive a
       restart; Winnow's deliberately does not -- pasting adjustments copied in an
       earlier session, from an image long out of view, is far more often a slip than
       an intent.) */
    DevelopPreset readClipboard() const;
    void          writeClipboard(const DevelopPreset &p);
    bool          hasClipboard() const;
    void          clearClipboard();     // empty the slot; called on construction

    /* Assign one RAW preset value onto an EditParams, keyed by its EditStack JSON field
       name. Unknown keys are ignored, so a preset written by a later build loads here
       without harm (the same forward tolerance as EditStack::paramsFromJson). */
    static void assignParam(const QString &key, const QVariant &v, EditParams &p);

    /* Preset schema version: the shared develop schema (Develop/developschema.h), the
       same number sidecars carry, so one migration step serves both. Written by write()
       and checked by read(). */
    static constexpr int kVersion = DevelopSchema::kVersion;

    /* Bring a preset read from disk up to the current schema, in place, then stamp
       p.version. Runs DevelopSchema's steps on p.params, p.globals and p.annotation as
       PARTIAL recipes (a step never inserts a key a preset did not hold). Public for
       tst_developschema. */
    static void migrate(DevelopPreset &p);

signals:
    void changed();                               // any write / rename / remove

private:
    static constexpr const char *kRoot = "Develop Presets";
    /* The category layout's own root (see the class comment). */
    static constexpr const char *kLayoutRoot = "Develop Preset Layout";
    /* The clipboard's own root and its single fixed slot name. Separate from kRoot so the
       buffer is invisible to names() / contains() and cannot collide with a preset the
       user happens to name "clipboard". */
    static constexpr const char *kClipRoot = "Develop Clipboard";
    static constexpr const char *kClipName = "buffer";
    /* The adjustments group. kEditsLegacy is what the first (save-only) build wrote,
       when a preset could only come from the Global scope; read() still accepts it. */
    static constexpr const char *kEdits       = "Edits";
    static constexpr const char *kEditsLegacy = "Global edits";
    static constexpr const char *kAnnotation  = "Annotation";

    /* The store, parameterised by root: presets and the clipboard are the same object in
       the same layout, differing only in where they live and who may enumerate them. */
    DevelopPreset readGroup(const char *root, const QString &name) const;
    void          writeGroup(const char *root, const DevelopPreset &p);

    /* Persist a layout as given (no reconcile, no changed()). Winnow's preset list is
       not stored: it comes from winnowpresets.json. */
    void          saveLayout(const QVector<PresetCategory> &cats);
    static int    indexOfCategory(const QVector<PresetCategory> &cats, const QString &name);
    QStringList   userNames() const;              // the QSettings presets only, sorted
    void          removeUser(const QString &name);    // drop from QSettings, no signal

    /* The shipped Winnow presets, in display order. */
    static constexpr const char *kWinnowResource = ":/Develop/Presets/winnowpresets.json";
    static constexpr const char *kWinnowFile     = "winnowpresets.json";
    void          loadWinnow();
    /* Rory only: write `winnow` back to winnowpresets.json (see the class comment). */
    void          saveWinnow();
    int           indexOfWinnow(const QString &name) const;
    void          reconcileWithWinnow();          // one-time cleanup, at construction

    QSettings *setting;
    QVector<DevelopPreset> winnow;
};

#endif // DEVELOPPRESETS_H
