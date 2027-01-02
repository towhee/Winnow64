#ifndef DEVELOPPROPERTIES_H
#define DEVELOPPROPERTIES_H

#include "Develop/rawrender.h"
#include <functional>

#include <QtWidgets>
#include "PropertyEditor/propertyeditor.h"
#include "Develop/editparams.h"
#include "Develop/editstack.h"
#include "Develop/History/develophistory.h"
#include "Develop/Presets/developpresets.h"
#include "Dialogs/savedeveloppresetdlg.h"    // PresetGroup: the checklist model
#include "Develop/workingimage.h"
#include "Develop/Properties/colorgradewheel.h"
#include "Develop/Properties/pointcolorwidget.h"
#include "Develop/Properties/colorrangewheel.h"
#include "Develop/Properties/curveeditor.h"
#include "Develop/Properties/detailpreview.h"
#include "Develop/Layers/annotationstyle.h"
#include "Develop/Layers/drawingpanel.h"
#include "Develop/Layers/layerdrawing.h"
#include "Develop/Layers/layeritems.h"
#include "Develop/Layers/layerpanel.h"
#include "Develop/Layers/shadowedit.h"
#include "Develop/Layers/shapepanel.h"
#include "Develop/Layers/shapetool.h"

class MW;
class ToneRegionSlider;
class ScopeHeader;
struct DrawnCommands;
namespace LightVariants { struct Variant; }   // Develop/lightvariants.h
class RawPanel;
class MaskPanel;
class LayerNotice;
class LayerPanel;
class TransformPanel;
class HistoryView;
class PresetsView;
class QVariantAnimation;

/*
    Develop dock property tree (Lightroom-style parametric edits). It mirrors the
    EmbelProperties pattern: a PropertyEditor subclass that builds a tree of section
    headers, sliders, checkboxes and a combo. All values persist to QSettings under
    the "Develop/" branch.

    Scopes (header with minus/plus, the same idiom as Embellish templates) let several
    independent adjustment sets be stored. Switching the "Select scope" combo rebuilds
    the Basic / Effects sections from that scope's saved values. Each scope maps onto a
    single EditParams -- the one source of truth read by the Develop processor (and, for
    RAW, the white-balance / denoise steps inside RawFormat).

    Binding the UI to the decode pipeline (re-decode on change) is deferred; for now a
    change persists to settings and emits paramsChanged() so the hook is ready.
*/
class DevelopProperties : public PropertyEditor
{
    Q_OBJECT
public:
    /* A color of the selected annotations (annotationColors). Up here because moc takes
       no type under slots:. */
    enum class AnnotationColor { Strokes, Text, TextOutline, ShapeFill, ShapeLine };

    DevelopProperties(QWidget *parent, QSettings *setting);

    /* The pipette glyph, drawn, not a resource. Public: the WB dropper and MW's screen
       sampler button (the Develop action row) share it. */
    static QIcon dropperIcon(bool armed, int size = 16);

    QStringList scopeList;      // this image's scopes: "Global", then each mask

    /* The params the renderer should apply for the current image (the active scope's params).
       Identity when no image is current. */
    EditParams editParams();
    QString diagnostics();

    /* The full scope stack the renderer composites, independent of which scope is active for
       editing: Global (scope 0) params applied globally, then each enabled mask developed
       from the running accumulator (so overlapping masks COMPOUND) and blended over it by its mask
       (empty mask => global). Captured as plain values so the off-thread full-res render can use it. */
    struct StackRenderJob {
        struct Scope {
            EditParams             params;
            QVector<MaskComponent> components;   // empty => applies to the whole image
            int                    combine = 0;  // MaskCombine across the components
            float                  maskEdge = 0; // grow/shrink the FOLDED mask, full-res px
            float                  maskHalo = 0; // halo suppression on the FOLDED mask
            float                  maskFeather = 0; // blur of the FOLDED mask, 0..100
            float                  maskRefine = 0;  // Refine Edge band, full-res px
            QString                maskRefineStrokes; // its painted widen/erase strokes
            float                  opacity = 1;  // scales the FOLDED mask (EditScope)
            bool                   inverted = false; // FOLDED mask -> 1 - mask, pre-opacity
            /* A PIXEL LAYER (EditScope::kind): its pixels, adjusted by params, go over
               what is below. The mask, when there is one, limits it further. */
            bool                   isPixels = false;
            PixelContent           pixels;
            QString                name;            // to say which layer has a problem
        };
        EditParams     global;                  // scope 0 params (whole image)
        QVector<Scope> scopes;                  // masks, in order, enabled only
        Geometry       geometry;       // crop/straighten/warp, applied last
        QVector<FillSpot> spots;       // spot heals, applied before geometry
        /* "Show masked areas only" (EditScope::maskedOnly on Global): only the mask
           scopes' pixels show, the rest is transparent (developCompositeStack, last). */
        bool           maskedOnly = false;
        /* Lens > Lens Blur's "Show depth" (a view, so stackJob() only: never an
           export). The frame is drawn as the depth field with the focal range. */
        bool           lensVisualize = false;

        /*
            THE FLOOR (developbake.cpp). onFloor() is this job for a renderer: when a
            baked layer hides everything under it, that layer becomes the picture the
            render starts from and what is under it is left out -- the scopes, the heals
            and Lens Blur, and with them their masks, models and raw denoise. The job
            itself always lists every layer, for the panel and the overlays.

            hasFloor(): scopes are those over floor, spots is empty, and of global only
            what finishes the frame counts (tone mapping, profile, kaleidoscope).
        */
        PixelContent   floor;
        QString        floorName;
        bool hasFloor() const { return !floor.asset.isEmpty(); }
        StackRenderJob onFloor() const;
    };
    StackRenderJob stackJob();

    /* stackJob for ANY image, for the non-interactive EXPORT path. It differs from
       stackJob() in exactly the ways a render-to-file must differ from a preview:

         o It reads the image's OWN stored stack (stackFor loads the sidecar on first
           touch), so a batch export gives every selected image its own recipe.
         o The History hover override (previewStack) is ignored -- a hovered row must
           never leak into an exported file.
         o The Transform / Replace preview eyes (geometry.show, spotsShown) are ignored.
           Those are VIEW toggles: an export always renders the stored recipe in full.

       Not const: stackFor() caches the sidecar it just read. It does not otherwise touch
       the edit state -- nothing here marks an image dirty or records history. */
    StackRenderJob stackJobFor(const QString &fPath);

    /* ---- TEST HOOK, no production caller ----
       Build a scope carrying `submasks` brush submasks, the last one pending, on the
       current image. The UI route to this is newScope() -> chooseMaskTool() -> beginMaskTool,
       and both of those are MODAL (a name dialog and a popup menu), so a headless driver
       cannot use them. MW::runDevelopStressTest calls this to exercise the Develop render
       path under ThreadSanitizer (tests/tsan/run_tsan_develop.sh) -- the proxy render runs
       on a worker and nothing else in the suite goes near it.

       IDEMPOTENT despite the name: if the image already has a mask scope it re-activates
       it instead of appending another. The driver re-arms on every image switch, so
       appending compounded the stack and collapsed the render rate on long runs.
       Returns false if there is no current image. */
    bool selfTestAddMaskScope(int submasks);

    /* TEST HOOK. Select the topmost pixel layer, or the topmost mask with its last submask
       open, as clicks in the Layers bar and the mask panel do. False when the current
       image has none. */
    bool selfTestActivateLayer(bool pixelLayer);

    /* TEST HOOK. The text or shape in hand, on a layer of its own, and how many there are
       on the one it is on. */
    PixelContent selfTestItem() const { return oneItem(itemInHand()); }
    int selfTestItemCount() const
    {
        const auto items = activeItems();
        return items ? int(items->size()) : 0;
    }

    /* TEST HOOK. Nudge one adjustment on the GLOBAL scope (scope 0) or on the active mask
       or pixel layer, then emit paramsChanged -- i.e. exactly what an Exposure drag does,
       minus the property editor. MW::runDevelopStressTest alternates the two under
       ThreadSanitizer.

       WHY BOTH SCOPES: they drive DIFFERENT halves of the interactive cache and each has
       its own worker/GUI-thread interaction. A GLOBAL nudge changes the base signature,
       so the hot prefix is rejected and recaptured every tick (and, before this was
       narrowed, wiped every mask); a MASK-scope nudge leaves the base alone, so the
       prefix survives and the scope's layer is what churns. The brush drag the driver
       already simulates exercises neither -- it moves the MASK, not any params -- so
       without this the whole adjustment path, including the render scratch buffers the
       worker writes, went unraced.

       Writes the param and emits paramsChanged ONLY -- no noteScopeEdit. Marking the
       stack dirty persists it, which makes the driver's scopes compound across its
       folder churn and starves the render rate to nothing; see the implementation.
       Returns false if there is no current image. */
    bool selfTestNudgeAdjustment(bool globalScope, float exposure);

    /* Whole-mask overlay: true when a mask tool is expanded on a mask (so MW should
       show the composited mask), plus the active scope's ordered mask tools to composite. */
    /* Hand the mask-overlay tint swatch to the MaskPanel, which places it on the "Mask"
       band beside that band's [:]. MW owns the button (it is "O", the color menu and
       the swatch repaint); this only gets it there, maskPanel being private here. */
    void placeMaskTintButton(QWidget *btn);
    bool maskOverlayActive() const;
    /* ---- Veil ENGAGEMENT -------------------------------------------------------------
       Whether the mask coverage veil should be on its own account: the mask panel has
       the user's attention, either because the cursor is in it or because the last
       thing they did was a mask edit (a canvas stroke or handle drag counts -- that is
       what lets them move off the panel onto the photo to paint without the veil
       dropping). Anything else they touch -- an Exposure slider, Transform, History --
       disengages, and the veil gets out of the way so the edit can be seen.

       This replaced ten hand-written `if (maskOverlayActive()) emit
       maskTintHideRequested()` calls scattered through the adjustment handlers, which
       could only ever hide it: nothing brought the veil back except "O", a scope switch
       or adding a submask. */
    bool maskVeilEngaged() const;
    void setMaskPanelHovered(bool hovered);   // MaskPanel::hoverChanged
    void noteMaskInteraction();               // a mask edit: engage
    void noteNonMaskInteraction();            // anything else: disengage
    /* "O" / the Mask attributes band's tint swatch override the rule. The override stands until the
       user's attention actually moves, so it covers the moment it was asked for without
       becoming a sticky mode they have to remember they are in. MW calls it after
       toggling, with the veil's resulting state. */
    void setMaskVeilOverride(bool shown);
    /* Esc from the Develop arbiter: if a mask tool is expanded, collapse it (hide its
       settings, like clicking its caption again) and return true; else false. */
    bool escapeMaskTool();
    /* Leaving Develop for another workflow (Browse ...): disarm every canvas tool the
       dock arms -- WB dropper, Detail picker, Spot brush, Curves sampler, mask tool --
       through the same paths Esc uses, so the buttons and the cursor both reset. The
       Transform panel is MW's (MW::setOperationMode closes it). */
    void cancelCanvasTools();
    QVector<MaskComponent> activeScopeComponents() const;
    /* The active scope's mask-level Edge (EditScope::maskEdge), so the loupe veil grows
       and shrinks the composited mask exactly as the render does. 0 on the Global scope
       and when there is no image. */
    float activeScopeMaskEdge() const;
    /* The active scope's mask-level Halo, so the loupe veil suppresses the halo on the
       composited mask exactly as the render does. 0 on Global and with no image. */
    float activeScopeMaskHalo() const;
    /* The active scope's mask-level Feather, so the loupe veil softens the composited
       mask exactly as the render does. 0 on Global and with no image. */
    float activeScopeMaskFeather() const;
    /* The active scope's mask-level Invert, so the loupe veil shows the inverted mask
       the render composites. false on Global and with no image. */
    bool activeScopeMaskInverted() const;
    /* The active scope's Refine Edge radius and painted strokes, so the loupe veil
       refines the composited mask exactly as the render does. 0 / empty on Global, with
       no image, and while kRefineEdgeEnabled is false. */
    float activeScopeMaskRefine() const;
    QString activeScopeMaskRefineStrokes() const;
    /* "Paint refine area" is ticked: the canvas brush paints the active mask's Refine
       Edge region (EditScope::maskRefineStrokes) instead of a submask. Ends on Esc, the
       untick, opening a submask, or leaving the scope or the image. */
    bool isRefinePainting() const { return refinePainting; }
    void setRefinePainting(bool on);
    /* "Paint missed sky": the canvas brush paints into the open Sky submask, and what is
       sky under each stroke joins it (Develop/skypaint.h). The submask stays open, with
       its settings. Ends on Esc, the button, Done, or anything that closes or changes the
       open submask, the scope or the image. */
    bool isSkyPainting() const { return skyPainting; }
    /* The open submask is a Sky one with sky in it to match. */
    bool canPaintSky() const;
    /* Index into activeScopeComponents() of the tool whose settings are expanded (the one
       the user clicked in the scope panel), or -1. MW tints this component in its own
       color so the user can see the selected tool's share of the mask. */
    int  activeMaskIndex() const;
    /* Display name of a MaskTool (public so MW can label the on-canvas op chip). */
    static QString maskToolName(int tool);
    /* As above, but names an Embedded submask by its matte ("Embedded Person Mask"). */
    static QString maskToolName(const MaskComponent &m);

    /* The current image's stored geometry (for loading the crop overlay), and a setter the crop
       tool calls on commit (writes it into the image's EditStack + marks the sidecar dirty). */
    Geometry currentGeometry() const;
    /* Effects > Kaleidoscope is on show for the ACTIVE scope: Effects expanded,
       Kaleidoscope the chosen effect, that scope's Effects and Kaleidoscope eyes open.
       MW shows the canvas handles while this holds and that scope's kaleidoscope is on
       (MW::syncDevelopKaleidoOverlay). */
    bool kaleidoToolWanted() const;
    /* Effects > Blur is on show for the ACTIVE scope with a type that has handles
       (Motion, Spin, Zoom, Tilt-shift), the blur on and the eyes open -- MW then puts
       its handles on the image (MW::syncDevelopKaleidoOverlay). */
    bool blurToolWanted() const;
    /* A blur handle drag: the active scope's centre (normalized, oriented frame) and
       angle (deg). One merged history row per drag. */
    void setBlurHandles(double x, double y, double angleDeg);
    /* An AI mask's model result (Subject / Background / Sky) landed or changed: the
       Submasks list re-reads it, to mark a submask that found nothing "(null)". */
    void autoMaskResultsChanged();
    /* The active scope's stored params (the kaleidoscope the handles edit). */
    EditParams kaleidoParams() const;
    /* Any scope of the current image has a kaleidoscope on. */
    bool stackHasKaleido() const;
    /* A canvas handle drag: the active scope's centre (normalized in the cropped frame)
       and mirror angle (deg). One merged history row per drag. */
    void setKaleidoHandles(double x, double y, double angleDeg);
    /* Seed the Effects > Kaleidoscope sliders from the active scope's params. */
    void syncKaleidoSliders();
    void     setCurrentGeometry(const Geometry &g);

    /* Per-image edit state (Increment 1). The dock now reflects the CURRENT IMAGE's EditStack
       (loaded from / saved to its XMP sidecar) instead of app-global QSettings. */
    void setCurrentImage(const QString &fPath);   // flush previous, load+show this image's stack
    /* The stored recipe under key changed outside this panel (a version's record
       rewritten by Set Version as Master, or deleted): drop the cached stack, its dirty
       flag and its History, and if key is the current image reload it from the sidecar
       and re-render. Pending edits must already be flushed (FileOps::flushPendingEdits). */
    void forgetImage(const QString &key);
    bool currentIsIdentity() const;               // true if the current image has no edits

    /* Bind the histogram's tone-region slider (created with the scopes, owned by MW): connect its
       drags to the active scope's tone-split params and keep a pointer so image switches push the
       saved positions back into it. */
    void bindToneSlider(ToneRegionSlider *slider);

    /* The image's histogram, drawn behind the Curves panel's plot. Fed from the SAME
       ScopeData MW::updateDevelopScopes builds for the scopes strip, so it costs no extra
       sampling -- but the strip can be hidden while the Curves panel is open, which is
       what wantsScopeData() tells MW so it still takes the sample. */
    void setScopeData(const ScopeData &d);
    void clearScopeData();
    bool wantsScopeData() const;
    void flushImage(const QString &fPath);  // write one image's dirty stack to sidecar
    /* fPath was just rotated by degrees (90 = clockwise): move its recipe's masks,
       spots, crop and quad into the new frame, and drop its developed previews, which
       were rendered in the old one. See Develop/editrotate.h. */
    void rotateImageEdits(const QString &fPath, int degrees);
    void flushAll();                        // write every dirty stack (quit/pre-op)
    bool isDirty(const QString &fPath) const { return dirty.contains(fPath); }

    /* Bring BOTH preview tiers up to date for fPath when the render has already produced
       a faithful frame. Costs a JPEG encode of pixels that were rendered anyway -- it
       never causes a decode or a render.

       This covers an image that was edited in an EARLIER session and merely visited in
       this one: nothing is dirty, so flushImage does not run, and without this such an
       image would never get a preview no matter how often it was opened. Every image
       edited before cached previews existed is in exactly that state.

       The two tiers are updated TOGETHER and the gate tests BOTH, so they cannot drift
       apart -- a thumbnail showing one thing while the loupe placeholder shows another
       would be worse than neither. That does mean visiting an edited image can rewrite
       its sidecar (preview attributes and modifydate only; the recipe is untouched). */
    void topUpDevPreviews(const QString &fPath);

    /* Supplies the cached develop previews written alongside the recipe in flushImage.
       MW registers this at startup and answers from the screen-resolution developProxy it
       already holds, so a preview costs a downscale plus a JPEG encode rather than a
       render. Returns false when fPath is not the image currently proxied -- multi-image
       propagation targets have no proxy, and a stale preview must be cleared rather than
       kept. See Cache/devpreviewcache.h and notes/Documentation.txt.

       thumbJpg  256px JPEG, base64-encoded into the sidecar (winnow:DevelopPreview)
       loupe     the frame for the out-of-band loupe cache, NOT yet encoded: at full
                 sensor resolution the JPEG encode is hundreds of ms, so it runs on
                 devPreviewWriter rather than on the GUI thread (putDevPreviewAsync) */
    /* Does what the develop render is currently producing actually correspond to the
       STORED recipe? It does not when a History row is being hovered (previewActive
       renders a different stack entirely), when the Transform preview eye is off
       (geometry bypassed, so the frame is uncropped and unstraightened), or when the
       Replace eye is off (heals bypassed). A cached preview taken from such a frame
       would be keyed to a recipe it does not depict. See flushImage. */
    bool renderMatchesStoredRecipe() const;

    /* The base64 recipe currently in effect for fPath, or "" when it is identity. Reads
       the in-memory stack, which during the write debounce may be AHEAD of the sidecar --
       so a preview keyed on this is matched against what the user actually sees. */
    QString developBlobFor(const QString &fPath);
    /* The devPreview key of an UNEDITED image's Develop render:
       Metadata::defaultRenderKey when fPath (a version's source) is a raw Winnow
       demosaics and the render really is the sensor decode (G::useRaw -- in Develop,
       "Edit: Embedded Preview" turns it off and renders the camera JPEG, which is not
       the default render). Empty otherwise: a JPEG's file is already its default render. Lets the
       render shown in Develop become the devPreview Browse serves, instead of the
       camera's (often small) embedded preview. */
    static QString defaultRenderKeyFor(const QString &fPath);
    /* The ratio fPath's crop was made at (Geometry::cropAspect), 0 when free or uncropped.
       The exporter derives the short edge from it (ImageExporter::OutputSize). */
    double cropAspectFor(const QString &fPath);

    /* May a preview write (topUpDevPreviews, MW's devPreview builder) rewrite fPath's
       sidecar recipe? Not when loading it REPAIRED the stack (masks dropped, values
       clamped): those writes re-serialise the in-memory stack, so merely viewing the
       image would make the repair permanent. Only an edit (flushImage) may. */
    bool sidecarRecipeRewritable(const QString &fPath) const
        { return !repairedStacks.contains(fPath); }

    /* Settings migration (Develop/developschema.h): the schema version fPath's recipe
       was migrated FROM when it was read this session, or 0 when it was current, not
       read yet, or the user dismissed the note. MW shows the Develop alert row
       "Settings updated for this version of Winnow" from it. A migrated stack is NOT
       held back from preview writes the way a repaired one is: migration keeps the look,
       and blocking the write would strand the image on a stale grid thumbnail. */
    int  migrationNoteFor(const QString &fPath) const;
    void dismissMigrationNote(const QString &fPath);
    /* The user-facing change lines for fPath's migration (empty when none). */
    QStringList migrationSummariesFor(const QString &fPath) const;

    using DevPreviewProvider =
        std::function<bool(const QString &fPath, QByteArray &thumbJpg, QImage &loupe)>;
    void setDevPreviewProvider(DevPreviewProvider provider);
    /* Block until every queued loupe-tier write has reached DevPreviewCache. Called after
       a flushAll that must be COMPLETE on disk: quit, and the FileOps flush hook (a write
       landing after a rename or delete would file a preview under a path that is gone). */
    void waitForDevPreviewWrites();

    /* Preset AUTO SETTINGS for an image whose pre-develop base is not in memory (see the
       "Preset Auto settings" block in the private section). MW supplies it: decode fPath
       off the GUI thread, run AutoTone::ApplyPresetAutos on `base` (its merged scope-0
       params) and call done ON THE GUI THREAD -- ok false when the image could not be
       decoded or a requested step could not run, solved holding whatever did. */
    using AutoSolveDone = std::function<void(bool ok, const EditParams &solved)>;
    using AutoSolver = std::function<void(const QString &fPath, const EditParams &base,
                                          bool wb, bool tone, AutoSolveDone done)>;
    void setAutoSolver(AutoSolver solver) { autoSolver = std::move(solver); }

    /* ---- Multi-image editing (edits apply to the whole selection) -------------------
       When more than one image is selected, a Global adjustment made on the current
       image is copied to every other selected image (Lightroom's Auto Sync). See the
       "Multi-image editing" block in the private section for the rules.

       flushPropagation applies whatever is queued RIGHT NOW instead of waiting for the
       debounce. MW calls it whenever the selection changes (the queued batch belongs to
       the selection that was live when editing started, so it must land first) and
       before any operation that reads the sidecars.

       selectedEditCount is what the Develop dock's amber warning row reports: how many
       the next edit will touch (1 = just the current image). It is 0 when there is no
       current image to edit from -- notably a VIDEO current item, where MW sets the
       current path empty.

       selectedStillCount ignores the current item entirely: how many developable stills
       are in the selection, whatever the current item is. The alert rows need it for the
       mixed case (video current + stills selected), where selectedEditCount is 0 and
       would otherwise report nothing at all. */
    void flushPropagation();
    int  selectedEditCount() const;
    int  selectedStillCount() const;

    /* The scope combo (scopes + scope actions) and its eye live in a gradient header
       widget ABOVE this tree (see ScopeHeader). Bind it once; this class drives its
       combo/eye and handles its signals. */
    void bindScopeHeader(ScopeHeader *header);

    /* The raw-decode controls (Edit source / Demosaic / Denoise) live in a RawPanel above
       the scope bar, not in the tree. Bind it once; this class handles its signals and
       pushes state back via syncRawPanel(). */
    void bindRawPanel(RawPanel *panel);

    /* The mask build-up panel, below the scope bar. Bind it once; this class drives it
       and owns the mask model. */
    void bindMaskPanel(MaskPanel *panel);

    /* ---- Pixel layers (Develop/Layers/developlayers.cpp) ----
       The panel under the bar while a pixel layer is active. Bind it once. layerFrame is
       the photo's full size, oriented and uncropped: MW supplies it, because the recipe
       holds positions as fractions of it. */
    void bindLayerPanel(LayerPanel *panel);
    std::function<QSizeF()> layerFrame;
    /* Any photo's, loaded or not. Good for its shape; its size may be off by a few px. */
    std::function<QSizeF(const QString &)> photoFrame;
    bool activeIsPixelLayer() const;
    QString activeLayerName() const;
    PixelContent activePixels() const;
    QVector<PixelContent> pixelLayers() const;            // the current image's, hidden too
    int  layerTool() const { return layerToolMode; }      // LayerTool::Mode
    void sendLayerBrush();                        // the brush in hand, to panel, canvas
    /* New Layer > Masks (MW::addNewLayerMenus): the mask tools as the items of a menu,
       and a new mask with the one chosen there. */
    void addNewMaskItems(QMenu *menu);
    void newMaskWith(const QAction *chosen);
    /* On a layer still to be made, whatever is selected: New Layer > Annotations. */
    void paintNewLayer();
    void newText();
    void newShape(int type);                      // a ShapeEdit::Type
    void drawShape(int type);                     // ...on the selected layer, if it can be
    /* Does the next shape, or text, go on the selected layer, or make one? */
    bool drawsOnActive() const;
    bool addsTextToActive() const;
    bool addsToActive(int tool) const;            // LayerTool::Paint, Text or Shape
    /* The layers another annotation of a tool's kind can go on, as the Layers list has
       them, and why one of them cannot take it now (empty = it can). */
    struct AnnotationLayer {
        QString name;
        bool    active;
        QString why;
    };
    QVector<AnnotationLayer> annotationLayers(int tool);
    /* A new one on the layer called that, or on one of its own when that is empty.
       shape: a ShapeEdit::Type, for the Shape tool. */
    void annotate(int tool, int shape, const QString &layer);
    /* Move to New Layer, Merge with Layer Below (developregroup.cpp). */
    DrawnCommands drawnCommands() const;
    void moveToNewLayer();
    void mergeWithLayerBelow();
    /* The annotations (texts, shapes or strokes of paint) selected on the photo with no
       tool in hand (developselect.cpp), by their place on the selected layer. */
    QVector<int> selectedItems() const;
    QVector<LayerItems::Layer> selectedElsewhere() const;   // and those on other layers
    void deleteSelectedItems();                   // on all of them
    void selectNoItems();
    int  nextShapeType();                         // what Shift+U draws: the last one
    QColor layerPaintColor() const { return paintColor; }
    void showPaintThumbs();                       // their strokes have been read
    /* A new pixel layer on fPath's stack, made active; false when fPath is no longer the
       current image.
       above: the layer it goes directly over ("Global" = Base). On top if that is gone.
       copiedFrom: the mask its pixels were copied from (PixelCopyJob::from). The layer
       goes directly over that mask, or in its place when it adjusts nothing. *instead
       says which. */
    bool addPixelLayer(const QString &fPath, const PixelContent &content,
                       const QString &name, const QString &action, const QString &above,
                       const EditScope *copiedFrom = nullptr, bool *instead = nullptr);
    /* What "Copy to New Layer" and "Copy Cutout" take: the picture as it is up to and
       including the active mask, where that mask covers it. submask: where that one of
       its submasks does, by itself; -1 = the whole mask. */
    struct PixelCopyJob {
        StackRenderJob job;             // the recipe cut off there; no crop, no folds
        StackRenderJob::Scope mask;     // the coverage (its Opacity is not part of it)
        EditScope from;                 // the mask as it was then
        QString type;                   // "Subject": the (first) submask's, for its name
    };
    /* False = *why for the user. */
    bool pixelCopyJob(PixelCopyJob &out, QString *why, int submask = -1);
    /* MW stored `was`'s brush strokes, packed, in strokeAsset. */
    bool strokesPacked(const QString &fPath, const PixelContent &was,
                       const QString &strokeAsset);
    /* ...or one that is there being dragged, which holds the strokes it began on too. */
    bool layerStrokeUnderWay() const { return layerStrokeOpen || !itemDrag.of.isEmpty(); }

    /* ---- Baked layers (developbake.cpp): the photo and the layers up to one of them
       as a single full-frame pixel layer. ---- */
    struct BakeJob {
        StackRenderJob job;             // what is baked; no crop, no folds
        QString key;                    // PixelContent::bakedFrom
        QString under;                  // the layer it goes directly over
        QString again;                  // the baked layer it replaces; empty = a new one
        PixelContent was;               //   ...and that one's content
        int     layers = 0;             // how many are in it, Base not counted
        bool    stay = false;           // keep the active layer active
        bool    beforeLook = false;     // PixelContent's: render it that way
    };
    /* index: the last layer to take in, -1 = all; again: the baked layer to make again.
       False = *why for the user. */
    bool bakeJob(int index, bool again, BakeJob &out, QString *why);
    /* The picture is stored: put it in the stack. False when it has nowhere to go. */
    bool addBaked(const QString &fPath, const BakeJob &q, const PixelContent &picture,
                  QString *name);
    void bindLayerNotice(LayerNotice *notice);
    void setBakingLayers(bool baking);
    /* TEST HOOKS (MW::runDevelopStressTest): what the line under the Layers bar says, its
       buttons, and the History step a nudge leaves out. */
    enum class NoticeKind { None, Offer, Lost, Stale, Covered };
    NoticeKind selfTestNotice() const { return noticeKind; }
    void selfTestAnswerNotice(bool primary) { onLayerNotice(primary); }
    void selfTestNoteEdit() { noteEdit("Exposure"); }   // after selfTestNudgeAdjustment
    /* A full-size render spent ms on what is under the layer called above (MW). Slow
       enough, and the panel offers to bake it. */
    void setCostUnder(const QString &fPath, const QString &above, qint64 ms);
    /* Why an asset cannot be drawn ("" = it can), shown in the panel. */
    void setLayerProblem(const QString &asset, const QString &problem);
    bool hasLayerThumb(const QString &asset) const { return layerThumbs.contains(asset); }
    void setLayerThumb(const QString &asset, const QImage &thumb);
    /* Keyed by the mask's name, which is unique within an image. */
    void setMaskThumbs(const QString &fPath, const QHash<QString, QImage> &thumbs);
    /* Every asset some recipe, version or History step of source still needs. *complete
       false = something could not be read, so nothing may be deleted. */
    QSet<QString> layerAssetsInUse(const QString &source, bool *complete) const;

    /* Right-click ANYWHERE in the Develop dock, not just in this tree. The dock container
       is watched for the ContextMenu events its children let through (only the scopes
       strip and this tree answer their own), and the menu is built for the section the
       click landed in -- see showPanelContextMenu. Transform is bound here because its
       reset lives on that panel; it may be null. */
    void bindPanelContextMenu(QWidget *container, TransformPanel *transform);

    /* Size the tree to its CONTENT instead of scrolling internally: it is a detail of the
       scope bar (ScopeHeader::EditsDetail) and the dock's own QScrollArea does the
       scrolling. Off (the default) leaves it a stretch widget with its own scrollbars. */
    void setFitToContentHeight(bool on);
    QSize sizeHint() const override;
    QSize minimumSizeHint() const override;

    /* The History dock's list (owned by MW, lives in its own dock). Bind it once; this
       class owns the DevelopHistory model it views and answers its hover/click. */
    void bindHistoryView(HistoryView *view);

    /* The Presets dock's list (owned by MW, lives in its own dock). Bind it once; this
       class owns the DevelopPresets store it views and answers its hover/click and its
       New / Update / Rename / Delete requests. */
    void bindPresetsView(PresetsView *view);

    /* History hover: show entry i's state in the loupe WITHOUT touching the stored stack
       or the sliders (previewStack overrides what stackJob/editParams report). The caller
       renders the PROXY only -- hovering must not spin up full-res settle renders. */
    void previewHistoryEntry(int index);
    void endHistoryPreview();
    /* History click: make entry i the current state -- restore its EditStack, rebuild the
       panel, mark the sidecar dirty and re-render. Steps after it are discarded by the
       NEXT edit (see DevelopHistory::record). */
    void applyHistoryEntry(int index);
    /* Edit > Undo / Redo in Develop (Cmd+Z, Cmd+Shift+Z): step the current image's
       History one entry back (delta -1) or forward (+1) -- exactly the revert a click on
       that row makes, linked multi-image steps included. historyStepText names the step
       that would be undone (the current entry) or redone (the next one); empty when
       there is none. */
    bool canStepHistory(int delta) const;
    QString historyStepText(int delta) const;
    bool stepHistory(int delta);
    /* The History model, for MW to refresh Edit > Undo when it changes. */
    DevelopHistory *historyModel() const { return history; }

    /*
        BEFORE / AFTER ("\" in Develop mode, Develop > Before / After).

        Before is the image with NO develop edits -- a SYNTHESIZED identity stack
        (originalStack), not a history entry. After is the state currently applied, which
        is just the stored stack. The key flips between the two and the popup names which
        one is up.

        It rides the SAME previewStack override the History hover uses, so the stored
        stack, the sliders and the history itself are never touched, and
        renderMatchesStoredRecipe keeps the Before frame out of the devPreview cache. Two
        things set it apart from a hover:

          o it LATCHES. Nothing takes it down but another "\", an edit, a navigation, or
            a tool that wants the canvas (mask / spot). clearBeforeAfterLatch is what
            every one of those routes through, so the flag can never outlive the override
            it describes.
          o it renders the FULL path (paramsChanged, proxy + settled full-res) rather than
            the hover's proxy-only render: a comparison the user holds on screen and zooms
            into has to be crisp on both sides, where a cursor passing down a list does
            not.
    */
    void toggleBeforeAfter();
    bool isShowingBefore() const { return beforeAfterActive; }
    /* The Before image: this image with no develop edits at all -- DevelopHistory::
       originalStack, the same state as History's "Original" row (entry 0, which is never
       advanced or replaced). A default EditStack carrying one Global scope IS the unedited
       render by construction: default params, empty (= default) camera profile, identity
       geometry and no spots -- so the crop and the spot heals come off for the comparison
       too, and Before is the whole original frame, unhealed. */
    EditStack originalStack() const;
    /* Index (into the active scope's submasks) of the in-progress, uncommitted submask.
       MW composites it into the veil with the PREVIEWED op (pendingMaskOp), so the
       overlay shows the outcome. -1 when nothing is being defined. */
    int pendingMaskIndex() const { return pendingIdx; }
    /* Index (into activeScopeComponents()) of the submask the user is WORKING ON -- the
       pending one if there is one, else the one re-opened from the list. The veil shows
       only the outcome; this index drives the contour flashed along the submask's
       boundary when it is selected and the on-canvas op chip. Its footprint is seen
       by hovering its row (hoveredSubmaskIndex). -1 when nothing is open. */
    int focusSubmaskIndex() const { return pendingIdx >= 0 ? pendingIdx : selectedMaskIndex; }
    /* The submask row the cursor rests on in the Mask panel
       (SubmaskList::hoveredChanged), or -1. While it is set, the veil shows THAT
       submask's own footprint at full strength over a faint copy of the outcome, even
       with the overlay toggled off.
       A view only: no selection change, no history, no engagement. Index into the
       active scope's components, validated here so a stale row cannot reach MW. */
    int hoveredSubmaskIndex() const;
    void setHoveredSubmask(int index);        // SubmaskList::hoveredChanged
    /* The scope the dock is editing (0 = Global). MW keys the veil's outline flash on
       (image, scope, focus submask), so a change of any of them shows the outline again. */
    int activeScopeNumber() const { return activeScopeIndex; }
    /* The image the dock's state (active scope, open submask) belongs to. It can lag the
       image on screen -- the dock stops following navigation while it is hidden -- so a
       caller drawing that state over the loupe checks it against dm->currentKey. */
    QString currentPath() const { return currentImagePath; }
    /* The op the overlay AND the render are currently previewing for the pending submask
       (MaskOp: 0 Add, 1 Subtract, 2 Intersect). Not written into the component until
       commit. */
    int pendingMaskOp() const { return pendingOp; }
    /* The op the overlay composites for the FOCUS submask (focusSubmaskIndex): the
       previewed pendingMaskOp while it is pending, its own committed op once it has
       landed, Add for the first submask and when nothing is open. Use this, not
       pendingMaskOp, to ask "does a stroke on the open submask add coverage?" --
       pendingMaskOp falls back to Add the moment a submask lands, which made a landed
       Subtract submask's strokes look like Add strokes. */
    int focusSubmaskOp() const;
    /* Set by MW's modifier arbiter (Opt = Subtract, Shift+Opt = Intersect) while a
       submask is being defined: re-previews the veil, the render and the on-canvas op
       chip. Releasing it falls back to the LATCHED op, not to Add (see latchMaskOp). */
    void setPendingMaskOp(int op);
    /* The user began SHAPING the submask (brush/object stroke, handle drag): the modifier
       held at that instant becomes what this submask DOES, and it survives the key
       being released. Without this, letting go of Opt turned the subtract just painted
       back into an add -- and the add is what got committed, changing nothing on
       screen. */
    void latchMaskOp();
    /* The combine op the LIVE keyboard state means: Opt = Subtract, Shift+Opt =
       Intersect, neither = Add. The ONE place that mapping exists -- the button label,
       the veil preview and the commit all read it, so they cannot disagree. */
    static int maskOpFromModifiers();
    /* Is the open submask a Refine Brush? Its mode is set by the Mode row only, so MW
       skips the modifier op preview for it (syncPendingMaskOp). */
    bool isRefineBrushOpen();
    /* SHARPENING MASK PREVIEW (Detail panel), as Lightroom's Alt-drag does it. Sharpening's
       Masking slider gates the effect by local edge strength, and which pixels survive
       that gate is invisible in the result until you are at 1:1 on the right part of the
       frame. Holding Opt while DRAGGING Masking replaces the photo with the gate in
       grayscale -- white sharpened, black protected.

       Momentary and read from the LIVE state, like the mask combine modifiers: active
       means Opt is down AND the Masking slider's handle is held. MW polls it on every Opt
       edge and mouse press/release (syncSharpenMaskPreview) and builds the image. */
    bool sharpenMaskPreviewActive() const;
    /* True while the mask panel is up (a submask is being defined). */
    bool isMaskPanelOpen() const { return maskPanelOpen; }
    /* True while ANY submask is open in the panel -- a pending one OR one re-opened from
       the submask list. Wider than isMaskPanelOpen: Return/Esc and the Shift-scope
       readout apply to both, only the discard/commit semantics differ. */
    bool isSubmaskOpen() const { return selectedMaskIndex >= 0; }
    /* Show the open tool's [?] at the top of the submask settings, for tools with a
       help page of their own. */
    void syncAttributeScopeLabel();
    /* Fold the pending submask into the mask with the op currently being previewed.
       keepVeil leaves the red coverage overlay up, which is what the automatic commit
       wants: the submask stays open and the user is still editing it, so the veil must
       not vanish under them. The veil drops when the editing SESSION ends, in
       closeSubmaskEditing(). Reached from Return and from the settle timer. */
    void commitPendingMask(bool keepVeil = false);
    /* Land the pending submask NOW instead of waiting out the settle timer: called by
       anything that leaves the scope or the image it belongs to. Commits it if there is
       anything worth keeping, drops it silently if not (pendingMaskCoversNothing). No
       prompt -- committing is automatic, so there is no third answer to ask for. */
    void flushMaskAutoCommit();
    /* Return: the user says they are done with the open submask. Lands it if it is still
       inside its settle window, then ends the editing session (handles off the canvas,
       veil down). Nothing open -> nothing to do. */
    void finishSubmaskEditing();
    void finishMaskTool();          // Return, Done: the brush in hand, else the submask
    /* The Paint missed sky button, and the line on the photo's submask chip. */
    void setSkyPainting(bool on);
    /* A brush/object stroke started (true) or finished (false). The settle timer must
       not fire under the user's hand mid-stroke, so a stroke stops it and the stroke's
       end re-arms it. Driven by ImageView::maskStrokeStateChanged via MW. */
    void setMaskStrokeActive(bool painting);
    /* True when committing the pending submask would achieve nothing -- it covers no
       pixels (an unpainted Brush/Object, an unsampled Color Range). The settle timer
       and flushMaskAutoCommit drop those instead of committing them. Any other picked
       tool is a real mask and is kept, touched or not. */
    bool pendingMaskCoversNothing(const MaskComponent &m) const;

    /* Enable/disable the WHOLE Develop panel so it "looks" disabled, not just the dock
       frame. Greys the property tree (caption text, which the delegate paints from the
       per-item UR_isEnabled role, plus every persistent editor and user interaction) and
       the ScopeHeader band above the tree. MW pairs this with developDock->setEnabled()
       so the dock frame and scopes grey out as well. */
    void setPanelEnabled(bool enabled);

    /* Sync the raw "Edit: Raw / Embedded Preview" selector (added under the scope header for raw
       files only) with G::useRaw. Called by MW::toggleUseRaw so the status-bar useRaw button and
       this selector always agree; also toggles the visibility of the Demosaic / Denoise raw rows. */
    void syncEditRaw(bool useRaw);
    void refreshSliderLayout() override;    // + re-fit the content height
    /* Menu "Above:below sliders" (Scope header [:] and the dock context menu): set the
       Develop-only slider layout override, persist it and re-lay the Develop trees. */
    void setDevelopSlidersAboveBelow(bool on);
    /* The Layers bar's arrow: all the layers listed under the bar, or the bar on one
       line with only the selected one. Persisted. */
    void setShowLayersList(bool on);

protected:
    /* PropertyEditor::mousePressEvent does not select rows (it only handles expand/collapse), so we
       toggle the clicked mask tool ourselves (reveal/hide its settings children) and return. */
    void mousePressEvent(QMouseEvent *event) override;
    /* A double-click resets the slider to default (base class) but Qt then moves focus to
       the tree; re-focus the slider so the caption double-click keeps the row lit. */
    void mouseDoubleClickEvent(QMouseEvent *event) override;
    /* Suppress the native branch indicator; every expandable Develop row draws its own
       winnow arrow via the delegate, so the native triangle is redundant.
       rootIsDecorated stays true. */
    void drawBranches(QPainter *painter, const QRect &rect,
                      const QModelIndex &index) const override;
    /* Close the block with the rule every Develop panel carries along its bottom edge,
       just under the last row. Drawn over the rows, after the base paint. */
    void paintEvent(QPaintEvent *event) override;
    /* Fit mode only: the tree never scrolls itself, so pass the wheel out to the dock's
       scroll area instead of letting QAbstractScrollArea swallow it. */
    void wheelEvent(QWheelEvent *event) override;
    /* A width change can re-wrap delegate rows, changing the content height. */
    void resizeEvent(QResizeEvent *event) override;
    /* Centre the Curves plot (and the split handles under it) in the PANEL rather than in
       their tree cell -- see the definition. */
    void updateEditorGeometries() override;
    /* The Curves plot's visibility is one of the conditions gating the canvas point
       picker, and hiding/showing the dock moves it without touching any of our own
       state -- so re-evaluate it here (see updateCurvePickState). */
    void showEvent(QShowEvent *event) override;
    void hideEvent(QHideEvent *event) override;

public slots:
    void itemChange(QModelIndex idx) override;
    /* BodyBaselineLearner::learned: re-render the panel's image if it is an unedited
       image of that body (Develop/bodybaseline.h). */
    void onBodyBaselineLearned(const QString &model);
    /*
        The image's scene-linear WorkingImage (and with it its color characterisation,
        WorkingImage::cam) has landed in WorkingImageCache.

        WHY THIS EXISTS. The Temp/Tint row resolves through cam, but the dock is pointed
        at a new image from MW::fileSelectionChange -- at SELECTION, a second or so before
        the raw decode finishes. currentCam() is a cache PEEK, so at that moment it
        returns a default (invalid) CameraColor and WhiteBalance::resolve falls back to
        its literal 6500 K / 0. Nothing re-read it when the decode landed, so the row then
        stayed at 6500/0 for that image no matter what the camera had metered.

        EDGE-TRIGGERED on cam becoming valid, and a no-op for any other path, because
        MW::renderDevelopPreview calls this on EVERY render -- including mid-drag, where
        re-pushing slider values would fight the user's hand.
    */
    void onWorkingImageReady(const QString &fPath);
    /* ImageView reports new mask geometry (dragged overlay) as the active tool's paramsJson. */
    void setActiveMaskParams(const QString &paramsJson);
    /* Segmenter. setSegmenterDetail: the canvas stepped the Detail level ([ / ]) --
       store the preference and show it in the panel row. setSegmenterNote: MW's word on
       the object search (progress, then how to use it, or why it cannot run); shown in
       the panel while a Segmenter submask is open (syncSegmenterNote). */
    void setSegmenterDetail(int level);
    void setSegmenterNote(const QString &text);
    /* Re-assert the overlay for the active tool (e.g. when the Develop dock becomes visible). */
    void refreshMaskEdit() { updateMaskEdit(); }
    /* ImageView changed the brush size via keyboard ([ ]) or a two-finger drag; sync the
       dock. */
    void setActiveBrushSize(double size);
    /* ImageView changed the feather of a gradient / brush mask (Shift + wheel); sync the
       dock slider, persist and re-composite. */
    void setActiveMaskFeather(double feather);
    /* ImageView dragged a Linear Gradient end handle, which sets its feather: store it
       and sync the slider only -- the drag's geometry emit (setActiveMaskParams)
       re-composites and owns the history entry. */
    void syncActiveMaskFeather(double feather);
    /* ImageView reported the Linear Gradient's rotation (opened, or an end handle was
       dragged): sync the Rotation slider only. */
    void syncActiveMaskAngle(double deg);
    /* ImageView toggled auto-mask ("A"); sync the dock checkbox. */
    void setActiveBrushAutoMask(bool on);
    /* Re-read the sharpening-mask-preview state (Opt edge, mouse press/release, app
       activation) and emit sharpenMaskPreviewChanged when it flips, so MW builds or drops
       the preview. */
    void syncSharpenMaskPreview();
    /* ImageView showed/hid the mask overlay tint; sync the scope menu's check state. */
    void setMaskOverlayShown(bool shown);
    /* Set the overlay color / grayscale-under-the-veil flag (the Mask attributes band tint
       button's context menu): updates G::, persists and asks for the matching redraw --
       a color needs the veil rebuilt, grayscale is view-only. */
    void setMaskOverlayColor(const QColor &c);
    void setMaskOverlayGrayscale(bool on);

    /* Regenerative spot fill. onSpotToolToggled arms/disarms spot-brush mode (from the
       Develop action-row button); onSpotStrokeCommitted takes one finished stroke and
       appends it as a FillSpot to the current stack. */
    void onSpotToolToggled(bool active);
    void onSpotStrokeCommitted(const QString &paramsJson);
    void onSpotRemoveRequested(int index);      // a pin was clicked -> drop that spot
    /* A Heal / Clone source pin was dragged to a new normalized offset. */
    void onSpotSourceMoved(int index, QPointF offset);
    /* A render of fPath landed: give each Heal / Clone spot that has no source yet the
       one the engine chose (LamaFill::autoSource), so its source pin can be shown and
       moved. Not a History step -- the heal on screen is unchanged. Returns true when
       a source was written (the recipe changed). */
    bool adoptSpotSources(const QString &fPath);
    bool isSpotActive() const { return spotMode; }   // for the action-row Replace button
    /* Replace panel preview eye: false renders WITHOUT the spot heals (non-destructive
       bypass, like the Transform eye); the spots stay in the stack. Session-wide. */
    void setSpotsShown(bool shown) { spotsShown = shown; }
    bool isSpotsShown() const { return spotsShown; }
    /* Fill Replace panel, Spot tool: Copy all spots / Paste all spots. Copy holds the
       current image's Spot-tool repairs (kind "spot") for the session; Paste APPENDS
       them to every selected image (the current one included), skipping a spot an
       image already has, as one linked History step per image changed. Spots are
       stored in normalized image coordinates, so they land at the same place in each
       frame -- the sensor-dust case. spotCountsChanged keeps the panel's counts. */
    void copySpots();
    void pasteSpots();
    int  copyableSpotCount() const;               // Spot-tool repairs on this image
    int  copiedSpotCount() const { return int(spotClipboard.size()); }

    /* ---- ScopeHeader widget handlers (the scope dropdown + buttons above the tree) ---- */
    void onScopeSelected(const QString &name);    // dropdown picked a different scope
    void renameActiveScope();                     // [R] rename (dialog); Global cannot be renamed
    void renameActiveScopeTo(const QString &name);  // rename in place (the combo's own edit)
    void duplicateActiveScope();                  // menu: copy the mask, "<name> duplicate"
    void resetActiveScope();                      // header reset: scope back to defaults
    /* Menu "Reset all edits": wipe the WHOLE recipe -- every scope and mask, the
       crop/warp geometry and the spot heals -- and clear the sidecar record, for EVERY
       selected image. Confirmed, and undoable: one linked History step per image. */
    void resetAllEdits();
    void newScope();                              // M: tools menu, then a mask with one
    void toggleSelectionTool(int tool);           // L, Shift+L: a new Lasso / Marquee mask
    void deleteScope();                           // [-] remove the selected scope (not Global)
    /* The combo's drag-to-reorder: move mask scope from -> to (both >= 1). The active
       scope stays active wherever it lands. One History step; per image only. */
    void moveScope(int from, int to);
    /* Pop the mask tools menu and begin the chosen tool, combining with the mask by op
       (MaskOp; the Submasks band's [+] [-] [n] pass theirs, everything else adds). */
    void showMaskMenu(int op = int(MaskOp::Add));
    void onScopePreviewToggled(bool shown);       // [E] show/ignore the whole scope
    void onScopeEnabledToggled(int index, bool on); // the scope bar's show/hide eye
    void setTreeCollapsed(bool collapsed);        // > hide/show this tree (the scope's items)
    void howThisWorks();                          // Develop help
    /* section: an anchor on the page, to open it there. */
    void layersHelp(const QString &section = QString());        // image layers: the [?]
    void annotationsHelp(const QString &section = QString());   // text, shapes, paint
    /* ---- Pixel layers: the canvas tool's gestures and the panel's edits ---- */
    void setLayerTool(int mode);                  // LayerTool::Mode; Off puts it away
    void setLayerBrush(double size, double feather);
    void onLayerPlaced(const PixelContent &content, bool done);
    void onLayerField(int field, double value);
    void onLayerStroked(const QJsonObject &stroke, bool done);
    void onLayerToolFinished(bool revert, const PixelContent &start);
    /* developedge.cpp: Clean edge. A stroke of -1 = the whole edge. */
    void onEdgeStrokeChosen(int i, bool inPanel);
    void onEdgeOpacity(int percent);
    void onEdgeStrokeDelete();
    void onItemClicked(int i, bool toggle);       // developselect.cpp
    void onItemElsewhereClicked(const QString &layer, int i, bool toggle);
    void onNewWanted(int tool, int shape);        // the panel's New button
    void onItemsPointed(const QVector<int> &at);  // the pointer is on them there
    void onItemsChosen(const QVector<int> &at);   // the panel's Select menu
    /* A text or shape changed by its handles; i = its place on the layer, -1 = the text
       in hand. */
    void onItemPlaced(int i, const PixelContent &content, bool done);
    void onItemsMoved(QPointF by, bool done);     // the selected ones, from onItemsGrabbed
    void onItemsGrabbed();
    void onItemsNudged(QPointF by);               // those, or the ones in the Shape tool
    void onItemsAligned(int how);                 // the same; LayerItems::LineUp
    void onNextItem(bool back);                   // Tab, with or without the Shape tool
    void onShapeTaken(int i);                     // one of several in the Shape tool
    /* developtext.cpp */
    void onTextPressedAway(QPointF photo, bool onPicture);
    /* Double-clicked, with no tool in hand. No layer = the selected one. */
    void onTextOpened(const QString &layer, int i);
    void onTextCaret(int anchor, int position);
    void onTextWord(int position);
    void onTextBoxEntered();
    void onTextEdited(const QString &words);
    void onTextStyle(int field, const QVariant &value);     // DrawingPanel::Field
    /* developshapes.cpp */
    void onShaped(const PixelContent &content, bool fresh, bool done);
    void onShapeClicked(QPointF photo, double reach);
    void onShapeDelete();
    void onShapeStyle(int field, const QVariant &value);    // ShapePanel::Field
    void onStrokeStyle(int field, const QVariant &value);   // StrokeItems::Field
    void setPaintColor(const QColor &color);
    /* Section help: every band [:] menu ends with "<section> help", opening that
       section's own page (Docs/develop<section>help.html). sectionHelp takes a PV_*
       group; editsHelp / submasksHelp serve the two bands that are not tree sections. */
    void sectionHelp(int group);                  // Basic / Curves / ... section help
    void editsHelp();                             // Edits (scope list) band help
    void submasksHelp(const QString &section = QString());
                                                                   // Submasks band help (the submasks page)
    void maskToolHelp();                          // selected submask's [?] (Lighting, Refine Brush)
    void rawHelp();                               // Raw panel help ([?] and its context menu)
    void transformHelp();                         // Transform panel help ([?] and its context menu)
    void spotHelp(int tool = -1);
                                                                   // Replace tools help (menu + panel [?])
    void patternCropHelp();                       // Effects > Patterns "Crop warning"
    void versionsHelp();                          // "What changed" on the settings-updated alert

    /* ---- Develop presets (the Presets dock) --------------------------------------
       saveDevelopPreset snapshots the current image's develop state into a named preset:
       it opens the Save Develop Preset checklist dialog (name, source scope, the ticked
       settings) and hands the result to the DevelopPresets store. No-op with a message
       when there is no current image or it has no edits. Reached via Cmd+Shift+N, the
       Develop dock context menu and the Presets dock's [+]. The dialog also asks for the
       preset's CATEGORY (or a new one); saveDevelopPresetIn pre-selects one (a category
       header's "New Preset in ..."), otherwise the last category used this session.

       previewPreset / endPresetPreview are the Presets list's HOVER: show the preset
       applied on the loupe without touching the stored stack or the sliders (the same
       previewStack override History uses). applyPreset is the CLICK: merge the preset
       into the ACTIVE scope for real, rebuild the panel and record one history step.
       updatePresetFromCurrent / renamePreset / deletePreset serve the list's context
       menu. */
    void saveDevelopPreset();
    void saveDevelopPresetIn(const QString &category);
    void previewPreset(const QString &name);
    void endPresetPreview();
    void applyPreset(const QString &name);
    void updatePresetFromCurrent(const QString &name);
    void renamePreset(const QString &from, const QString &to);
    void deletePreset(const QString &name);

    /* ---- Copy / Paste develop settings (Lightroom's Copy Settings / Paste Settings) --
       An UNNAMED preset, and deliberately the same machinery: copyDevelopSettings opens
       the same checklist (in Copy mode -- no name field), captures the ticked settings
       from the chosen scope with the same buildPreset, and stores them in the develop
       clipboard; pasteDevelopSettings merges that buffer into the ACTIVE scope of the
       current image with the same mergePreset + one history step, exactly as applying a
       preset does. So copy/paste inherits every preset rule: only what you ticked is
       written, the target is the active scope, per-image items go to scope 0 / the
       geometry, spots append, and the mask does not travel.

       hasCopiedSettings / copiedSettingsSource drive the menu's enabled state and its
       tooltip ("Paste 'Basic' settings from IMG_1234.NEF"). */
    void copyDevelopSettings();
    void pasteDevelopSettings();
    bool hasCopiedSettings() const;
    QString copiedSettingsSource() const;   // file name copied from, or empty

    /* ---- Last edited image (Lightroom's Previous) ----------------------------------
       The Develop dock's bottom row applies the most recently edited OTHER image's
       settings to the current selection, without the Copy checklist. The source is
       tracked in noteScopeEdit, so every edit path counts: lastEditedPath is the image
       of the latest real edit, priorEditedPath the distinct one before it, and
       lastEditSource() is whichever of the two is not the current image (empty if
       neither, or if its recipe is identity). Session scoped, like the clipboard.

       applyLastGlobal: Paste with every checklist item ticked -- the Global scope plus
       the per-image items (crop, level, warp, spots, lens, raw NR), through the same
       applyPresetObject. Mask scopes stay per image, the preset rule.
       applyLastWhole: the target's WHOLE EditStack becomes the source's, mask scopes
       included. Linked AI scopes keep their link, and each image's model redraws them
       from its own pixels; brush, gradient and object masks land where they were placed
       on the source. Both are one history step per image and reach the selection. */
    void applyLastGlobal();
    void applyLastWhole();
    QString lastEditSource() const;
    /* Cmd/Ctrl+U in Develop (Lightroom's Auto): the Basic panel's Tone > Auto button.
       Where the button would be greyed (a mask scope, no image) the reason is told in
       a popup instead, since a key has no disabled state to show. */
    void autoToneFromKey();

    /* ---- White balance (Basic panel, above Temp) ---------------------------------
       The dropper: ImageView reports the normalized point the user clicked, and
       onWbSampled reads that pixel out of the pre-develop WorkingImage and solves the
       (Kelvin, tint) that makes it neutral -- Lightroom's behaviour. cancelWbDropper
       disarms without sampling (Esc, image change, another tool). */
    void onWbSampled(double nx, double ny, bool skin);
    void cancelWbDropper();
    void toggleWbDropper();         // "W" in Develop mode, and the row's dropper button
    bool isWbDropperActive() const { return wbDropperActive; }

    /* ---- Curves panel pointer sample ---------------------------------------------
       The Curves counterpart of the WB dropper: a toggle in the Curves panel that, while
       armed, marks the pixel under the mouse pointer on the tone curve. Unlike the
       dropper it takes nothing and changes nothing -- it is a readout, so it does NOT
       arm a mode in ImageView, does not own the click, and stays armed until it is
       turned off. MW already reports the hovered pixel for the scopes' readout marker
       (MW::onImageCursorPos, from ImageView::cursorImagePos); setCurveSample is fed from
       that same sample, and clearCurveSample from cursorLeftImage.

       wantsCurveSample gates it: armed AND the plot actually on screen (the panel can be
       collapsed or the Edits tree scrolled elsewhere), so a hover costs nothing when
       there is nothing to mark. */
    void toggleCurveSampler();      // the Curves panel's pointer button
    bool isCurveSamplerActive() const { return curveSamplerActive; }
    bool wantsCurveSample() const;
    void setCurveSample(int r, int g, int b);
    void clearCurveSample();

    /* ---- Curves panel point picking (the canvas half of the sampler) ---------------
       While the sampler is armed AND the plot is on screen AND the mode is Point, a
       click on the image adds a control point at the clicked pixel's tone. That makes
       the toggle a Lightroom targeted-adjustment tool rather than a readout, so unlike
       setCurveSample it DOES own the canvas click: curvePickBegin/End arm ImageView's
       pick mode, which shows a selector cursor and suspends the loupe's
       click-to-toggle-zoom for as long as it is armed.

       The three conditions are all live -- the sampler is toggled, the mode combo
       switches Point/Parametric, and the panel collapses or the dock hides -- so
       updateCurvePickState() re-evaluates them and emits only on a CHANGE. It is called
       from every place any of the three can move (see the definition). */
    /* ---- Point Color eyedropper -------------------------------------------------------
       One-shot, like the WB dropper. MW reads the clicked pixel off developShownImage
       (what the user is looking at) and hands it to addPointColorFromPixel. addSample:
       armed by the add-sample dropper, so the click adds a sample to the SELECTED point
       instead of making a new one. extend (Shift-click) does the same from either
       dropper and keeps it armed for the next sample. */
    void setPointColorPickActive(bool on, bool addSample = false);
    void cancelPointColorPick() { setPointColorPickActive(false); }
    bool isPointColorPickActive() const { return pointColorPickActive; }
    /* ---- The color samples (Main/mwsamples.cpp) ---- */
    /* The picture has only the visualized range in color: not one to sample. */
    bool isPointColorVisualized() const { return pointColorVisualize; }
    bool hasPointColorRoom() const;
    /* A Color Range mask is open to add a color to, sRGB 0 to 1. */
    bool canAddColorRangeSample() const;
    void addColorRangeSample(float r, float g, float b);
    /* Color Grade's selected range takes a sample's hue and keeps its own strength. */
    QString gradeRangeName() const;
    void setGradeFromSample(float r, float g, float b);
    /* The colors of the annotations in hand that a sample can be used for. */
    QVector<AnnotationColor> annotationColors() const;
    void setAnnotationColor(AnnotationColor which, const QColor &color);
    void samplesHelp();
    void addPointColorFromPixel(float r, float g, float b,      // sRGB-encoded 0..1
                                bool extend = false);

    bool wantsCurvePointPick() const;
    void updateCurvePickState();
    void addCurvePointFromPixel(int r, int g, int b);

    /* ---- Detail panel 1:1 preview -------------------------------------------------
       The square window at the head of the Detail section showing one patch of the image
       at full resolution, so sharpening and noise reduction can be judged without zooming
       the loupe (see Develop/Properties/detailpreview.h for why that is necessary at
       all). The panel owns the sample point and the armed state; MW renders the patch
       (MW::renderDetailRoi) and hands it back through setDetailRoiImage.

       The point is a VIEW setting, not an edit: it is not in EditParams, not in the
       sidecar, and not in a preset. It resets to the image centre on image change. */
    bool detailPreviewWanted() const;      // on screen, so a render is worth doing
    QPointF detailPoint() const { return detailPt; }
    bool detailHasPoint() const { return detailPtSet; }
    void clearDetailPoint();               // back to "not picked yet"
    int  detailRoiSize() const;            // ROI side in image px, 0 when not wanted
    void setDetailRoiImage(const QImage &img);
    void setDetailMessage(const QString &text);
    void setDetailPoint(QPointF n);        // from a loupe pick or a preview drag
    void nudgeDetailPoint(int dx, int dy); // preview drag, in image px
    void cancelDetailPick();               // Esc / image change / another tool
    void toggleDetailPick();               // the target button
    bool isDetailPickActive() const { return detailPickActive; }

    /* Lens > Lens Blur's focus picker: arm "click the photo to focus there", the Detail
       picker's arrangement. MW turns the click into a depth (the AI depth field) and
       hands it back through setLensBlurFocus, which is an EDIT (History, sidecar). */
    void cancelLensFocusPick();            // Esc / image change / another tool
    void toggleLensFocusPick();            // the target button
    bool isLensFocusPickActive() const { return lensFocusPickActive; }
    void setLensBlurFocus(float depth);    // 0 near .. 1 far, Global
    /* "Show depth": a VIEW of the depth field and the focal range, not an edit (no
       history, no sidecar; stackJob() only). */
    bool lensDepthVisualized() const { return lensDepthVisualize; }
    /* Grey Lens Blur, with the reason in a note row, when it cannot work: no inference
       backend in this build (Global), or Global's Lens Blur off (a mask's refine). */
    void syncLensBlurAvailability();

    /* MW-driven raw-denoise completion state for the "Denoise"/"Denoised" checkbox:
       checked + "Denoised" when a denoised base is ready for the current image, else
       unchecked + "Denoise". Signal-blocked so it never re-triggers a run. */
    void updateDenoiseRunState(bool denoised);
    /* Push "can the raw denoise run here" into the dock: greys the whole denoise group and
       shows the reason in its place when it cannot (MW::rawDenoiseAvailable). Called on
       every raw sync and whenever MW learns a denoise came back a no-op. */
    void updateDenoiseAvailability();
    /* Push the Apple decoder versions the current image supports, and the one its decode
       used, into the Raw panel's "Render using" list. MW calls it when a decode of the
       current image finishes (AppleRawDecode::SetDecodedCallback). */
    void syncAppleDecoderVersions();
    /* Put the engine IN EFFECT (G::decodeRawEngine) on the Raw panel: "Render using"
       and the denoise block, shown only for Winnow. Called after every engine change. */
    void reflectEngine();
    /* THE RAW RENDERER of an image (Develop/rawrender.h): its recipe's choice, else the
       default -- from the session's recipe when it has one, else the sidecar. GUI
       thread. currentRawRender() is the image in the dock. */
    RawRender::Choice rawRenderFor(const QString &fPath) const;
    RawRender::Choice currentRawRender() const;
    /* The image in the dock renders with Apple's OWN rendering (Apple engine on an iPhone
       ProRAW; AppleRawDecode::UsesAppleLook), so Tone mapping does not apply. False
       until Core Image has opened the file this session. */
    bool currentUsesAppleLook() const;

signals:
    void paramsChanged();           // a develop value changed (decode hook; deferred)
    /* "Fit camera look..." chosen at the foot of the Profile row (Camera Match):
       MW opens the Camera Match sheet (Develop/CameraMatch/cameramatchsheet.h). */
    void fitCameraLookRequested();
    /* kaleidoToolWanted() may have flipped (effect chosen, section folded, scope or
       image changed, Effects eye): MW re-evaluates the canvas handles. */
    void kaleidoToolChanged();
    /* An image's edits were just written to its sidecar, together with a new cached
       thumbnail preview (or, when thumb is null, with the old one cleared because no
       preview could be made for the new recipe). MW updates the grid from this. */
    void devPreviewUpdated(const QString &fPath, const QImage &thumb);
    /* A History row is being hovered (or the hover ended): re-render the PROXY preview
       only. Deliberately not paramsChanged -- that also arms the full-res settle render,
       which a passing cursor must not trigger. */
    void historyPreviewChanged();
    /* A History row was CHOSEN: the current image's stack (geometry included) was just
       replaced. MW re-seeds the crop overlay from it when the crop tool is open, since
       the overlay holds its own rectangle and would otherwise commit it back. */
    void historyApplied();
    /* The Before / After latch went up or down ("\"). MW ticks the Develop menu item from
       it, so the menu reports which side is on screen. */
    void beforeAfterChanged(bool showingBefore);
    /* The "Edit: Raw / Embedded Preview" selector was changed; MW drives G::useRaw
       (toggleUseRaw) -- a private slot, so we route through this signal rather than
       calling it directly. */
    void useRawRequested(bool useRaw);
    /* "Render using" changed on the current image (or a preset / paste set it). The
       choice is already in the recipe and paramsChanged follows, whose render decodes
       with it; MW only does the engine-specific housekeeping (PMRID warm-up). */
    void rawRendererChanged();
    /* lastEditSource() may have changed (an edit on a new image, an image switch, a
       forgotten recipe): MW re-gates the Last global / Last + masks actions. */
    void lastEditSourceChanged();
    /* Global raw-denoise (PMRID) run mode. autoRunDenoiseToggled: the "auto run denoise"
       checkbox flipped -- MW gates its automatic PMRID runs on it.
       runRawDenoiseRequested: the "Run Denoise" button was clicked -- run now regardless
       of the flag. */
    void autoRunDenoiseToggled(bool on);
    void runRawDenoiseRequested();
    void clearRawDenoiseRequested();    // "Denoise" unchecked -> drop the denoised base
    /* Mask editing handshake with ImageView. Begin when a spatial mask tool becomes the active
       (selected) edit target; End when none is selected. ImageView draws the overlay + handles and
       sends geometry back via setActiveMaskParams. */
    void maskEditBegin(int tool, int op, bool inverted, const QString &paramsJson, double feather);
    /* Sent with every maskEditBegin/End: the open submask's Refine mode (0 Add, 1 Remove,
       2 Fix Edge), or -1 when it is not a Refine Brush. ImageView paints a Refine Brush as
       the Brush, so this is how its cursor knows to show +, - or no glyph. 3 = painting
       the Refine Edge area, 4 = painting missed sky (ImageView::setRefineBrushMode). */
    void refineBrushModeChanged(int mode);
    void maskEditEnd();
    /* The Segmenter's Detail row changed (0 Objects, 1 Parts, 2 Details): which level of
       the object hierarchy the canvas offers. A preference -- nothing re-renders. */
    void segmenterDetailChanged(int level);
    /* Regenerative spot fill: arm/disarm ImageView spot-brush capture. Emitted when the
       Develop action-row spot tool is toggled. */
    void spotEditBegin();
    void spotEditEnd();
    /* White-balance dropper: arm/disarm ImageView's sample-a-neutral mode. */
    void wbDropperBegin();
    void wbDropperEnd();
    /* Detail 1:1 preview: arm/disarm ImageView's pick-a-location mode, and ask MW to
       re-render the patch (the point moved, or the panel just became visible). */
    void detailPickBegin();
    void detailPickEnd();
    void lensFocusPickBegin();
    void lensFocusPickEnd();
    /* Lens Blur needs the AI depth field: the user's GESTURE (turning it on, arming the
       focus picker, Show depth), where MW may ask to download the model. */
    void depthWanted();
    /* The mask-level Refine Edge was raised or its painting ticked: the gesture where MW
       may ask to download its model. */
    void refineEdgeWanted();
    /* Outline (or stop outlining) the band Refine Edge works in: on while its slider is
       held, and for a moment after a change made without the mouse. Sent again with true
       on every change, so MW redraws it at the new radius. */
    void refineBandShown(bool on);
    void detailRoiNeeded();
    /* Pixel layers. layerToolChanged arms, swaps or (Off) retires ImageView's tool;
       layerContentChanged moves the handles when the recipe changed some other way. */
    void layerToolChanged(int mode, const PixelContent &content);
    void layerContentChanged(const PixelContent &content);
    /* The layer whose annotations can be clicked on the photo, and which of them are
       selected; an empty content = there are none to click now. `others` are the other
       layers whose annotations can be. */
    void itemsOnPhoto(const PixelContent &content, const QVector<int> &selected,
                      const QVector<LayerItems::Layer> &others);
    /* Those on this layer the pointer is on in the Select menu; none = on none of them. */
    void itemsPointed(const PixelContent &content, const QVector<int> &at);
    /* Tab came to one, with these corners on the photo (normalized): it is to be seen. */
    void annotationReached(const QPolygonF &photoNorm);
    /* The shapes the Shape tool has besides the one in hand. */
    void othersInHand(const QVector<ShapeTool::Other> &others);
    void textCaretChanged(int anchor, int position, bool typing);
    void layerBrushChanged(double size, double feather, double flow);
    void layerPaintColorChanged(const QColor &color);
    void edgeStrokeShown(int i, bool point);    // LayerTool::setEdgeStroke
    void layerStrokesLong();            // the active layer's: time to pack them
    void bakeRequested(int index, bool again);              // see bakeJob
    void bakeHidesEdit(const QString &name);                // an edit under it, not seen
    /* The layer menu's: copy the active mask's pixels to a new layer, or the clipboard.
       submask: one of its submasks (that menu's), -1 = the whole mask. */
    void layerCopyRequested();
    /* [Done], [Cancel] in the layer panel: as Return (false) or Esc (true) on the photo. */
    void layerFinishWanted(bool cancel);
    void pixelsCopyRequested(int submask);
    /* source was left, or (cleared) its edits and History were: its unused layer pixels
       can go. */
    void layersUnwatched(const QString &source, bool cleared);
    /* Curves point picking: arm/disarm ImageView's "click the image to add a curve
       point" mode (see wantsCurvePointPick). Unlike the dropper and the Detail picker
       this mode is NOT one-shot -- it stays armed until one of its conditions goes. */
    void curvePickBegin();
    void curvePickEnd();
    /* Point Color eyedropper: arm/disarm ImageView's one-shot "click a color" mode. */
    void pointColorPickBegin();
    void pointColorPickEnd();
    /* The user dragged inside the preview: move the sample point by this many image
       pixels. Resolved by MW, which owns the image's orientation. */
    void detailPointNudged(int dx, int dy);
    /* The pre-develop WorkingImage for fPath is needed NOW (a WB dropper sample / Auto
       white balance) and is not in WorkingImageCache. MW builds it -- synchronously for
       a display-referred file, or by starting the async scene-linear decode for raw --
       see ensureWorkingImage(). */
    void workingImageNeeded(const QString &fPath);
    /* The preset Auto-settings batch advanced: done of total images solved, `now` the
       file being solved (empty between images). total 0 = the batch is over (MW clears
       its status-bar row). */
    void presetAutoProgress(int done, int total, const QString &now);
    /* Spot tool armed/disarmed: drives the action-row Replace button's on/off icon. */
    void spotActiveChanged(bool active);
    /* The current image's spots (paramsJson, stack order), for ImageView's pins. */
    void spotPinsChanged(const QStringList &spotParams);
    /* Fill Replace panel: Spot-tool repairs on the current image, spots held to paste. */
    void spotCountsChanged(int onImage, int copied);
    /* Does the current image have a crop / straighten / warp, and any repairs? The
       Transform and Replace eyes are grayed out without. Repeats; the panels dedupe. */
    void wholeImageEditsChanged(bool transformed, bool repaired);
    void maskFeatherChanged(double feather);    // Feather slider -> live overlay ramp update
    /* Rotation slider -> ImageView turns the Linear Gradient, which persists the new
       geometry through maskGeometryChanged (setActiveMaskParams owns history + render). */
    void maskLinearAngleChanged(double deg);
    /* Beam Width/Taper set from the panel: the submask's new params, for the canvas. */
    void maskBeamShapeChanged(const QString &paramsJson);
    void maskInvertChanged(bool inverted);      // Invert checkbox -> live overlay flip
    /* Content-range tool params (Luminance lo/hi, Color refine + samples) changed in the dock ->
       ImageView rebuilds its coverage tint. */
    void maskRangeChanged(const QString &paramsJson);
    /* Brush current settings (for the cursor + the next stroke). size/flow 0..100. */
    void maskBrushSettingsChanged(double size, double feather, double flow, bool autoMask);
    /* An adjustment slider (Basic/Color/Effects) was changed while a mask overlay is
       shown -> ImageView hides the red coverage tint so the effect on the masked pixels
       is visible. */
    void maskTintHideRequested();
    /* Another scope was selected -> ImageView un-hides the tint so that scope's combined
       mask is visible (the hidden flag is sticky). */
    void maskTintShowRequested();
    /* The scope menu's "Show mask overlay" row was clicked -> MW flips the tint. */
    void maskOverlayToggleRequested();
    /* A new submask was chosen in the mask tools menu -> ImageView shows the tint. Separate
       from maskTintShowRequested (the disconnected auto-show) so it is the one rule. */
    void maskOverlayShowRequested();
    /* Rebuild the overlay tint ALONE (previewed op changed, overlay color changed).
       Deliberately NOT paramsChanged: nothing about the developed image has changed, and
       paramsChanged would pay a proxy + full-res re-render per modifier press. */
    void maskOverlayRefreshRequested();
    /* A submask row hover started (true) or ended: ImageView draws the veil for the
       duration even when "O" has it hidden, without touching the toggle's state.
       Emitted BEFORE maskOverlayRefreshRequested, so the rebuild sees the peek. */
    void maskTintPeekRequested(bool on);
    /* Repaint the view alone: neither the image nor the veil changed, only how the view
       draws them (the overlay grayscale toggle). Cheaper again than a veil rebuild. */
    void maskOverlayRepaintRequested();
    /* The sharpening mask preview turned on or off (Opt pressed/released during a Masking
       drag, or the drag ended) -> MW builds or drops the grayscale mask image. */
    void sharpenMaskPreviewChanged(bool active);

protected:
    /* The Profile dropdown's popup closing. QComboBox reports a SELECTION but not a
       dismissal, and a hover preview left standing after the user pressed Esc would show
       a profile the image does not have. */
    bool eventFilter(QObject *watched, QEvent *event) override;

private:
    void initialize();

    /* Last state sharpenMaskPreviewChanged reported, so syncSharpenMaskPreview only
       emits on an edge (it is called from every focus change in the app). */
    bool sharpenMaskPreviewOn = false;

    /* Build/rebuild the whole tree for the ACTIVE scope: the Basic / Curves / Color /
       Calibrate / Color Grade / Detail / Effects sections. (The raw-decode rows live in
       the RawPanel above the scope bar and the mask in the MaskPanel below it, so neither
       is in the tree.) Called on image change, scope switch and mask add/remove/select;
       section expand-state is preserved across the rebuild. */
    void buildTree();
    void addMaskItems();            // non-Global: keep selectedMaskIndex honest
    void applyScopeItemsCollapsed();// hide/show the scope's top items (not the sections)

    /* ---- Content-height fitting (nested under a scope row) ------------------------
       In fit mode the tree has no scrollbars of its own: its sizeHint is the bottom of
       the last VISIBLE row, so the enclosing QScrollArea scrolls the whole scope block.
       Anything that changes which rows are visible (rebuild, expand/collapse, row hide)
       must schedule a re-fit; the call is deferred + coalesced so it is never made from
       inside a paint, a sizeHint or a mid-rebuild signal. */
    void scheduleContentFit();
    bool fitToContents = false;
    bool fitPending    = false;
    int  fittedHeight  = -1;
    /* Gap between the last row and the block's closing rule (paintEvent), reserved by
       sizeHint in fit mode so the rule always has room. 0 = the rule sits directly on the
       last row, closing the bracket tight against the section it ends. */
    static constexpr int kBlockCloseGap = 0;
    /* Clear space BELOW the closing rule, so the next scope row does not butt onto the
       bracket's foot. Also reserved by sizeHint in fit mode. */
    static constexpr int kBlockBottomGap = 2;
    void addBasic();
    void addCurves();
    void addColor();
    void addCalibrate();
    void addColorGrade();
    void addPointColor();
    void addMixer();
    /* The section bodies, so each can sit under its own header (the separate layout) or
       under the combined Color panel's. */
    void addColorGradeBody(const QModelIndex &parIdx, const QString &parent);
    void addPointColorBody(const QModelIndex &parIdx, const QString &parent);
    void addCalibrateBody(const QModelIndex &parIdx, const QString &parent);
    /* Color Mixer (Mix): Lightroom's Mixer > HSL. Its own Hue / Saturation / Luminance /
       All radios pick which of the three 8-slider groups show (mixerKindMode, QSettings
       "Develop/mixerKindMode", 3 = All); like the panel modes, a switch rebuilds. */
    void addMixerBody(const QModelIndex &parIdx, const QString &parent);
    int  mixerKindMode = 3;                // 0 Hue, 1 Saturation, 2 Luminance, 3 All
    QPointer<QWidget> mixerKindRow;        // the radios' row, centred in the panel
    QPointer<QRadioButton> mixerKindRadios[4];   // " *" on an edited group
    /* ---- The combined Color panel (2026-10-12, pending sign-off) -------------------
       ONE "Color" section whose Tone / Hue / Mix / RGB radio buttons show the Color
       Grade, Point Color, Color Mixer or Calibrate rows -- only the selected body is built, and a switch
       rebuilds the tree. combinedColorPanel picks this layout or the separate sections
       (QSettings "Develop/combinedColorPanel"); the separate one is the fallback until
       the user signs off, then goes. Its header is PV_ColorPanel, which stands for all
       four groups (eye, Reset, the edited star). */
    void addColorPanel();
    bool combinedColorPanel = true;
    int  colorPanelMode = 0;               // 0 Tone, 1 Hue, 2 Mix, 3 RGB
    QPointer<QWidget> colorPanelModesRow;  // the radios' row, centred in the panel
    QPointer<QRadioButton> colorPanelRadios[4];  // " *" when edited
    int  colorPanelModeGroup() const;      // the PV_* the selected mode shows
    /* A panel's centred mode radios + their gaps (the Color and Lens panels). */
    void addModeRadioRow(const QModelIndex &parIdx, const QString &parent,
                         const QString &name, const QStringList &labels,
                         const QStringList &tips, int current, QPointer<QWidget> &row,
                         QPointer<QRadioButton> *radios,
                         const std::function<void(int)> &onPick);
    /* The Lens panel's Profile / Fringe / Blur radios (Global only), the Color panel's
       arrangement: only the chosen mode's rows are built. UI state, persisted
       ("Develop/lensPanelMode"). The three are not EditParams groups, so the " *" and
       the mode Reset test and reset their fields directly (lensModeEdited /
       resetLensMode). */
    int  lensPanelMode = 0;                // 0 Profile, 1 Fringe, 2 Blur
    QPointer<QWidget> lensPanelModesRow;
    QPointer<QRadioButton> lensPanelRadios[3];
    void addFringeSliders(const QModelIndex &parIdx);
    static bool lensModeEdited(const EditParams &p, int mode);
    void resetLensMode(int mode);
    void setCombinedColorPanel(bool on);
    void addDetail();
    void addEffects();
    /* The Effects dropdown: one effect's rows at a time (0 Vignette, 1 Grain, 2
       Kaleidoscope -- the ids are the combo items' data; formerly Kaleidoscope was listed on
       the Global scope only). UI state, persisted ("Develop/effectsChoice"); an edited
       effect that is not showing gets " *" on its item (updateSectionHeaderCaptions). */
    int  effectsChoice = 0;
    QPointer<QComboBox> effectsCombo;
    /* Effects > Blur's type picker (EditParams::blurType) and the rows each type uses
       (applyBlurTypeRows hides the rest, like applyEffectsChoice). */
    QPointer<QComboBox> blurTypeCombo;
    /* Effects > Kaleidoscope's type picker (EditParams::kaleidoType: Mirror /
       Hyperbolic); applyKaleidoTypeRows shows the type's own rows. */
    QPointer<QComboBox> kaleidoTypeCombo;
    /* Wallpaper's pattern picker (EditParams::kaleidoGroup, the 17 wallpaper groups). */
    QPointer<QComboBox> kaleidoGroupCombo;
    /* Lens > Lens Blur. */
    QPointer<QComboBox> lensShapeCombo;
    QPointer<BarBtn> lensFocusPickBtn;
    QPointer<QLabel> lensBlurNote;
    bool lensFocusPickActive = false;
    bool lensDepthVisualize = false;
    void setLensFocusPickActive(bool on);
    void addLensBlurRows(const QModelIndex &parIdx);
    void addLensBlurNote(const QModelIndex &parIdx);
    void applyBlurTypeRows();
    void applyKaleidoTypeRows();
    int  shownEffect() const;              // effectsChoice, or Vignette where it is absent
    void applyEffectsChoice();             // show the chosen effect's rows, hide the rest
    /* The Lens section (Global scope only): the lensfun profile (on/off, the lens, the
       distortion and vignetting amounts), then Remove CA and the fringe sliders. */
    void addLens();
    /* The "Profile" row: a combo whose first entry is the automatic match (with the
       matched lens or the reason there is none) and the rest every profiled lens that
       fits this camera. repopulateLensCombo refills it per image. */
    void addLensProfileRow(const QModelIndex &parIdx);
    void repopulateLensCombo();
    QPointer<QComboBox> lensProfileCombo;

    /* ---- White balance row (Basic, above Temp) -----------------------------------
       A dropper toggle in the caption cell and the preset dropdown in the value cell,
       built with the same DT_None + setIndexWidget idiom as the Core rows. The named
       illuminants are offered for RAW only: a rendered JPEG has no camera-neutral
       reference, so (like Lightroom) it gets As Shot / Auto / Custom. Full color
       science lives in Develop/whitebalance.h -- this is only the UI. */
    void addWhiteBalanceRow(QModelIndex parIdx);
    void setWbPreset(int preset);      // apply a dropdown pick to the active scope
    void refreshWbRow();               // sync the combo + Temp/Tint display
    /* ---- Tone: Auto row (Basic, above Exposure) -----------------------------------
       Lightroom's Auto: one click solves Exposure..Saturation for the current image
       (Develop/autotone.h). Global scope only -- on a mask scope the button is disabled
       with the reason beside it. */
    void addAutoToneRow(QModelIndex parIdx);
    void autoTone();
    /* The as-shot Kelvin the row was last resolved against, or -1 for "no valid cam yet".
       Keyed on the VALUE rather than a seen/not-seen flag so that a re-characterisation
       of the same image also refreshes -- switching the Demosaic combo clears
       WorkingImageCache and re-decodes, and the two engines need not agree to the kelvin.
       Never changes during a slider drag, so it cannot fight the user's hand. See
       onWorkingImageReady; reset per image in setCurrentImage. */
    float wbRowAsShotK = -1.0f;

    /* Tone mapping -- the view transform -- and THE CAMERA PROFILE, the Raw panel's
       rendering rows (RawPanel). The profile characterises the SENSOR and feeds white
       balance; tone mapping maps the WHOLE image for display (consumed by
       OutputTransform, not Develop::Apply). Both are always written to scope 0, whichever
       scope is active -- hence the Raw panel, above the scope bar, not Basic. The
       identifiers keep `viewTransform` because that is the published sidecar key; only
       the LABEL is "Tone mapping". See EditParams::viewTransform / cameraProfile. */
    /* The Raw panel's Profile and Tone mapping combos: wired once (bindRenderingCombos,
       from bindRawPanel), then synced per image and per decoder change
       (syncRenderingRows: availability, reasons, list, selection). */
    void bindRenderingCombos();
    void syncRenderingRows();
    void setCameraProfile(const QString &name);

    /*
        HOVERING AN ITEM IN AN OPEN RENDERING DROPDOWN PREVIEWS IT ON THE LOUPE -- the
        Profile list and the Tone mapping list.

        A profile is the one control whose effect cannot be guessed from its name --
        "Camera VV2 v2" means nothing until you see it -- and the list is long, so trying
        them one click at a time is the wrong interaction. Tone mapping is short but just
        as visual: "Soft roll-off" versus "Camera contrast" is a picture, not a word.
        Uses the SAME preview override the Presets list and History use (previewStack /
        previewActive / historyPreviewChanged): the stored stack, the sliders and the
        history are never touched, and the render is proxy-only with no full-res settle.

        DEBOUNCED at the same 120 ms the Presets list uses, so sweeping the cursor down
        the list does not queue one develop render per row -- a look profile costs ~13 ms
        of pixel work per tick on top of the rest of the pipeline.

        ONE timer, one pending action and one active flag serve both rows: only one popup
        can be open at a time, and a single "end" path means no row can leave the other's
        preview up.
    */
    void previewCameraProfile(const QString &name);
    void previewViewTransform(int vt);
    /* Put `preview` up as the hover override (or take ours down when it matches the
       stored stack -- the loupe already shows it). */
    void showComboHoverPreview(const EditStack &preview, bool sameAsStored);
    void endComboHoverPreview();
    /* Wire a Basic combo's `highlighted` to the shared debounce, and watch its popup for
       Hide (see eventFilter). `fire` runs when the hover settles. */
    void armComboHover(QComboBox *combo, std::function<void(int ix)> fire);
    QPointer<QTimer> comboHoverTimer;
    std::function<void()> comboHoverPending;
    /* Whether WE started the live preview, so closing the popup restores only what this
       row put up -- and costs no render when nothing was previewed. */
    bool comboHoverActive = false;
    static constexpr int kComboHoverDelayMs = 120;
    void refreshCameraProfileRow();
    /* Fill the combo with the built-in entry plus every profile installed for THIS
       camera, and select the stored one. Separate from refresh because the list itself
       changes -- on an image change (a different camera) and when the background index
       lands. */
    void repopulateCameraProfileCombo();
    void setViewTransform(int vt);
    void refreshViewTransformRow();
    bool profileHasToneCurve() const;
    /* What the current FILE carries for its own rendering (a DNG's embedded profile and
       gain table map -- DngRaw::RenderInfo), on a CameraColor with the camera model, for
       CameraProfileStore::resolve. Read from the header, cached; no decode needed. */
    CameraColor currentFileColor() const;
    /* The tone mapping the current image renders with when the recipe says Auto. */
    int autoViewTransform() const;
    static QString viewTransformName(int vt);
    void setWbDropperActive(bool on);
    void setDetailPickActive(bool on);
    /* Double-click reset for the Temp / Tint rows: back to AS SHOT, not to the slider's
       0 default (see mouseDoubleClickEvent). */
    void resetWbAxisToAsShot(bool isTemp);
    /* The current image's color characterisation, from the cached pre-develop
       WorkingImage. Invalid when the image is not (yet) in the cache, which resolves
       temperatures to a D65 fallback and disables the dropper. */
    CameraColor currentCam() const;
    /* The current image's pre-develop WorkingImage, BUILDING it on demand (via
       workingImageNeeded) when the cache has no entry. Null if it could not be made
       ready in this call -- a raw decode is asynchronous. */
    std::shared_ptr<const WorkingImage> ensureWorkingImage();
    /* The Curves pointer toggle's glyph, drawn for the same reasons dropperIcon is: a
       curve with a crosshair sitting on it. */
    static QIcon curveSamplerIcon(bool armed);
    void setCurveSamplerActive(bool on);
    QPointer<QComboBox> wbCombo;
    QPointer<QComboBox> viewTransformCombo;
    bool viewTransformAppleLook = false;    // the Tone mapping row was synced for it
    QPointer<QComboBox> cameraProfileCombo;
    QPointer<BarBtn> wbDropperBtn;
    bool wbDropperActive = false;
    /* Detail 1:1 preview. detailPt is normalized over the ORIENTED full-res frame (the
       space ImageView::maskViewportToNorm reports and Develop/detailroi.h maps back to
       source pixels). "Not picked yet" is its own FLAG rather than a null QPointF: a
       point of exactly (0,0) is a legitimate pick (the image's top-left corner) and a
       null-point sentinel would silently read it as unset. */
    static QIcon detailTargetIcon(bool armed);   // drawn, like dropperIcon
    QPointer<DetailPreview> detailPreview;
    QPointer<BarBtn> detailPickBtn;
    /* The SAME 1:1 patch, shown again under Effects > Blur (one target point, one
       render: whichever window is on screen asks for it). */
    QPointer<DetailPreview> blurPreview;
    QPointer<BarBtn> blurPickBtn;
    QPointF detailPt;
    bool detailPtSet = false;
    bool detailPickActive = false;
    void addDetailPreviewRow(QModelIndex parIdx);
    /* The 1:1 preview row, for any section: Detail's and Effects > Blur's. */
    void addPreviewRow(QModelIndex parIdx, const QString &parentName, const QString &name,
                       const QString &tooltip, QPointer<DetailPreview> &preview,
                       QPointer<BarBtn> &pickBtn);
    void updateSectionHeaderCaptions();   // section names + the edited " *" marker
    /* Current " *" state of each section header: 1 = starred, 0 = plain, -1 = unknown
       (after a tree rebuild). Indexed BY POSITION in updateSectionHeaderCaptions's hdrs[]
       table, so this array must be at least as long as that table -- grow both together.
       Lets updateSectionHeaderCaptions skip the model search when nothing flipped -- it
       runs on every params change. */
    int hdrStar[11] = {-1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1};

    /* ---- Curves (tone curve) ----------------------------------------------------------
       An embedded index widget like the wheels, re-created on every tree rebuild. The
       panel is a SECOND VIEW of tone: its Point curves are the only params it owns
       (EditParams::curveN/curveX/curveY), while Parametric mode drives Basic's existing
       Highlights / Shadows / Whites / Blacks. curveToneSlider is a second
       ToneRegionSlider
       shown under the plot in Parametric mode; it edits the SAME tone-split params as the
       one under the histogram scope (see onToneSplitsChanged, which cross-pushes between
       the two so they can never disagree). The scopes strip can be hidden entirely, which
       is why the splits are surfaced in both places rather than only there. */
    QPointer<CurveEditor> curveEditor;
    QPointer<ToneRegionSlider> curveToneSlider;
    QPointer<QComboBox> curveChannelCombo;
    QPointer<QWidget> curveChannelRow;      // hidden in Parametric mode
    /* The row widget holding curveToneSlider, centred in the panel alongside the plot
       (updateEditorGeometries) so the handles stay under the curve's x-axis. */
    QPointer<QWidget> curveSplitsRow;
    /* The pointer-sample toggle (see toggleCurveSampler). The BUTTON is rebuilt with the
       tree, the armed STATE outlives it -- addCurves restores the new button from it. */
    QPointer<BarBtn> curveSamplerBtn;
    bool curveSamplerActive = false;
    /* Last state pushed to ImageView through curvePickBegin/End, so the signals fire
       only on a transition (updateCurvePickState is called from hot paths). */
    bool curvePickArmed = false;
    /* 0 = Parametric, 1 = Point. UI state, not a param -- it is not persisted, so this
       initial value IS what the panel shows the first time Curves is expanded in a
       session; after that it holds whatever the user last picked (it outlives a tree
       rebuild, like curveSamplerActive). POINT is the default: it is the mode with
       controls of its own, and the one the canvas point picker needs. */
    int  curveModeIndex = 1;
    /* The band whose Basic caption was last flashed, so a drag flashes ONCE rather than
       on every mouse-move (which would restart a 450ms animation, and storm the model
       with setData, dozens of times a second). -1 = no drag in progress. */
    int  lastFlashBand = -1;
    void onCurveChanged(bool commit);       // point drag -> active-scope curve params
    void onParametricChanged(int band, double value, bool commit);
    void refreshCurveRow();                 // push stored params + splits into the editor
    void applyCurveMode();                  // show/hide the channel combo + split slider
    static QString curveBandKey(int band);  // band -> the Basic dock slider key it writes

    /* ---- Color Grade (color grading) ------------------------------------------------
       The wheel is a directly-embedded index widget (setIndexWidget), NOT a delegate
       editor; it edits the ONE range the exclusive radio buttons select (gradeActiveMask,
       one bit of 0x1 shadow, 0x2 mid, 0x4 high, 0x8 global). The Hue / Saturation /
       Luminance sliders write the same range. Recreated on every tree rebuild. */
    QPointer<ColorGradeWheel> colorGradeWheel;
    int  gradeActiveMask = 0x2;             // midtones selected by default
    void onGradeWheelChanged(bool commit);  // wheel drag -> active-scope grade params
    void refreshColorGradeRow();            // push stored grade to the wheel + Lum slider
    void setGradeLum(float lum);            // write Lum to every active range
    void setGradeHueSat(bool isHue, float v);  // Hue/Sat slider -> the active range
    int  firstActiveGradeRange() const;     // lowest checked range (drives Lum slider)

    /* ---- Point Color ----------------------------------------------------------------
       PointColorWidget (dropper, swatches, field, before|after) is an embedded index
       widget like the wheels, recreated on every tree rebuild; the sliders under it edit
       the ONE point it has selected (pointColorSel, UI state like gradeActiveMask). The
       eyedropper is one-shot like the WB dropper: pointColorPickBegin/End arm ImageView,
       a click comes back through MW::onPointColorPicked as the DISPLAYED pixel, and
       addPointColorFromPixel appends the sample -- as a new point, or as another sample
       of the selected one (pointColorPickAdd / Shift-click). "Visualize Range"
       (pointColorVisualize) is view state: stackJob() writes it into the RENDER JOB
       only. */
    QPointer<PointColorWidget> pointColorWidget;
    int  pointColorSel = -1;
    bool pointColorPickActive = false;
    bool pointColorPickAdd = false;        // armed by the add-sample dropper
    bool pointColorVisualize = false;
    void refreshPointColorRow();           // stored points -> widget + the sliders
    void onPointColorShiftsDragged(float hue, float sat, float lum, bool commit);
    void usePointColorSample(int kind, int id, bool extend);    // ColorSamples::Kind
    void deletePointColor(int index);      // -1 = all
    void removePointColorSamples(int index, bool all);   // added samples only
    void setPointColorSlider(const QString &key, float v);

    /* ---- Color Range mask wheel ------------------------------------------------------
       Embedded index widget (like colorGradeWheel) shown above the Color Range mask's
       sliders. Shows the sampled colors + their hue/sat selection band and lets the user
       drag the hue/sat bounds. Recreated on every tree rebuild that shows a Color Range
       tool; null otherwise. */
    QPointer<ColorRangeWheel> colorRangeWheel;
    void onColorRangeWheelChanged(bool commit);   // wheel drag -> mask hue/sat bounds
    void refreshColorRangeWheel();                // push samples + bounds into the wheel
    /* HUE PRESET CHIPS. One click seeds the active Color Range mask with a synthetic
       sample at a named band's centre hue plus a matching hue window -- the fast route
       to "the greens" without hunting for a pixel to pipette. This is what Winnow has
       INSTEAD of a Lightroom-style 8-band HSL mixer: the mask already selects by hue
       with more freedom, it only lacked a one-click start. See the Color Grade panel
       notes in Documentation.txt for why the mixer was dropped. */
    void applyColorRangeHuePreset(int band);      // 0..7, see kHueBands
    static int  hueBandCount();
    static QString hueBandName(int band);
    static float   hueBandCentre(int band);       // degrees
    static QVector<QPointF> colorRangeSamplesHS(const QString &paramsJson);

    /* Clicking a slider row's caption flashes that caption white (fading to 0 via
       UR_FlashLevel) as feedback, in addition to focusing the slider + hiding the mask
       overlay (see mousePressEvent). QPersistentModelIndex so a tree rebuild mid-flash
       cannot leave a stale row lit. */
    void flashCaption(const QModelIndex &capIdx);
    QPersistentModelIndex flashCaptionIdx;
    QPointer<QVariantAnimation> captionFlashAnim;

    /* Section (Basic/Color/Effects) expand state persists across sessions in QSettings.
       sectionExpanded reads the saved state (with a first-run default); persistSectionExpanded
       writes it when the user toggles a section header. */
    bool sectionExpanded(const QString &name, bool def) const;
    void persistSectionExpanded(const QModelIndex &idx, bool expanded);

    /* ---- Mask (one mask per mask, built from a list of Add/Subtract tools) ----------
       Self-contained so the whole mask UI can be redesigned by rewriting just these functions and
       the MaskComponent model. The scope's single mask is an ordered list of tools (each Adds or
       Subtracts area); each tool is a row with a [+] add and a [-] remove button ([+] appends
       another tool via showMaskMenu), and clicking a tool reveals its settings (Feather, Invert)
       below the list (click the tool again to collapse). Spatial editing (drag/rotate the gradient on the image)
       composites the mask into the render; see notes/Documentation.txt. */
    void deleteMask(int index);
    void setSelectedMask(int index);           // make a tool active (-1 = none, e.g. Done)
    void onMaskSelectionChanged();             // (programmatic selection only; clicks go via mousePressEvent)
    EditScope *activeScope();                  // active scope of image, or nullptr
    static QString opName(int op);             // "Add" / "Subtract"

    /* ---- Preview (show/ignore) + Reset per group ----------------------------------------------
       Each section header (Basic/Color/Effects) and the Scopes header carry an eye BarBtn that
       toggles that group's Preview flag on the active scope (non-destructive: values are kept, the
       group is folded to identity at render by effectiveScopeParams). Right-clicking a header pops
       a menu to toggle Preview or Reset (restore defaults, destructive) for that group. Transform's
       preview/reset live in TransformPanel (separate widget), wired via MW. Group codes: PV_Scope =
       whole active scope, PV_Basic/PV_Color/PV_ColorGrade/PV_Effects = a section.
       Codes are append-only: hdrStar is indexed by them. */
    enum PreviewGroup { PV_Scope = -1, PV_Basic = 0, PV_Color = 1,
                        PV_ColorGrade = 2, PV_Effects = 3, PV_Calibrate = 4,
                        PV_Curves = 5, PV_Detail = 6, PV_PointColor = 7,
                        PV_ColorPanel = 8, PV_Lens = 9, PV_Mixer = 10 };
    BarBtn *makeEyeBtn(const QString &tooltip, int group);   // queue an eye toggle into `btns`
    /* The section header's trailing menu button (the vertical ellipsis), built right after
       its eye so every header in the dock ends with the same pair -- eye, then menu. It
       pops the SAME Preview / Reset items the header's right-click menu carries, for the
       users who never think to right-click. */
    BarBtn *makeSectionMenuBtn(int group);
    void showSectionMenu(int group);
    void togglePreviewSection(int group);   // flip the flag, refresh icon, re-render (no value change)
    void resetSection(int group);           // restore the group's defaults, repopulate, re-render
    void resetRenderingPair();              // Raw panel: Profile + Tone mapping to defaults
    /* Sync every eye from the active scope: its icon, and grayed out with the reason while
       its section has no edits (unless it is closed, when it must work). */
    void refreshPreviewButtons();
    /* The section holds non-default values: its " *", and whether its eye works. */
    static bool groupEdited(const EditParams &p, int group);
    void syncWholeImageEyes();              // emit wholeImageEditsChanged
    void showRawDemosaic();                 // Global + expand: reveal raw Core rows
    /* PV_* -> EditParams::Group (Basic for PV_Scope). */
    static EditParams::Group paramsGroup(int group);
    /* PV_* -> "Basic" / "Effects" / ... , for history captions. */
    static QString groupLabel(int group);
    bool *previewFlag(EditScope *l, int group);        // the bool a PV_* code maps to on a scope
    BarBtn *basicEyeBtn = nullptr, *curvesEyeBtn = nullptr,
           *colorEyeBtn = nullptr, *colorGradeEyeBtn = nullptr,
           *calibrateEyeBtn = nullptr, *effectsEyeBtn = nullptr, *lensEyeBtn = nullptr,
           *detailEyeBtn = nullptr, *pointColorEyeBtn = nullptr,
           *colorPanelEyeBtn = nullptr, *mixerEyeBtn = nullptr;
    /* The Effects dropdown row's own [eye] [reset], acting on the SHOWN effect only
       (EditScope::showVignette / showGrain / showKaleido / showBlur / showOrton;
       resetEffect). */
    BarBtn *effectEyeBtn = nullptr;
    bool *effectShowFlag(EditScope *l, int effect);   // that effect's eye on a scope
    void toggleEffectShown();
    void resetEffect();
    /* "Show masked areas only" (the scope bar's menu): Global's EditScope::maskedOnly.
       Only the mask scopes' pixels show; the rest is transparent
       (developCompositeStack). */
    void setMaskedOnly(bool on);

    void contextMenuEvent(QContextMenuEvent *event) override;   // right-click menu

    /* Which Develop dock section a right-click came from. The menu carries only what that
       section can do (its reset, its help), plus the panel-wide copy/paste/preset items. */
    enum PanelSection { SectionEdits, SectionScopeBar, SectionMask, SectionRaw,
                        SectionTransform, SectionOther };
    PanelSection sectionAt(QWidget *w);         // walk up from the clicked widget
    /* Build + run the dock's context menu. treeIdx is valid only for SectionEdits (the
       row the click landed on, so a section header can offer its own Reset). */
    void showPanelContextMenu(PanelSection section, const QPoint &globalPos,
                              const QModelIndex &treeIdx = QModelIndex());
    QWidget *panelContainer = nullptr;      // the dock's container, watched for right-clicks
    TransformPanel *transformPanel = nullptr;

    /* Expand all / Collapse all, extended to drive the Scope row (its collapse arrow
       lives in the ScopeHeader band, not the tree). onSectionExpanded folds the Scope
       row into Solo mode: expanding an adjustment section collapses the scope, and
       vice versa. */
    void setAllSectionsExpanded(bool expand);
    void onSectionExpanded(const QModelIndex &idx);

    /* Solo mode peers: the Raw panel and the Scope row are widgets outside the tree, so
       the base PropertyEditor's sibling-collapse cannot reach them. soloCollapseOthers
       folds every peer except the one just opened; owner says which that is (for a
       section, keepSection names it). No-op unless Solo is on, and skipped during the
       Expand-all / Collapse-all sweep. */
    enum class SoloOwner { RawPanel, ScopeRow, Section };
    void soloCollapseOthers(SoloOwner owner, const QString &keepSection = QString());

    /* Item builders. div converts the integer slider amount to a double (eg /100), and
       defaults to identity (0) so an absent value is a no-op edit. */
    /* Control-group separator row, styled by G::groupSeparatorHeight / Width / Color
       (WidgetCSS::styleGlobals). */
    void addGroupDivider(QModelIndex parIdx, QString parentName, QString name);
    void addHeader(const QString &name, const QString &parent,
                   const QString &caption, const QString &tooltip, int previewGroup = -1);
    void addSlider(const QString &key, const QString &caption, const QString &tooltip,
                   QModelIndex parIdx, const QString &parentName,
                   int min, int max, int div, QString color, QString color1,
                   double defaultValue = 0, bool logScale = false);
    void addCheckbox(const QString &key, const QString &caption, const QString &tooltip,
                     QModelIndex parIdx, const QString &parentName, bool defaultValue = false);

    /* ---- Develop presets ----------------------------------------------------------
       buildPreset turns the dialog's ticked keys into a DevelopPreset, reading the
       adjustments out of scope `srcScope` and the per-image items out of the stack;
       collectScopeLeaves fills the adjustment values for one set of checked keys.
       changedLeavesForScope reports which adjustment leaves differ from their default
       in a scope -- the dialog's pre-checked state, recomputed as its combo moves.

       mergePreset is the SINGLE apply point, shared by hover-preview and click-apply: it
       returns a copy of `s` with the preset's stored keys written into scope `target`
       (the per-image items always going to scope 0 / the geometry). Absent keys are left
       alone -- that is what makes a preset partial. */
    DevelopPreset buildPreset(const QString &name, int srcScope,
                              const QHash<QString, QSet<QString>> &selected,
                              const EditStack &stack) const;
    static void   collectScopeLeaves(const EditParams &p, const QSet<QString> &keys,
                                     QVariantHash &out);
    static QSet<QString> changedLeavesForScope(const EditParams &p);
    /* The preset's annotation settings are not merged here but in applyPresetObject and
       previewPreset: they are for the layer that is selected, and need its photo. */
    EditStack     mergePreset(const DevelopPreset &preset, EditStack s, int target) const;
    int           targetScopeIndex(const EditStack &s) const;   // active, clamped valid

    /* The checklist model (Global settings + one group per Develop section), pre-checked
       from what differs from default in `s`. Shared by Save Preset and Copy Settings --
       they ask the user the same question. */
    QVector<PresetGroup> buildChecklistGroups(const EditStack &s) const;

    /* Apply an already-read preset to the current image: the shared body of applyPreset
       and pasteDevelopSettings (mask-tool teardown, merge, rebuild, one history step,
       decode-engine switch). `label` is the history text ("Preset: Warm" / "Paste
       settings"); `source` names the preset or the clipboard in any warning.
       With a multi-image selection it also merges into every other selected image
       (propagatePreset). Returns the number of images written, so the caller's
       confirmation can say so: 0 when it had only annotation settings and they changed
       nothing on the photo. *note is what the user has to be told besides. */
    int  applyPresetObject(const DevelopPreset &preset, const QString &label,
                           const QString &source, QString *note = nullptr);
    /* The teardown before the current image's stack is rewritten wholesale (a preset,
       a paste, Last + masks): land queued propagation, retire a half-built or re-opened
       mask tool and drop any preview / Before override. */
    void retireForStackReplace();

    QString uniqueScopeName(const QString &name) const;  // unique within this image
    static bool isReservedScopeName(const QString &name);  // Base's own names

    /* Per-image stack helpers. The Scopes combo + (+/-) act on the CURRENT IMAGE's EditStack;
       activeScopeIndex is the scope the dock edits and the renderer shows (no mask/opacity
       compositing yet). */
    void populateSlidersFromStack();              // push the active scope's params into the editors
    void setSliderReal(const QString &key, double real);   // set a slider's displayed value (un-scaled)
    void setCheckboxValue(const QString &key, bool on);
    /* A tone-region slider drag: write the three split positions into the active scope's params
       and drive the live preview (no-op while populating). */
    void onToneSplitsChanged(double shadow, double crossover, double highlight);
    static void applyKeyToParams(const QString &key, const QVariant &v, EditParams &p);
    QStringList currentScopeNames() const;        // names of the current image's scopes (>=1)
    void syncBaseEye();                          // grayed out while Base has no edits
    void refreshScopeList();                     // rebuild the combo's list/value from the stack
    void updateMaskMenuBtn();                     // tell the header whether Global is active (per-scope actions)
    void updateMaskEdit();                        // emit maskEditBegin/End for the active mask tool
    static QString defaultMaskParams(int tool);   // initial paramsJson geometry for a new tool
    int  activeMaskTool() const;                  // active component's tool, or -1
    /* Brush current-settings accessors over paramsJson (size/flow are 0..100, autoMask bool). */
    static double  brushNum(const QString &paramsJson, const QString &key, double def);
    static bool    brushBool(const QString &paramsJson, const QString &key, bool def);
    static QString brushStr(const QString &paramsJson, const QString &key, const QString &def);
    static QString brushWith(const QString &paramsJson, const QString &key, const QJsonValue &v);
    /* As brushWith, but ALSO writes the key onto every stroke already painted, so the
       slider changes what is on screen instead of only arming the next stroke. Used when
       a COMMITTED submask is re-opened (see onMaskEditorSetting). */
    static QString brushStrokesWith(const QString &paramsJson, const QString &key,
                                    const QJsonValue &v);
    /* As brushStrokesWith, but only the LAST stroke -- "I just painted that, make it
       softer". Shift + any brush attribute in the panel. The component's own next-stroke
       default is deliberately left alone: this edits history, it does not re-arm. */
    static QString brushLastStrokeWith(const QString &paramsJson, const QString &key,
                                       const QJsonValue &v);
    /* Push segmenterNote into the panel when the open submask is a Segmenter, else
       clear the line. Called from syncMaskPanel, and when MW changes the text. */
    void syncSegmenterNote();
    QString segmenterNote;
    /* maskBrushSettingsChanged from the current settings. */
    void emitBrushSettings(const MaskComponent &m);
    /* The Brush tool's next-stroke settings (size, feather, flow, auto mask) persist in
       QSettings ("Develop/brush*"): saved on every change, loaded by beginMaskTool. */
    void saveBrushSettings(const MaskComponent &m);
    void loadBrushSettings(MaskComponent &m);
    /* A canvas gesture changed a mask setting: seed the row wherever it is showing --
       the MaskPanel's editor (Lab UI) and/or the main tree (legacy) -- without echoing
       back. */
    void syncMaskSlider(const QString &key, double value);
    EditParams &activeParams();                   // the active scope's params (creates a scope if none)

    /* The per-image edit state. stackCache holds loaded/edited stacks keyed by file path; dirty
       marks those needing a sidecar write; currentImagePath is the image the dock currently
       shows; activeScopeIndex is the selected scope within that image. isPopulating suppresses
       itemChange while we push values into the editors. */
    QHash<QString, EditStack> stackCache;
    QSet<QString> dirty;
    QString currentImagePath;
    DevPreviewProvider devPreviewProvider;   // set by MW; see setDevPreviewProvider
    /* The last (path, recipe) topUpDevPreviews brought up to date, so re-entry is free.
       flushAll runs before EVERY file operation (FileOps::flushPendingEdits), and a
       multi-image paste or ingest would otherwise re-parse the same sidecar once per
       file just to discover there is nothing to do. */
    QString toppedUpPath;
    QByteArray toppedUpKey;
    /* Encodes and stores the loupe tier off the GUI thread. ONE thread, so writes land
       in the order they were queued: a later recipe's preview (or drop) for a path can
       never be overtaken by an earlier one. */
    QThreadPool devPreviewWriter;
    /* Queue fPath's loupe tier: scale to G::devPreviewMaxEdge, JPEG-encode, put under
       key. A null image queues a drop instead (DevPreviewCache::onDeleted). */
    void putDevPreviewAsync(const QString &fPath, const QByteArray &key, const QImage &loupe);
    /* stackCache entry for any image, loading it from the sidecar on first touch. The
       propagation path needs stacks for images the user has never visited. */
    EditStack &stackFor(const QString &fPath);
    /* The Global scope's baseline pin for an unlisted body (EditParams::baselinePin),
       settled before a stack renders or is written. */
    void resolveBaselinePin(const QString &fPath, EditStack &s);
    /* A recipe copied from another image keeps dst's own pin (taken from `own`). */
    static void keepBaselinePin(EditStack &dst, const EditStack &own);

    /* The compositing rules shared by stackJob() and stackJobFor(): which scopes and mask
       components survive into a render job. The callers differ only in which EditStack
       they supply and whether the geometry / spots view toggles apply. */
    StackRenderJob buildStackJob(const QString &fPath, const EditStack &s, bool useGeometry,
                                 bool useSpots) const;
    /* One mask or pixel layer as buildStackJob hands it on. */
    StackRenderJob::Scope stackScope(const EditScope &l) const;

    /* ---- Multi-image editing (Lightroom's Auto Sync) -------------------------------
       With more than one image selected, an adjustment made on the current image is
       copied to every other selected image. The rules:

       o ABSOLUTE, not relative. The target gets the same VALUE, not the same delta --
         so Temp lands as the same Kelvin on every image (temp/tint are absolute; see
         Develop/whitebalance.h), and Exposure +0.5 means +0.5 EV everywhere. This is
         what Auto Sync does and it is the only rule that makes a mixed selection
         (some images already edited) predictable.
       o GLOBAL SCOPE, PLUS AI MASKS. Scope 0's EditParams travel. A mask scope
         usually describes pixels chosen on THIS image -- a brush stroke, a gradient
         placed on its horizon -- so an edit made inside one stays on the current image,
         the same rule presets follow (the mask never travels). THE EXCEPTION is a scope
         built only from Subject / Sky / Background / Lighting submasks: a model redraws that
         selection from each image's own pixels, so "the sky" means the same thing on
         every image. Such a scope is LINKED (EditScope::link) and travels whole --
         created on each selected image that lacks it, its submask list, mask settings
         and changed params copied to each that has it, deleted from each when deleted
         here. A linked scope that later gains a geometry submask (a Refine Brush
         stroke) stops sending its submasks but still sends its params. Mask geometry and spot heals are per-image for the same
         reason and are never propagated by an adjustment. Crop, straighten and warp
         DO travel (normalized, so a crop lands proportionally on every image): each is
         a pseudo-field diffed against propagateGeomBase, so cropping one image does
         not overwrite the others' straighten.
       o WHAT CHANGED, not the whole recipe. Each commit is diffed against
         propagateBase (the current image's scope-0 params as of the previous commit)
         and only the fields that actually moved are written, so propagation never
         overwrites settings on the other images that the user did not just touch.

       Paste Settings / Apply Preset do NOT go through the diff: they merge the whole
       preset object into every selected image (propagatePreset), so the copied crop,
       spots and per-image items travel exactly as they do on the current image.

       BATCHING. A slider drag commits continuously and each target may need a sidecar
       read, so commits accumulate into pendingFields and land once edits settle
       (kPropagateMs). propagateTargets is captured when a batch OPENS, so changing the
       selection mid-drag cannot redirect edits already made. */
    struct ScopeSync;
    void queuePropagation(const QString &action, const QString &value,
                          const QString &mergeKey,
                          const QHash<QString, ScopeSync> &scopeChanges);
    void syncPropagateBase();                  // adopt the current stack as the diff base
    /* Whole-object merge into the other selected images; returns how many it wrote.
       A preset with Auto settings also queues each target for presetAutoQueue. */
    int  propagatePreset(const DevelopPreset &preset, const QString &label,
                         const QString &autoKey = QString(), quint64 *syncIdOut = nullptr);

    /* ---- Preset Auto settings (DevelopPreset::autoWhiteBalance / autoTone) ----------
       A preset's Auto settings are solved PER IMAGE, from its own pixels, after the
       preset's literal values are merged (mergePreset stays pure and instant: it only
       copies values). Two routes:

         now     the current image, when its pre-develop base is already in memory (or
                 a display-referred file, which ensureWorkingImage builds on the spot):
                 solved inline, so the preset is still ONE history step with the final
                 values. Hover preview takes this route too, cache hits only.
         batch   every other selected image, and the current one when its raw is not
                 decoded yet: presetAutoQueue, solved ONE AT A TIME by autoSolver (MW's
                 decode + solve on developRenderPool), with a status-bar row.

       A batch result lands only if the image's scope-0 params are still exactly what
       the solve started from (job.expect): an image edited, reverted or re-preset in
       the meantime keeps what the user did and is counted as skipped. It is recorded
       under the job's mergeKey, so it REPLACES the preset's own history step when that
       is still the top one ("Global: Preset: Warm" ends up holding the solved values).

       autoMemo remembers the last inline solve, so hovering a preset and then clicking
       it solves once. */
    struct PresetAutoJob {
        QString    path;
        EditParams expect;          // scope-0 params the solve starts from
        bool       wb = false;
        bool       tone = false;
        QString    scopeLabel;      // the preset step's history labels
        QString    label;
        QString    mergeKey;
        quint64    syncId = 0;
    };
    /* Run the preset's Auto settings on scope 0 of s for the current image, using only a
       base already in memory (build = false: a cache hit or nothing) or also building a
       display-referred one (build = true, the click path). False = not solved here. */
    bool solvePresetAutosNow(const DevelopPreset &preset, EditStack &s, bool build);
    std::shared_ptr<const WorkingImage> cachedBaseFor(const QString &fPath,
                                                      const EditStack &s) const;
    void queuePresetAuto(const PresetAutoJob &job, bool front = false);
    void runNextPresetAuto();
    void onPresetAutoSolved(const PresetAutoJob &job, bool ok, const EditParams &solved);
    QString presetAutoMergeKey(quint64 syncId) const
        { return QStringLiteral("presetAutos:%1").arg(syncId); }
    AutoSolver autoSolver;
    QList<PresetAutoJob> presetAutoQueue;
    bool presetAutoInFlight = false;
    int  presetAutoDone = 0, presetAutoTotal = 0;
    int  presetAutoFailed = 0, presetAutoSkipped = 0;
    quint64 nextPresetAutoId = 0;     // mergeKey for a preset whose syncId is 0 (one image)
    /* The image on screen was solved inline just before this batch was queued, so the
       batch (and its count) is the OTHER images; the start popup and log say so. */
    bool presetAutoCurrentInline = false;
    struct AutoMemo {
        bool       valid = false;
        QString    path;
        EditParams in, out;
        bool       wb = false, tone = false, ok = false;
    } autoMemo;
    QStringList otherSelectedPaths() const;    // selected images minus the current one
    QString lastEditedPath, priorEditedPath;   // see lastEditSource()
    static EditStack identityStack();      // one Global scope: an undeveloped recipe
    /* The names of the EditParams fields that differ, and the copy of those fields --
       one field table drives both (see kFloatFields / kIntFields in the .cpp). */
    static QSet<QString> diffParamFields(const EditParams &a, const EditParams &b);
    static void copyParamFields(const EditParams &src, EditParams &dst,
                                const QSet<QString> &fields);
    EditParams propagateBase;              // current image scope-0 params at last commit
    QVector<EditScope> propagateScopesBase;  // current image's scopes at last commit
    /* What a batch carries for one linked scope (EditScope::link). */
    struct ScopeSync {
        QSet<QString> fields;              // params that moved (diffParamFields names)
        bool mask = false;                 // the submask list changed
        bool state = false;                // combine / edge / halo / enabled / eyes
        bool removed = false;              // deleted on the current image
    };
    QHash<QString, ScopeSync> pendingScopes;     // keyed by link
    /* Diff the current image's linked mask scopes against propagateScopesBase, assigning
       a link to an AI-only scope edited while others are selected. */
    QHash<QString, ScopeSync> diffLinkedScopes(EditStack &s);
    /* Apply one batch's linked-scope changes to a target image's stack. */
    void applyLinkedScopes(const EditStack &src, EditStack &t,
                           const QHash<QString, ScopeSync> &sync) const;
    /* True for a mask scope whose every submask fits any photo (maskToolFitsAnyPhoto). */
    static bool isPortableScope(const EditScope &l);
    Geometry propagateGeomBase;            // current image geometry at last commit
    QSet<QString> pendingFields;           // fields waiting to be copied to the targets
    QStringList propagateTargets;          // captured when the batch opened
    QString propagateAction, propagateValue;    // history label for the batch
    QString propagateMergeKey;             // gesture the open batch belongs to
    /* Links the batch's History steps across images (HistoryEntry::syncId), so a revert
       on the current image can revert the selection with it. See applyHistoryEntry. */
    quint64 propagateSyncId = 0;
    quint64 nextSyncId = 0;
    void revertSelectionToMatch(int index);    // applyHistoryEntry's multi-image half
    bool propagateSuspended = false;       // whole-object paths do their own propagation
    QTimer *propagateTimer = nullptr;
    static constexpr int kPropagateMs = 400;    // apply this long after edits settle

    /* ---- Corrupt / unreadable develop settings -------------------------------------
       Sidecars are read on every image the user visits, so a damaged folder must not pop
       one toast per file: warnOnce reports each KIND of problem at most once a session
       (warnedIssues holds the kinds already shown) while still logging every occurrence.
       reportStackIssues maps what EditStack::fromBase64 found onto those kinds; status is
       an EditStack::Status, passed as int so this header need not order its includes
       around it. See notes/Documentation.txt "Corrupted or changed develop settings". */
    void warnOnce(const QString &kind, const QString &msg);
    void reportStackIssues(const QString &fPath, int status, const QStringList &issues);
    QSet<QString> warnedIssues;
    /* Paths whose sidecar recipe was repaired on load (see sidecarRecipeRewritable).
       Cleared by flushImage, the one write the user asked for. */
    QSet<QString> repairedStacks;
    /* Paths whose "Settings updated" alert the user dismissed this session. */
    QSet<QString> migrationNoteDismissed;

    /* ---- Edit history (the History dock) ------------------------------------------
       noteEdit() is the SINGLE commit point for every develop action: it marks the
       sidecar dirty (what the old bare dirty.insert did), pushes a labelled snapshot of
       the image's EditStack onto its history, and arms the debounced write. A non-empty
       mergeKey coalesces a continuous gesture (a slider drag, a wheel drag) into one
       history entry instead of one per tick.

       previewStack/previewActive is the hover override read by stackJob/editParams;
       isRestoringHistory suppresses recording while a restore repopulates the panel
       (otherwise reverting would itself append history entries). */
    void noteEdit(const QString &action, const QString &value = QString(),
                  const QString &mergeKey = QString());
    /* noteEdit with an explicit prefix: "Global" for the raw rows (which always write
       scope 0), or "" for whole-image actions (crop, spots) that belong to no scope. */
    void noteScopeEdit(const QString &scope, const QString &action,
                       const QString &value = QString(),
                       const QString &mergeKey = QString());
    /* Display prefix for a history entry: the active scope's name, except an unrenamed
       "Mask N" with tools reads as its tool ("Subject Mask"), matching the dock. */
    QString historyScopeLabel() const;
    /* A slider's committed value, formatted the way the slider itself shows it (int when
       div == 0, else 2 dp) with a + on positives. */
    static QString historyValueText(const QModelIndex &valIdx, const QVariant &v);
    /* Drop the Before latch (and report it) WITHOUT touching previewStack: the caller
       either owns the override already (endHistoryPreview, applyHistoryEntry) or is
       replacing it with one of its own (a hover, a profile, a preset). Every route that
       can end a Before goes through here, so the flag cannot describe an override that is
       no longer up. */
    void clearBeforeAfterLatch();

    DevelopHistory *history = nullptr;
    HistoryView *historyView = nullptr;
    DevelopPresets *presets = nullptr;
    QString lastPresetCategory;     // the Save dialog's default category this session
    PresetsView *presetsView = nullptr;
    EditStack previewStack;
    bool previewActive = false;
    /* The Before / After latch ("\"): previewStack is holding the unedited original
       (originalStack) and only a deliberate act takes it down. Always implies
       previewActive. */
    bool beforeAfterActive = false;
    bool isRestoringHistory = false;
    int activeScopeIndex = 0;
    bool isPopulating = false;
    bool scopeItemsCollapsed = false;   // the '>' arrow: hide the scope's top items
    bool isBulkExpandCollapse = false;  // guard: Expand/Collapse all vs Solo handler



    /* Mask UI state. selectedMaskIndex is the component shown in the shared Mask Tool panel (-1 =
       none). isRebuildingMasks guards the tree-selection handler while we add/remove mask rows.
       Adding one pops the mask tools menu (chooseMaskTool); the op is the button used. UR_MaskIndex tags a
       mask row's caption with its component index so selection can find it. */
    int selectedMaskIndex = -1;
    bool isRebuildingMasks = false;

    /* ---- Mask build-up (lab UI): append-only "flatten" via the MaskPanel ----------
       A picked submask is APPENDED to the scope's mask and edited in the panel's embedded
       MaskEditor. EVERY submask (including the first) is PENDING -- pendingIdx = its
       index -- until it SETTLES: kMaskAutoCommitMs after the last edit the commit
       happens by itself and folds it in with the op being previewed. There is no commit
       button, because there was never anything buffered for one to flush -- every edit
       is already written into the component and rendered live, and the only thing commit
       decides is the combine op, which the submask's row can still change afterwards.
       Return commits and closes early, Esc discards while still pending. The overlay
       composites the pending submask with pendingOp, so the veil shows the OUTCOME
       rather than coloring the operand. maskPanelOpen tracks whether the strip is up,
       so Esc cancels the panel edit rather than collapsing a legacy tree tool. */
    /* Pixel layers (developlayers.cpp). */
    /* What a preset or a paste adds to its popup when a pixel layer took it and other
       images are selected; empty otherwise. */
    QString pixelLayerOnlyNote() const;
    /* The active layer's own color (scene light, working space) around a point of the
       photo; false where it has none. */
    bool layerSceneColor(const WorkingImage &work, double nx, double ny, float v[3]) const;
    void syncLayerPanel();
    void saveLayerBrush();
    void resetPixelLayer();
    bool paintsOnActive() const;
    bool toolSuitsActive(int tool);             // to go along when a layer is selected
    bool activeIsPasted() const;
    int  aboveActive(const EditStack &s) const;
    QString layerBrushKey() const;
    PixelContent toolContent() const;
    bool insertPaintLayer();
    void insertAboveActive(const EditScope &l);             // and make it the active one
    void insertLayer(int at, const EditScope &l);
    void dropActiveLayer(int select);                       // unasked, and unrecorded
    /* Is that own, or own with the number that keeps it apart from another? */
    static bool isNamedAs(const QString &name, const QString &own);
    void endLayerStroke();
    void notePaintUsed(const QColor &color);
    QImage paintThumb(const PixelContent &content) const;
    QImage layerThumb(const EditStack &s, int index) const;

    /* Several texts or shapes on one layer (developlayers.cpp). ONE IS IN HAND, the one
       the Text or Shape tool works on. It is not in the recipe: it is known by its layer
       and its place in it, and on a layer where none was taken yet it is the first text,
       or the shape on top. */
    std::shared_ptr<const LayerDrawing::Items> activeItems() const;
    bool activeHasText() const;
    int  itemInHand() const;                  // -1 = nothing is drawn on the layer
    void takeItem(int i);
    bool oneIsInHand() const;                 // by the tool, or the one selected
    PixelContent oneItem(int i) const;        // as if it had the layer to itself
    PixelContent placedContent() const;       // what X, Y and the other numbers are of
    bool addDrawn(const PixelContent &one, bool here, const QString &name);
    void followItem(const EditStack &was, const PixelContent &had, int hand);
    void renameActiveLayer(const QString &name);
    bool settleDrawn();
    void resumeTool(int tool, bool held);
    static QString drawnName(const PixelContent &c);        // what its layer is called
    static QString wordsName(const QString &words);
    void nameDrawn(const PixelContent &was);
    void keepColors(int field, bool several);
    bool putColorsBack(int field, bool outline);
    struct { QString path, layer; int at = -1; } inHand;
    /* With no tool, any number can be SELECTED on the photo (developselect.cpp). */
    void selectItems(const QVector<int> &at);
    struct OnLayer { QString layer; QVector<int> at; };
    /* Those alone, and their layer, with what is given on other layers. */
    bool selectOn(const QString &layer, const QVector<int> &at,
                  const QVector<OnLayer> &others = {});
    void followElsewhere(const EditStack &was, const EditStack &now);
    void hintSelected();
    QVector<int> rowItems() const;            // what the panel's rows are about
    QString rowsKey() const;
    void syncItemPicker();
    /* `layer` is the selected one. `others` go with those on it, never alone. */
    struct { QString path, layer; QVector<int> at; QVector<OnLayer> others; } selection;
    void beginItemDrag(const QVector<int> &of,
                       const QVector<LayerItems::Layer> &others = {});
    void endItemDrag();
    bool moveItems(const PixelContent &from, const QVector<int> &of,
                   const QVector<LayerItems::Layer> &others, QPointF by);
    EditScope *layerCalled(const QString &name);
    QVector<int> itemsToMove() const;
    struct {                                  // empty = none
        QVector<int> of;
        PixelContent before;
        QVector<LayerItems::Layer> others;    // as they were too
    } itemDrag;
    bool selectionHeld = false;               // the tool that is on began with one
    /* THE SHAPE TOOL CAN HAVE SEVERAL, with one of them in hand: heldShapes, empty when
       it has only that one. */
    QVector<int> heldShapes() const;
    void deleteItems(QVector<int> of);        // some of them, not the last ones
    void deleteOnLayers(const QVector<LayerItems::Layer> &from);    // one History step
    void syncOthersInHand();
    void fillItemList(LayerPanel::State &st) const;
    QVector<int> together;

    /* The strokes of a paint layer (developstrokes.cpp). Null while some of them are still
       in the file, or cannot be read; fromFile = read them now. */
    struct PaintRead {
        QString asset, strokes;               // what it was read from
        QString whole;                        // all of them, as in a recipe
        std::shared_ptr<const LayerStrokes::List> list;
    };
    mutable QList<std::shared_ptr<const PaintRead>> paintReads;         // latest first
    const PaintRead *readPaint(const PixelContent &c, bool fromFile = false) const;
    std::shared_ptr<const LayerStrokes::List> strokesOf(const PixelContent &c,
                                                        bool fromFile = false) const;
    PixelContent wholePaint(PixelContent c) const;      // with none of them in the file
    int  itemsOn(const PixelContent &c) const;          // texts, shapes or strokes
    QVector<int> thereOn(const PixelContent &c, const QVector<int> &at) const;
    void packIfLong();                                  // when the changes have paused
    QTimer *packTimer = nullptr;
    QString strokeChangeName(const PixelContent &was, const PixelContent &is, int i,
                             QString &value) const;
    double paintScale(const PixelContent &c) const;
    void fillStrokeState(LayerPanel::State &st) const;
    /* developedge.cpp */
    QString edgeProblem(const EditScope &l) const;      // why it has none to clean
    void beginEdge();
    void fillEdgeState(LayerPanel::State &st);
    void onEdgeStroked(const QJsonObject &stroke, bool done);
    void savePaintBrush();
    struct {                                  // before one color was given to several
        QString path, layer;
        std::shared_ptr<const LayerStrokes::List> list;
    } strokesBefore;
    struct { QString path, layer, drawing; int field = -1; } colorsBefore;

    /* Text (developtext.cpp). */
    std::shared_ptr<const LayerDrawing::Drawing> activeText() const;
    std::shared_ptr<const LayerDrawing::Drawing> textInPanel() const;
    std::shared_ptr<const LayerDrawing::Drawing> firstText() const;
    bool typesOnActive() const;
    LayerDrawing::Drawing &nextText();
    void rememberTextStyle(const LayerDrawing::Drawing &d, double longEdges);
    PixelContent freshText() const;
    void fillTextState(DrawingPanel::State &st);
    void pickUpText();
    void beginText();
    void takeTextInBox();
    void takeKeys();
    void touchLayer();
    void openText();
    bool endText();                           // true = it became a History step
    void cancelText();
    void absorbText();
    bool nameText();
    void flushDirty();
    LayerDrawing::Drawing textStyle;          // the next text's; see nextText
    bool textPickUp = false;                  // pickUpText is starting the tool
    bool textNew = false;                     // newText: not on the selected layer
    bool textFresh = false;                   // the Text tool is on one not made yet...
    bool textPlaced = false;                  // ...which will start
    QPointF textAt;                           // ...here, in photo pixels
    bool textOpen = false;                    // changed since the last History step
    bool textMade = false;                    // ...which does not have it at all
    bool textMadeLayer = false;               // ...nor its layer
    int  textFrom = 0;                        // the layer that was active before it
    bool textFromNew = false;                 // textNew, then
    bool textNamesLayer = false;              // it is called after its first words
    PixelContent textBefore;                  // the layer at that step
    QString textCounted;                      // the drawing textLeftOut is about
    int  textLeftOut = 0;                     // its characters that cannot be drawn

    /* Shapes (developshapes.cpp). */
    std::shared_ptr<const LayerDrawing::Drawing> activeShape() const;
    std::shared_ptr<const LayerDrawing::Drawing> shapeInHand() const;
    LayerDrawing::Drawing &nextShape();
    void setShapeType(LayerDrawing::Drawing &d, int type) const;
    void rememberShape(const LayerDrawing::Drawing &d, double longEdges);
    void rememberActiveShape();
    PixelContent freshShape() const;
    void fillShapeState(ShapePanel::State &st);
    ShadowEdit::State shadowState(bool ofText);  // of what the panel shows
    void startShape(int type, bool ownLayer);
    void beginShape();
    void endShape();
    void takeShape(int scope, int item);
    QString itemChangeName(const PixelContent &was, const PixelContent &is,
                           QString &value) const;
    LayerDrawing::Drawing shapeStyle;         // the next shape's; see nextShape
    int  shapeHeads = 1;                      // the next arrow's
    bool shapeFresh = false;                  // none is in hand: the next is a new one
    bool shapeNew = false;                    // ...on a layer of its own
    bool shapeOpen = false;                   // a drag is under way...
    bool shapeMade = false;                   // ...that made the shape
    bool shapeMadeLayer = false;              // ...and its layer
    PixelContent shapeBefore;                 // the layer as it began
    struct { int layer = 0, item = -1; bool fresh = false, own = false; } shapeFrom;
    EditStack recipeFor(EditStack s, const QString &from, const EditStack &own,
                        const QString &to, int *lost) const;
    struct SettingsScopes {                               // for the presets checklist
        QVector<PresetScope> list;
        QVector<int> at;                                  // index in the stack
        int active = 0;                                   // index in these lists
    };
    SettingsScopes settingsScopes(const EditStack &s) const;

    /* Annotation settings in presets and Copy / Paste Settings (developstyle.cpp). */
    /* What the annotations on a layer look like: on the active one those the panel's rows
       are about. Empty when there are none. */
    AnnotationStyle::Shared annotationStyle(const EditStack &s, int scope) const;
    void addAnnotationGroups(const EditStack &s, QVector<PresetGroup> &groups) const;
    void addAnnotationLeaves(const EditStack &s, int scope, PresetScope &to) const;
    /* Does the style change anything on this layer, `of` being which of what is on it? */
    bool takesStyle(const QVariantHash &style, const PixelContent &c,
                    const QVector<int> &of) const;
    /* Changes them. Returns AnnotationStyle::Trouble, and leaves the recipe's record and
       the panel to the caller. */
    int  dressLayer(const QVariantHash &style, EditScope &l, const QVector<int> &of);
    void rememberStyle(const QVariantHash &style);        // for the next ones
    static QString styleNote(const QVariantHash &style, const PixelContent &c,
                             const QVector<int> &of, bool took, int trouble);
    LayerPanel *layerPanel = nullptr;
    struct LayerBrush { double size = 5.0, feather = 40.0, flow = 100.0; };
    LayerBrush layerEraser;
    LayerBrush layerPaint{2.0, 40.0, 100.0};
    LayerBrush layerClean{2.0, 50.0, 50.0};   // Clean edge's; flow = the next opacity
    int  edgeStroke = -1;                     // its selected stroke, -1 = the whole edge
    LayerBrush &layerBrush();                 // the one in hand
    QColor paintColor = Qt::black;
    bool paintFresh = false;                  // paintNewLayer: not the selected one
    bool paintInserted = false;               // the stroke under way made its layer
    int  layerToolMode = 0;                   // LayerTool::Off
    QString layerToolPath;                    // the image it was picked up on
    bool layerMoveOpen = false;               // a drag is under way, from layerMoveFrom
    PixelContent layerMoveFrom;
    bool layerStrokeOpen = false;             // a stroke is, on top of these
    QJsonArray layerStrokesBefore;
    QRectF layerBoxBefore;
    QString layerStrokeName;                  // for History

    /* Baked layers. */
    static QByteArray bakeKeyOf(const StackRenderJob &job);
    /* The first count scopes of s as the picture under what comes next. */
    StackRenderJob jobUnder(const QString &fPath, EditStack s, int count) const;
    QString bakeKey(const QString &fPath, const EditStack &s, int index) const;
    /* Turn a recipe with its photo, keeping up-to-date bakes up to date. */
    void turnStack(const QString &fPath, EditStack &s, int degrees) const;
    void syncLayerNotice();
    void onLayerNotice(bool primary);
    LayerNotice *layerNotice = nullptr;
    NoticeKind noticeKind = NoticeKind::None;
    QString noticeLayer;                      // the baked layer it is about
    QSet<QString> bakesSeen;                  // image + layer, seen up to date
    QString costPath, costAbove;              // setCostUnder's last report
    qint64  costMs = 0;
    QSet<QString> offerDeclined;              // images "Not now" was said for

    QHash<QString, QString> layerProblems;    // storedAs() -> why it cannot be drawn
    /* toWorkOn: only what is in the way of that. Some of several texts or shapes that
       cannot be read are not. */
    QString layerProblem(const PixelContent &c, bool toWorkOn = false) const;
    QHash<QString, QImage> layerThumbs;       // asset -> thumbnail
    QHash<QString, QImage> maskThumbs;        // name -> thumbnail, this image's masks

    MaskPanel *maskPanel = nullptr;
    int  pendingIdx = -1;                     // uncommitted submask's index, else -1
    int  pendingOp = 0;                       // op the overlay + render preview
    int  latchedMaskOp = 0;                   // op the last shaping action set (survives
                                              // the key release; see latchMaskOp)
    /* The op this submask was added with ([+] [-] [n]). The RESTING op: a held modifier
       overrides it while shaping, and releasing the modifier comes back here rather than
       to Add, because the button is where the op was decided. */
    int  chosenMaskOp = 0;
    bool maskPanelOpen = false;
    /* Keep the combined-mask (red) overlay showing after a tool is committed/finished
       (the panel closes but the result stays visible + 'O'-toggleable). Cleared on scope/
       image switch or cancel. */
    bool maskLatched = false;
    /* ---- Veil engagement state (see maskVeilEngaged) -------------------------------- */
    bool maskPanelHovered = false;
    int  hoveredSubmask = -1;                 // hoveredSubmaskIndex()
    bool lastInteractionWasMask = false;
    /* The veil's state as far as engagement is concerned -- what was last pushed at it,
       or what "O" last made it. Only a DISAGREEMENT with maskVeilEngaged() emits, which
       is both what keeps a drag from re-asserting the veil on every tick and what lets
       an "O" override stand until the user's attention actually moves. */
    bool maskVeilEngagedNow = false;
    void syncMaskVeilEngagement();       // emit show/hide iff engagement flipped
    /* Append a new pending submask of this tool, combining with the mask by `op`. The
       op arrives from the button that raised the tools menu, not a held modifier, and is forced to
       Add on an empty mask. It is NOT written into the component here -- the component
       carries Add until the submask lands -- it seeds pendingOp/latchedMaskOp/
       chosenMaskOp, which the veil, the render and the canvas chip preview. */
    void addMaskLayer(int tool);     // newScope once the tool is known
    /* New mask > Lighting's ready-made versions: the whole mask at once, submasks and
       starting adjustments (Develop/lightvariants.h). */
    void addLightVariant(const LightVariants::Variant &v);
    void beginMaskTool(int tool, int op = int(MaskOp::Add));
    void openPendingSubmask(const MaskComponent &m, int op);
    void hintToolUse(const QString &hint, const QString &countKey);
    void onMaskToolChosen(int tool, int op = int(MaskOp::Add));  // -> beginMaskTool
    /* The mask tools menu at the cursor, grouped by separators; the MaskTool picked, or
       -1. firstMask greys the Refine Brush (it needs a mask above it). */
    /* newMask: raised by New mask (M) or New Layer > Masks, which make an EMPTY mask --
       the Refine Brush is left out of that menu (it could only ever be greyed there). */
    int chooseMaskTool(bool firstMask, bool newMask = false);
    void addMaskTools(QMenu *toMenu, bool firstMask, bool newMask);
    int maskToolPicked(const QAction *chosen);
    /* Custom (SAM 3): ask what to find, seeded with `current`; empty when cancelled. */
    QString askCustomPhrase(const QString &current);
    /* A Refine Brush's mode: 0 Add, 1 Remove (Subtract or Intersect), 2 Fix Edge ("mode":
       "edge" overrides the op); -1 for any other tool. `op` is the op in force (a pending
       submask's is pendingOp). Mirrors MW's refineModeOf. */
    static int refineModeIndex(const MaskComponent &m, int op);
    /* Set submask `index`'s Refine mode (the panel's Mode row, its list row button or
       menu): Fix Edge is the "mode" key, Add / Remove are the op (setSubmaskOp). No
       modifier sets it (isRefineBrushOpen). */
    void setRefineMode(int index, int mode);
    /* The matte URN picked when chooseMaskTool returns MaskTool::Embedded; beginMaskTool
       writes it into the new submask's params. */
    QString chosenEmbeddedMatte;
    /* The paramsJson picked when chooseMaskTool returns a model mask
       (MaskTool::Model, or Object with "model":"sam2.1s"; Develop/modelmask.h). */
    QString chosenModelParams;
    /* The ready-made Lighting mask picked in New mask > Lighting; empty = the plain
       submask. addMaskLayer makes it. */
    QString chosenLightVariant;
    void cancelMaskTool();                   // [x]/Esc: discard the pending submask
    MaskComponent *editingMaskComp();        // the tool being built, or null
    const MaskComponent *editingMaskComp() const
         { return const_cast<DevelopProperties *>(this)->editingMaskComp(); }

    /* ---- Submask list (lab UI) ------------------------------------------------------
       A committed submask is NOT flattened away: it stays in the scope's ordered
       components and stays editable. These are what the MaskPanel's SubmaskList drives.
       Each follows the deleteMask shape: mutate, fix up selectedMaskIndex, noteEdit,
       buildTree, paramsChanged.

       reopenSubmask makes a committed submask the active one again -- its settings load
       into the panel's editor and buildTree's updateMaskEdit re-arms the on-canvas
       overlay (handles, brush buffers, range swatches). Nothing else is needed because
       every mask mutator already writes through selectedMaskIndex. Clicking the row of
       the submask that is ALREADY open closes it instead (closeSubmaskEditing) -- the
       row is the only affordance the list has, so if it opens it must also close, the
       way every other disclosure in the dock does. One that has not settled yet lands
       first rather than refusing: closing it IS the user saying they are done. */
    void reopenSubmask(int index);
    /* The Submasks band folded the submask rows: close the open submask with them (handles
       off the canvas, settings gone), so unfolding is pure disclosure with nothing
       selected. */
    void onMaskFolded(bool folded);
    /* End the editing session on a COMMITTED submask: deselect it, take its handles off
       the canvas and hide its settings, leaving the submask and the mask untouched. What
       the panel's "Done" button does, and what a click on the open row does. */
    void closeSubmaskEditing();
    void setSubmaskEnabled(int index, bool on);
    void setSubmaskOp(int index, int op);
    void toggleSubmaskInverted(int index);
    void moveSubmask(int from, int to);
    void duplicateSubmask(int index);
    /* Push the active scope's components into the panel's list and set the panel's
       visibility/state. Called at the end of every buildTree, so the list tracks image,
       scope and mask changes without any caller having to remember. */
    void syncMaskPanel();
    bool autoSubmaskIsNull(int tool) const;   // AI submask whose model found nothing
    /* Caption split for the MaskPanel's embedded editor. The panel starts at the panel
       edge, like the tree, so this is simply the tree's split -- it stays a function so
       the panel and the tree cannot drift apart. */
    int maskPanelCaptionWidth() const;
    /* MaskEditor (panel) change routing -- mirrors the tree's itemChange mask blocks. */
    void onMaskEditorSetting(const QString &key, const QVariant &value);
    /* MaskPanel's MASK-level editor (currently just Edge). Separate from the per-submask
       handler because it must work with NO submask selected -- it edits the scope, not a
       component. */
    void onMaskLevelSetting(const QString &key, const QVariant &value);
    void onRefineEdgeHeld(bool held);   // its slider was grabbed or let go
    /* Mask attributes band [:] "Reset mask Edge and Halo": both back to 0 on the active scope. The
       submasks' own Edge values are untouched -- this row is the mask-level pair, and
       silently flattening the parts would be a much bigger edit than the menu says. */
    void resetMaskLevel();
    void onMaskEditorWheel(int hueLo, int hueHi, int satLo, int satHi, bool commit);
    bool spotMode = false;              // regenerative spot-fill brushing is armed
    bool spotsShown = true;             // Replace preview eye: heals rendered or bypassed
    QStringList spotClipboard;          // Copy all spots: paramsJson, session only
    void emitSpotPins();                       // push the current image's spots to ImageView
    /* A repair's History step name, from its kind: Spot, Heal, Clone, Fill, Inpaint. */
    static QString spotStepName(const QString &paramsJson);
    ScopeHeader *scopeHeader = nullptr;     // scope combo + buttons, band above tree
    static constexpr int UR_MaskIndex = Qt::UserRole + 100;
    QTimer *debounceWriteTimer = nullptr;
    static constexpr int kDebounceWriteMs = 2000;  // flush this long after edits settle (gated)

    /* ---- Pending submask settle timer -----------------------------------------------
       Every mask edit (shape drag, feather, edge, invert, brush settings) restarts this;
       when it expires the pending submask commits itself. Same shape as
       debounceWriteTimer above and MW's developFullResTimer: the work is coalesced to
       the moment the user's hand stops, not asked for with a button. */
    QTimer *maskCommitTimer = nullptr;
    static constexpr int kMaskAutoCommitMs = 2000;   // quiet time before a submask lands
    bool maskStrokeActive = false;           // a brush/object stroke is in progress
    /* Refine Edge painting (setRefinePainting): the image and scope it was started on,
       so updateMaskEdit can end it the moment either changes. */
    bool    refinePainting = false;
    bool    refineEdgeHeld = false;         // the mouse has the Refine Edge slider
    QTimer *refineBandTimer = nullptr;      // ends refineBandShown after a key or typing
    QString refinePaintPath;
    int     refinePaintScope = -1;
    /* Paint missed sky (setSkyPainting): what it was started on, for the same reason. */
    bool    skyPainting = false;
    QString skyPaintPath;
    int     skyPaintScope = -1;
    int     skyPaintIndex = -1;
    bool    skyPaintingValid() const;
    QString skyBrushJson() const;           // the submask's strokes + the brush size
    void    syncSkyTool();                  // the panel's button and its note
    /* The brush JSON ImageView paints the refine region with: the stored strokes, or an
       empty brush at the remembered refine brush size. */
    QString refineBrushJson() const;
    void armMaskAutoCommit();                // (re)start the settle timer for an edit
    void autoCommitPendingMask();            // the timer expired: land it

    /* Whole-panel enable state (Develop menu action). When false the tree is disabled and
       every caption is greyed; buildTree() re-applies it so a rebuild can't un-grey it. */
    bool panelEnabled = true;
    void applyTreeEnabled();                  // panelEnabled and the active layer's kind
    void applyItemsEnabled(bool enabled);   // set UR_isEnabled on every row (recursively)

    /* Raw "Edit source" (Global scope, raw files only): the A/B radio pair lives in the
       RawPanel. currentIsRaw() gates the raw-only controls; onEditSourceChanged() drives
       G::useRaw via MW, and syncEditRaw() pushes MW's state back into the panel. */
    bool currentIsRaw() const;
    void onEditSourceChanged(bool raw);

    /* RawPanel (lab UI) sync + handlers. syncRawPanel pushes the current raw state (edit
       source, engine, denoise run state, Global denoise amounts) into the panel and toggles
       its visibility (raw files only); setGlobalDenoise writes a slider change into the
       Global scope's params. */
    RawPanel *rawPanel = nullptr;
    void syncRawPanel();
    void setGlobalDenoise(bool luma, int value0to100);
public:
    /* LENS CORRECTIONS (the Lens section: profile, Remove CA, fringe; Global scope
       only). Always scope 0, like the denoise: they are applied to the base before any
       scope develops (Develop/lensprofile.h, Develop/lenscorrect.h). removeCA and
       lensProfile are written EXPLICITLY (1 / 0) for the reason setDenoiseRawFlag gives. */
    void setGlobalRemoveCA(bool on);
    void setDefringe(bool purple, int value0to100);     // Base's, or an image layer's
    void setGlobalLensProfile(bool on);
    void setGlobalLensAmount(bool distortion, int value0to200);
    void setGlobalLensManual(const QString &key, int sliderValue);
    void setGlobalLensProfileId(const QString &id);   // "" = automatic
    /* Load the current image's lens state into the Lens rows -- called from
       populateSlidersFromStack and when an auto preference changes. The checkboxes show
       the EFFECTIVE state: an unset recipe on a raw follows G::autoRemoveCA /
       G::autoLensProfile. */
    void syncLensPanel();
private:
    /* The "Denoise" checkbox writes its state into the Global scope's
       EditParams::denoiseRaw (explicit on/off), so the intent is part of the saved recipe
       rather than of the session -- the render, the export and the devPreview builder all
       read it from there. */
    void setDenoiseRawFlag(bool on);
    /* "Render using" on the current image, into its recipe (Global scope). */
    void setRawRenderer(const RawRender::Choice &c);

    /*
        RAW PRESET -- the Raw panel's "Apply Preset:" (Lightroom's raw defaults). An APP-WIDE
        choice (QSettings "Develop/rawApplyPreset", empty = No preset): the named develop
        preset is merged into every raw opened in Develop that has NO edits yet -- an
        identity recipe and no History beyond "Original" -- so an image the user has
        touched, or reset on purpose, is never rewritten.

        Sequenced AFTER THE RAW RENDER and, when the image gets one, the RAW DENOISE:
        setCurrentImage arms rawPresetPending, and maybeApplyRawPreset (re-tried from
        onWorkingImageReady, updateDenoiseRunState and updateDenoiseAvailability) waits
        until the scene-linear base is in memory and any denoise this image will run has
        finished, then merges. The preset's Auto settings are solved on that same
        (denoised) base. The merge is ONE history step ("Raw preset: <name>") on this
        image only -- never propagated across a multi-image selection -- and dirties
        the sidecar, so it is written like any other edit.

        Only the image on screen in Develop gets it: export and devPreviews of a raw never
        opened in Develop render its recipe as it is.
    */
    QString rawApplyPreset;           // the preset name, empty = No preset
    QString rawPresetPending;         // the current image, while it awaits the merge
    void refreshRawApplyPresets();    // the Raw panel's "Apply Preset:" list
    void setRawApplyPreset(const QString &name);
    bool rawPresetEligible(const QString &fPath) const;
    void scheduleRawPreset();         // maybeApplyRawPreset on the next event loop turn
    void maybeApplyRawPreset();
    void applyRawPreset(const DevelopPreset &preset);
    /* "Denoise" run/state checkbox in the Core (raw) section. MW calls
       updateDenoiseRunState to reflect completion: checked + "Denoised" when a denoised
       base is ready for the current image, else unchecked + "Denoise". QPointer --
       recreated each buildTree. */
    QPointer<QCheckBox> denoiseRunCheck;

    MW *mw;
    QSettings *setting;
    ItemInfo i;

    QModelIndex root;
    ToneRegionSlider *toneSlider = nullptr;       // histogram region slider (owned by ScopesView)
};

#endif // DEVELOPPROPERTIES_H
