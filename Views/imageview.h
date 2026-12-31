#ifndef IMAGEVIEW_H
#define IMAGEVIEW_H

#include <QtWidgets>
#include <QHash>
#include "Main/global.h"                // G::maskOverlayGrayscale (mask overlay backdrop)
#include "Views/loupeshown.h"
#include <QJsonArray>
#include <QJsonObject>
#include "Develop/brushstamp.h"
#include "Develop/editstack.h"          // Geometry (crop/straighten/warp)
#include "Datamodel/datamodel.h"
#include "Datamodel/selection.h"
#include "Cache/imagecache.h"
#include "Views/iconview.h"
#include "Views/infostring.h"
#include "Views/scaledpixmapitem.h"
#include "Utilities/dropshadowlabel.h"
#include "Utilities/classificationlabel.h"
#include "Image/pixmap.h"
#include "Embellish/embel.h"
#include "Utilities/focuspredictor.h"
#include "Develop/Layers/itempicker.h"
#include "Develop/Layers/layertool.h"
#include <functional>
#include <memory>

namespace Segmenter { struct Segmentation; }

class SelectionTool;
class LightTool;             // Develop/selectiontool.h

class ImageView : public QGraphicsView
{
    Q_OBJECT

public:
    ImageView(QWidget *parent,
              QWidget *centralWidget,
              Metadata *metadata,
              DataModel *dm,
              ImageCacheData *icd,
              Selection *sel,
              IconView *thumbView,
              InfoString *infoString = nullptr,
              bool isShootingInfoVisible = false,
              bool isRatingBadgeVisible = false,
              int classificationBadgeDiam = 0,
              int infoOverlayFontSize = 0);

    QGraphicsScene *scene;

    /* ScaledPixmapItem, not QGraphicsPixmapItem: the develop preview may hand it a
       proxy-resolution pixmap while it keeps presenting the FULL image size to the scene,
       so every overlay/hit-test/zoom calculation below still reads image geometry off
       pmItem->boundingRect(). See Views/scaledpixmapitem.h. */
    ScaledPixmapItem *pmItem;
    QTransform transform;
    Pixmap *pixmap;
    QString currentImagePath;
    /*  What the loupe is showing, set on every load attempt, hit or miss. Not
        currentImagePath, which a miss leaves naming the last hit: see loupeshown.h. */
    LoupeShown loupeShown;
    bool isShowing(const QString &fPath) const { return loupeShown.isShowing(fPath); }

    int cwMargin = 20;
    qreal imAspect = 1;
    qreal zoom;
    qreal zoomFit;
    bool isFit;
    /* Zoom/pan captured when a Develop navigation starts (before the outgoing image is
       replaced), so the developed image that arrives after the demosaic keeps the same
       view instead of re-fitting. Keyed to the image path so a navigation elsewhere
       can't consume it. The capture tracks the live view while the decode is in flight
       (refreshDevelopCapture) so a thumbnail click pan or a zoom made on the interim
       preview is what gets restored, not the pre-navigation view. */
    QString developCaptureForPath;
    QPointF developCaptureScrollPct;
    qreal   developCaptureZoom = 1.0;
    bool    developCaptureIsFit = true;
    /*  The last Develop render shown: its image and its pixmap's cacheKey. A size change
        while both still match is a re-render of that image -- see setDevelopPreview. */
    QString developShownPath;
    qint64  developShownKey = 0;
    bool    developCaptureLocked = false;  // suspend tracking while (re)framing the view
    /* The interim preview is a small embedded JPG, so the zoom that framed the full size
       image must be scaled up to frame the same content. Tracking divides it back out so
       the capture always stays in full size terms. 1.0 whenever a full image is shown. */
    qreal   interimZoomScale = 1.0;
    /* Browse loupe compare ("\" outside Develop, MW::toggleBrowseCompare): the OTHER
       picture of the current image (Camera / Original / Developed) shown in place of
       the cached one, for this image only, never persisted. showCompare keeps the
       displayed pixmap so endCompare can put it back without a cache round trip. Any
       real load (loadImage, loadImageInterim) drops it: those pixels supersede it.
       compareLabel() is the picture's word while it is up, empty otherwise. */
    void showCompare(const QImage &image, const QString &label);
    void endCompare();
    QString compareLabel() const { return compareShownLabel; }
    qreal refZoom;                      // adjusted to real screen pixels
    qreal toggleZoom;
    bool isRubberBand;
    int wheelDeltaThreshold = 20;



    DropShadowLabel *infoOverlay;
    DropShadowLabel *titleDropShadow;

    QByteArray tileBa;
    QString tileName;

    void exportImage();
    qreal getFitScaleFactor(QRectF container, QRectF content);
    /* Re-apply the zoom/pan captured for the current image at navigation
       (captureDevelopView), so a later same-image display (clean loadImage, developed
       setDevelopPreview) keeps the view instead of re-fitting. False if no match. */
    bool applyDevelopCapturedView();
    /* Image (== pmItem) coordinates -> coordinates in the pixmap actually held. Identity
       except during a Develop drag, where the item holds a screen-resolution proxy while
       presenting the full image size. Only pixel READS need this. */
    QPointF imageToPixmap(const QPointF &imagePt) const;
    /* While a Develop decode is in flight for the captured image, keep the capture in
       step with the live view (thumbnail click pan, zoom, scroll). */
    void refreshDevelopCapture();
    void clear();
    void setCursorHiding(bool hide);
    bool isBusy;
    void setBackgroundColor(QColor bg);
    bool isNullImage();

    void rotateByExifRotation(QImage &image, QString &imageFullPath);
    void rotateImage(int degrees);
    void setShootingInfo(QString text = "");
    void updateShootingInfo();
    QPoint scene2CW(QPointF pctPt);
    QSizeF vpNormSizeInScene();
    void focus();
    void sceneGeometry(QPoint &sceneOrigin, QRectF &sceneR, QRect &centralWidgetRect);
    void setBullseyeVisible(bool isVisible);
    void placeTarget(float x, float y);

    void changeInfoOverlay();
    QString infoText;
    int infoOverlayFontSize;

    ClassificationLabel *classificationLabel;
    // bool isFirstImageNewInstance;              // new folder, first image, set zoom = fit
    bool limitFit100Pct = true;

    bool panToFocus = false;

    void showRubber(QRect r);

    QString diagnostics();

    /* Greycard A1: the decode compare's timing table, bottom right of the loupe in
       Develop. group starts a block ("Demosaic", "Denoiser") on its first row; current
       marks the selected radio; dim a row with nothing to show. Empty hides it. */
    struct CompareRow { QString group, label, value; bool current = false, dim = false; };
    /* Not a slot: moc cannot parse a type declared under "slots:". */
    void setCompareTable(const QString &title, const QList<CompareRow> &rows);

    /* The color sampler (MW::setColorSampler). While armed a click on the photo reports a
       sample there, a press on a numbered point drags it, and an Opt/Alt click asks for
       the SCREEN to be read there. It stays armed. oneShot is for a color button's "Pick
       From Photo": any click takes the color under it, a point or not.
       Positions are in mask space (the whole photo, before the crop). */
    void beginColorSample(bool oneShot);
    void endColorSample();
    bool colorSampleArmed() const { return colorSampleMode; }
    /* In place of QWidget's, which are not virtual. While the color sampler is armed the
       pointer is its own: a render, a zoom, a new photo or the pointer passing an item
       all set the cursor too, and it stayed theirs until the next mouse move. */
    void setCursor(const QCursor &cursor);
    void unsetCursor();
    const QCursor &samplerCursor() const { return dropperCursor; }
    struct SampleMark
    {
        int number = 0;
        QPointF at;
        QColor color;
        bool lit = false;
    };
    /* The points to draw; none hides them. */
    void setSampleMarks(const QVector<SampleMark> &marks);
    /* Mask space -> 0..1 of the picture on the loupe. False when cropped away. */
    bool photoNormToShown(QPointF n, QPointF &shown) const;
    /* The color a sample taken at a place on the picture would have (set by MW), so the
       loupe panel's numbers are the ones the sample gets. */
    std::function<bool(QPointF shown, double rgb[3])> readShownColor;

public slots:
    bool loadImage(QString fPath, bool replace = false, QString src = "");
    /* Paint the embedded JPG preview immediately as a placeholder while the slow
       scene-linear RAW decode runs (Develop mode). Cheap (embedded JPG, not the sensor
       decode); the real developed image replaces it when the decode lands. Returns false
       (shows nothing) if the preview can't be read. */
    /* Placeholder while the slow scene-linear RAW decode runs. Uses the embedded JPG
       unless `substitute` supplies pixels -- a cached develop preview, which shows the
       DEVELOPED look instead of the untouched camera render. Framing is identical either
       way: both are reduced-resolution stand-ins for the same image. */
    bool loadImageInterim(QString fPath, const QImage &substitute = QImage());
    /* A cache miss with no Develop stand-in: show the thumbnail, presented at the full
       image's size so zoom and fit are in the same terms as the real image that
       replaces it. Returns false (shows nothing) without a thumbnail. Documentation
       4.4.14. */
    bool loadImagePlaceholder(const QString &fPath, const QImage &thumb, QSize fullSize);
    /* A random-order slideshow's next slide, decoded ahead by MW::slideShowPrefetchRandom
       (the ImageCache is off in random order). loadImage uses it once, on a cache miss. */
    void setSlidePrefetch(const QString &key, const QImage &image)
        { slidePrefetchKey = key; slidePrefetchImage = image; }
    bool isFullyShown(const QString &fPath) const { return loupeShown.isFull(fPath); }
    LoupeShown::Kind shownKind() const { return loupeShown.state(); }
    QString loupeShownName() const { return loupeShown.stateName(); }
    /* Record the zoom/pan of the outgoing image for a Develop navigation to fPath.
       Must be called before the displayed pixmap is replaced, while the live scroll
       state is still that of the image being left. */
    void captureDevelopView(const QString &fPath);
    /* Swap the displayed pixmap to an already-rendered QImage (a Develop preview)
       without re-decoding or refitting -- the DISPLAYED dimensions are unchanged, only
       the pixels differ.

       displaySize (optional) is the size `image` stands in for: the interactive proxy
       renders at screen resolution, and passing the full size here lets the item present
       that size to the scene while holding the small pixmap, instead of the caller
       upscaling a 50MP QImage per drag tick. Omit it when `image` IS the full render. */
    void setDevelopPreview(const QImage &image, QSize displaySize = QSize());
    /* The same, from a pixmap already in hand (no QImage round trip). */
    void setDevelopPreviewPixmap(const QPixmap &pm, QSize displaySize = QSize());
    void monitorCursorState();
    void copyImage();
    void panTo(float xPct, float yPct);
    void predictPanToFocus();
    QPointF predictFocus(const QImage &image);   // focus point as fraction of w/h
    QSize viewportInScene();
    void showNormalizedViewport(bool adjustCenter, bool refresh, QString src);
    void updateToggleZoom(qreal toggleZoomValue);
    void zoomIn();
    void zoomOut();
    void zoomToFit();
    void zoomTo(qreal zoomTo);
    void zoomToggle();
    void resetFitZoom();
    void setFitZoom();
    void hideCursor();
    void refresh();
    void setClassificationBadgeImageDiam(int d);
    void activateRubberBand();
    void quitRubberBand();

    /* Develop: hold Space to temporarily borrow the loupe zoom/pan gesture over any
       active mask / spot / crop tool (click toggles zoom, drag pans); release resumes the
       tool. MW's global event filter drives this on Space press/release, since ImageView
       usually lacks keyboard focus in Develop mode. A change arriving mid-gesture is
       deferred to the next mouse release (see spacePanDeferred). The plain crop tool pans
       without Space, so there Space does the opposite: it cancels the pan, and a drag
       inside the frame draws a new one (cropPanCancelled). */
    void setSpacePanOverride(bool on);

    /* Develop mask editing. beginMaskEdit makes a spatial mask tool the active overlay target (its
       geometry drawn over the image, draggable); endMaskEdit clears it. setMaskFeather live-updates
       the ramp softness from the Feather slider. Geometry is normalized image coords (0..1). */
    void beginMaskEdit(int tool, int op, bool inverted, const QString &paramsJson, double feather);
    void endMaskEdit();
    /* The open submask is a Refine Brush in this mode (0 Add, 1 Remove, 2 Fix Edge), or
       3 while the mask-level Refine Edge area is being painted, or -1 for anything else.
       It is painted as the Brush, so the cursor's centre glyph reads this to say +, - or
       nothing (DevelopProperties::refineBrushModeChanged). Mode 3 also hands the
       coverage display to the real veil throughout (maskBrushOwnsTint): a refine stroke
       does not add its own footprint, so the brush's live preview would lie. Mode 4 is
       Paint missed sky: the veil stays the picture for the same reason, the stroke in
       progress shows as a light wash, nothing is worked out until it ends, and Opt
       always erases. */
    void setRefineBrushMode(int mode);
    /* Regenerative spot fill: arm/disarm the spot-removal brush. Stroke capture + pins
       land in the next increment; a finished stroke emits spotStrokeCommitted
       (FillSpotGeom paramsJson: size/feather/pts). */
    /* A pixel layer's Move or Eraser (Develop/Layers/layertool.h). mode is LayerTool::Mode,
       Off putting it away; frame is the photo's full size, oriented and uncropped. The
       gestures come out of layerTool()'s own signals. */
    void setLayerTool(int mode, const PixelContent &content, const QSizeF &frame);
    void setLayerContent(const PixelContent &content);
    LayerTool *layerTool() const { return layerCanvas; }
    /* With no tool in hand: the annotations (texts, shapes or paint) of the selected layer
       and of `others`, to select by clicking them (Develop/Layers/itempicker.h). An empty
       content = none on the selected one. */
    void setLayerItems(const PixelContent &content, const QVector<int> &selected,
                       const QVector<LayerItems::Layer> &others, const QSizeF &frame);
    ItemPicker *itemPicker() const { return itemCanvas; }
    /* Zoomed in, pan until this part of the photo is in view (normalized in the oriented
       frame, as a layer's place is). */
    void panToShow(const QPolygonF &photoNorm);
    bool showsItems() const;            // not while a tool has the canvas
    /* The Lasso and the Marquee (Develop/selectiontool.h), on while such a submask is the
       one being edited. */
    SelectionTool *selectionTool() const { return selectCanvas; }
    /* The Lighting submask's sun (Develop/lighttool.h): the arrow keys, while the pointer
       is on it. */
    LightTool *lightTool() const { return lightCanvas; }
    bool lightWants(const QKeyEvent *event) const;
    /* Is this key the Lasso's now? Not while a tool or picker taken up over it has the
       canvas: its keys follow the mouse. */
    bool selectionWants(const QKeyEvent *event) const;
    /* What the middle of the view shows, in normalized uncropped photo coordinates kept
       inside the photo: where a paste with nowhere better to go lands. */
    QPointF viewCenterNorm() const;
    void beginSpotEdit();
    void endSpotEdit();
    /* The Replace tool's [ ] Enter Esc; true when used. Also called by the Develop key
       arbiter, since focus is usually in the dock while the tool is armed. */
    bool spotToolKey(QKeyEvent *event);
    bool spotToolWants(const QKeyEvent *event) const;   // spotToolKey would use it
    /* Opt pressed/released: repaint a brush cursor whose centre glyph reads the key
       (mask brush + / - / x, Replace Fill/Inpaint + / red -). Called by MW's filter too,
       since focus is usually in the dock while a brush is armed. */
    void syncBrushCursorModifiers();
    /* Shift+[ / Shift+] (Lightroom's feather keys): softer / harder edge on a Linear,
       Radial or Beam gradient or the Brush, the key form of Shift + wheel. Called by
       the Develop key arbiter so they work wherever the focus is. */
    bool maskFeatherKeyWants(const QKeyEvent *event) const;
    void maskFeatherKey(const QKeyEvent *event);
    /* Object Mask: the perimeter strokes accumulate here until Build Mask, as the
       Replace tool's Fill paint waits for Replace. Return/Enter builds (once the trace
       closes) and Esc cancels the strokes since the last build; with nothing waiting
       both fall through to their usual mask meaning. Called by the Develop key arbiter,
       since focus is usually in the dock. The Mask panel's Build Mask / Cancel buttons
       run buildObjectMask / cancelObjectStrokes. */
    bool objectToolWants(const QKeyEvent *event) const;
    void objectToolKey(const QKeyEvent *event);
    bool objectBuildPending() const;     // strokes painted since the last build
    bool objectCanBuild() const;         // ... and the trace closes (or is empty)
    void buildObjectMask();
    void cancelObjectStrokes();
    /* H in Develop (Lightroom's hide pins): hide the on-image pins and handles -- the
       Linear / Radial / Beam handles and the Replace tool's spot and source pins. While
       hidden they are not grabbable either (a press there pans or paints instead), so
       an invisible handle can never be dragged by accident. The tint, the brush cursor
       and painted areas still show. Cleared when Develop mode is left. */
    void setToolPinsHidden(bool hidden);
    bool toolPinsHidden() const { return pinsHidden; }
    bool toolHasPins() const;           // is a tool with pins/handles open right now?
    /* Fill / Object pending paint: commit replaces the painted area (Return/Enter);
       cancel clears it, or turns the tool off when nothing is painted (Esc). Also the
       Replace panel's Replace and Cancel buttons. */
    void commitSpotPaint();
    void cancelSpotPaint();
    /* The Replace brush size (diameter % of the long edge). setSpotBrushSize clamps to
       spotSizeMin..100 and emits spotBrushSizeChanged when it moves; the wheel and [ ]
       go through it too, so the Replace panel's Size slider follows them. */
    double spotSize() const { return spotBrushSize; }
    void setSpotBrushSize(double size);
    /* From the panel slider: as setSpotBrushSize, and while the pointer is off the image
       the brush ring is drawn at the view centre for a moment, so the size can be seen
       while dragging the slider. */
    void previewSpotBrushSize(double size);
    /* White-balance dropper: arm/disarm "click a neutral". A click emits wbSampled with
       the normalized image point and the tool disarms itself (the dock does the color
       solve -- ImageView only reports where). */
    void beginWbPick();
    void endWbPick();
    /* Detail 1:1 preview location picker: arm/disarm "click the patch to inspect". A
       click emits detailPointPicked with the normalized image point and the tool disarms
       itself, exactly like the WB dropper -- ImageView only reports where. The point is
       a VIEW setting (which patch the Detail panel magnifies), not an edit, so nothing
       here touches EditParams. */
    void beginDetailPick();
    void endDetailPick();
    bool detailPickArmed() const { return detailPickMode; }
    /* Lens Blur's focus picker: the same one-shot arrangement. A click emits
       lensFocusPicked with the MASK-space normalized point (where the depth field is
       indexed); MW turns it into a focus depth. */
    void beginLensFocusPick();
    void endLensFocusPick();
    /* Point Color eyedropper: arm/disarm "click a color to adjust". One-shot like the WB
       dropper -- a click emits pointColorPicked with the DISPLAYED normalized point (the
       space developShownImage is indexed in, as for the Curves picker) and the dock
       disarms us. */
    void beginPointColorPick();
    void endPointColorPick();
    /* Curves panel point picker: arm/disarm "click a pixel to add a point to the tone
       curve". Unlike the dropper and the Detail picker this is NOT one-shot -- the dock
       holds it armed while its toggle is on, the Curves panel is expanded and the mode is
       Point, and disarms it when any of those goes (DevelopProperties::wantsCurvePointPick).
       While armed the cursor is a selector and the loupe's click-to-toggle-zoom is
       suspended; a click emits curvePointPicked with the normalized image point and the
       tool stays armed, so points can be placed one after another. */
    void beginCurvePick();
    void endCurvePick();
    /* Leaving Develop: put back the loupe's own cursor (open hand when zoomed, else the
       arrow) once no Develop tool holds the canvas. The tools' end* calls restore it
       too, but the hide that ends some of them can race the pointer sitting still. */
    void resetToolCursor();
    /* The sample point currently shown by the Detail preview (normalized), so the loupe
       can mark it while Detail is open, and clearing it when nothing is picked. Separate
       calls rather than a null-point sentinel: (0,0) is a legitimate pick. */
    void setDetailPoint(QPointF n);
    void clearDetailPoint();
    /* Replace-panel mode (FillSpotGeom::Kind): Spot = click only (no drag); Heal /
       Clone = drag one stroke; Fill / Object = paint an area, Enter commits. The
       committed paramsJson carries it as "kind". */
    void setSpotReplaceMode(int mode);
    /* The dock pushes the current image's spots (FillSpot paramsJson, in stack order):
       a pin at each centroid, plus a draggable source pin for Heal / Clone. */
    void setSpotPins(const QStringList &spotParams);
    /* The whole-mask mask (all Add/Subtract tools composited) as a red coverage tint, shown under
       the active tool's handles while any mask tool is expanded. MW builds it (buildMaskBuffer);
       clear when no tool is expanded. */
    void setScopeMaskTint(const QImage &tint);
    void clearScopeMaskTint();
    /* The focus submask's boundary (same mask space and size as the tint), drawn over
       it. Not shown steadily: flash = true shows it at full strength, holds, then fades
       it out (outlineFade) -- MW passes true only when the selected submask changes. A
       new outline with flash = false replaces the image without restarting the fade, so
       a drag keeps it in step while it is still showing. A null image clears it. */
    void setScopeMaskOutline(const QImage &outline, bool flash);
    void setScopeHasMask(bool hasMask);
    /* Marching ants round the band Refine Edge works in, while its slider is worked
       (MW::updateRefineAnts). In mask space, 0..1; an empty path stops them. Drawn whether
       or not the overlay is shown. */
    void setRefineAnts(const QPainterPath &path);

    /* The Detail panel's SHARPENING mask preview (MW::updateSharpenMaskPreview): the
       sharpen edge gate as a GRAYSCALE image -- white sharpened, black protected -- shown
       over the photo while Opt is held during a Masking drag, as Lightroom does it. It is
       opaque and covers the photo; that is the point, and it is why it lives only for the
       duration of the drag. Unlike the mask veil it is derived from the DISPLAYED
       developed frame, so it is already in displayed (post-geometry) space and is
       stretched straight over the pixmap -- it must NOT go through maskNormToItem. */
    void setSharpenMaskImage(const QImage &mask);
    void clearSharpenMaskImage();
    /* The clipping overlay (J) and focus peaking (Shift+J), MW::updateClipOverlay: ARGB
       in displayed space like the sharpen mask, transparent where nothing is painted. */
    void setClipOverlayImage(const QImage &overlay);
    void clearClipOverlayImage();

    /* The develop GEOMETRY (crop / straighten / warp) the displayed image was rendered
       WITH, plus the oriented full-frame size it was applied to. Geometry is the LAST
       render stage, while every mask / spot coordinate is normalized in its INPUT space
       (the uncropped oriented frame) so edits stay glued to the photo when the crop
       changes. Pushing it here lets the overlays map between the two: without it a
       cropped image paints its masks in the wrong place. Push identity (default) whenever
       the render suppresses the geometry, e.g. while the crop tool is open. */
    void setDevelopGeometry(const Geometry &g, QSize orientedSrcSize);

    /* "Still rendering" chip, top-right of the loupe. MW raises it while a SLOW develop
       stage is in flight -- the scene-linear RAW decode on an image switch, and the
       full-resolution settle render -- so the interim frame on screen is labelled as
       such. Not used for the sub-second interactive proxy tick. With no MW hint, the
       chip also labels the scaled-up thumbnail a cache miss shows (renderingChipText). */
    void setRenderingHint(const QString &msg);
    void clearRenderingHint();
    /* The soft proof's badge, bottom left of the loupe in Develop ("Proof:
       sRGB · gamut"). Empty hides it. A click on it emits proofBadgeClicked. */
    void setProofBadge(const QString &text);
    /* Op-indicator content for the on-canvas chip, pushed by MW when it rebuilds the
       tint: the submask being defined and the op the veil is previewing (-1 = none, so
       the chip is skipped). showHint adds the modifier reminder (2nd+ submask only).
       action is a line on the chip that can be clicked (maskLegendActionClicked): the
       Sky submask's offer to paint what it missed. Empty = none.
       Drawn in drawForeground while the overlay is visible. */
    void setMaskLegend(const QString &submaskName, int op, bool showHint,
                       const QString &action = QString());
    bool isPaintingSky() const { return refineBrushMode == 4; }
    /* True while a brush/object stroke is being painted. */
    bool maskStrokeInFlight() const { return maskPainting || maskObjDrawing; }
    /* True while the brush/object tool's OWN live preview stands in for the whole-mask
       veil: during a stroke, and on past the release until MW pushes a veil that includes
       that stroke (maskBrushVeilStale). Without the second half the coverage blinked back
       to the pre-stroke veil the moment the mouse came up -- the stroke just painted
       vanished until the render tick caught up, exactly when the user is lining up the
       next stroke. Not for a Subtract/Intersect stroke: there the local preview paints
       where coverage is being REMOVED, so the real veil is the honest picture. */
    bool maskBrushOwnsTint() const
    {
        if ((maskTool != 2 && !maskIsObject()) || maskLegendOp > 0) return false;
        /* Refine Edge painting: the stroke changes the mask only where the refine says
           so, which only the real veil shows (MW rebuilds it live for this case). */
        if (refineBrushMode == 3 || isPaintingSky()) return false;
        if (maskStrokeInFlight()) return true;
        /* Past the release the stand-in only holds while it is actually being drawn:
           the per-tool draw is hover-gated, so off the image the (stale) veil is still
           better than no coverage at all. */
        return maskBrushVeilStale && maskHover && !maskBrushPreview.isNull();
    }
    /* Whether the whole-mask veil would actually be PAINTED. MW asks before building
       it: the veil is a full-resolution overlay rebuilt on every drag tick, and while
       it is hidden drawForeground ignores it, so building it is pure cost. */
    bool maskTintVisible() const { return !maskTintHidden; }
    /* Whether the veil is DRAWN: the toggle's state, or a submask-row hover peeking
       through a hidden toggle (setMaskTintPeek). MW builds the veil when this is true.
       maskTintVisible() stays the toggle's own state, for "O" and the swatch. */
    bool maskTintShown() const { return !maskTintHidden || maskTintPeek; }
    /* Whether there is anything to tint at all: a mask tool is expanded, or the active
       scope has a committed mask (scopeHasMask, pushed by MW::updateMaskOverlayTint).
       False on the Global scope (no mask), where the tint toggle has nothing to act on
       -- the action-row button reads this to show itself as unavailable instead of
       silently doing nothing. It must NOT key off the built veil (scopeMaskTint): MW
       skips building it while hidden, and the tint starts hidden, so that would refuse
       the very toggle that shows it. */
    bool maskTintAvailable() const
         { return maskEditMode || scopeHasMask || !scopeMaskTint.isNull(); }
    /* True while the in-flight stroke is an ERASE (Opt held AND the submask already had
       coverage to erase). Only then does Opt belong to the stroke, so only then must MW
       stop reading it as the Subtract op modifier -- an Opt stroke on an empty submask
       is a normal paint that still means "this submask subtracts". */
    bool maskStrokeIsErase() const;
    /* Would Opt make the NEXT brush/object press an erase? (The press tests exactly
       this.) Between erase strokes, with Opt still held, MW must not read Opt as the
       Subtract op either, or the veil would flip the whole submask to Subtract every
       time the button comes up. */
    bool maskOptWouldErase() const;
    /* Edit > Undo (Cmd+Z) while a Brush, Object or Lasso mask is drawn takes back its
       last stroke or outline rather than a History step: MW::undoEdit tries this first
       and falls back to History when it returns false (no tool armed, or no stroke
       left). Works wherever the focus is, unlike the keyPressEvent path it supersedes. */
    bool hasMaskStrokeToUndo() const;
    bool undoMaskStroke();
    /* "M": hide/show the mask overlay tint (both the whole-mask composite and the per-tool preview)
       while editing a mask -- handles/cursor stay so editing continues. No-op outside mask editing. */
    void toggleMaskTint();
    /* Force the mask overlay tint hidden (e.g. an adjustment slider was changed so the
       user can see the effect on the masked pixels). No-op outside mask editing or if
       already hidden. */
    void hideMaskTint();
    /* Force the mask overlay tint shown again (e.g. another scope was selected, so its
       combined mask should be visible). No-op if it is already showing. */
    void showMaskTint();
    /* A submask row in the Mask panel is hovered (true) or the hover ended: draw the
       veil for the duration even when the toggle has it hidden. maskTintHidden is not
       touched, so the toggle's state is exactly what it was when the hover ends. */
    void setMaskTintPeek(bool on);
    void setMaskFeather(double feather);
    /* Rotation slider: turn the Linear Gradient about its centre to `deg` (see
       maskLinearAngle), keeping its feather; persists via maskGeometryChanged. */
    void setMaskLinearAngle(double deg);
    /* Beam Width/Taper changed in the panel: adopt the submask's new params. */
    void setMaskBeamShape(const QString &paramsJson);
    void setMaskInverted(bool inverted);
    void setMaskBrushSettings(double size, double feather, double flow, bool autoMask);
    /* Content-range tools (Luminance/Color Range): the dock changed lo/hi/refine (or samples) ->
       rebuild the coverage tint from the shared RangeRef. */
    void setMaskRangeParams(const QString &paramsJson);
    /* ------- Segmenter -------
       The objects MW found in the current image (null until the search finishes, or
       when it is cleared), the search's progress (0..100, -1 idle) and a one-line
       message when it cannot run. The canvas highlights the object under the pointer
       and a click adds it to the submask or removes it. setSegmenterDetail picks the
       level of the object hierarchy offered: 0 whole objects, 1 parts, 2 details. */
    void setSegmentation(std::shared_ptr<const Segmenter::Segmentation> s);
    void setSegmenterProgress(int pct);
    void setSegmenterMessage(const QString &msg);
    void setSegmenterDetail(int level);
    /* Build (once per image) + register the brush auto-mask luminance guide. Public so
       the develop render can guarantee it exists before rasterizing a lum auto-mask
       brush (GUI thread). */
    void ensureAutoGuide();

    /* Develop crop editing (Transform panel). beginCropEdit enters the Lightroom-style crop:
       the crop frame is anchored at a fixed centred "stage" in the viewport and the image is
       zoomed/panned BEHIND it, so dragging inside the frame pans the image while the frame stays
       put; the 8 edge/corner handles resize the frame. The crop rectangle is the source of truth
       in normalized image coords (0..1). endCropEdit restores the normal fit/zoom view. */
    void beginCropEdit(double aspect, bool locked, bool flipped,
                       QRectF initialCrop = QRectF(0, 0, 1, 1));
    /* committed, when given, is the geometry the session is closing with: the frame on
       screen is cropped to it at once (cropPaintResult), so the loupe goes straight to
       the result instead of showing the full frame until the cropped render lands. */
    void endCropEdit(const Geometry *committed = nullptr);
    /* WHICH CANVAS THE OVERLAY BELONGS ON. The overlay is drawn, and the frame seated,
       only while the loupe shows a crop-free frame of `path`: a frame whose geometry is
       `canvas` (the stored geometry with the crop suppressed). Until then the session is
       open but hidden (cropCanvasPending). `stored` is the geometry a cached develop
       preview carries, `browse` the one a Browse-mode picture carries (stored when
       Browse shows developed pictures, else identity). Set before beginCropEdit and on
       every change of image or stored geometry (MW::setDevelopCropCanvas). */
    void setCropCanvas(const QString &path, const Geometry &canvas,
                       const Geometry &stored, const Geometry &browse);
    /* The overlay's rectangle means something only once it has been seated on the right
       canvas; before that, committing it would write a crop fitted to another picture. */
    bool cropCanvasConfirmed() const { return cropEditMode && cropConfirmed; }
    /* Crop tool modifiers: Cmd (Ctrl on Windows/Linux) = Level, Opt (Alt) = Warp. Reads the
       live modifier state and refreshes the frame style + hover cursor. Called from MW's
       event filter on a bare modifier press/release (ImageView rarely holds focus in
       Develop) and from mouseMoveEvent. No-op unless the crop tool is open. */
    void cropSyncModifiers();
    /* aspect = w/h, 0 = free ("As shot"). refit == false RELEASES a ratio instead of
       choosing one (the selected custom aspect was deleted): the constraint goes, but the
       crop frame is left exactly where it is -- a deletion in a combo must not re-shape
       the picture. */
    void setCropAspect(double aspect, bool locked, bool flipped, bool refit = true);
    /* Toggle the crop between landscape and portrait: inverts the enforced aspect and
       rotates the current crop box 90 degrees (locked -> refit to the inverted ratio;
       free -> swap w/h). */
    void setCropAspectFlip(bool flipped);
    QRectF cropRect() const { return cropN; }         // current crop (normalized), for commit
    /* The w/h ratio to store with cropRect() (Geometry::cropAspect): the chosen ratio,
       flip-aware, when the frame is at it; 0 for "As shot" (its ratio is measured on
       the proxy), a warp, or a frame that has left the ratio (unlocked drag, clamp). */
    qreal  cropRatio() const;
    /* Re-seat the open overlay on another image's stored crop (the current image changed
       mid-session). No refit and no cropSettled: nothing has been edited yet. */
    void cropSetRect(QRectF n);
    /* Warp (4-point perspective) accessors for the commit/persist flow (MW::rectifyDevelopCrop):
       cropIsWarp = a quad is being traced; cropQuad fills the 4 corners (normalized, TL,TR,BR,BL);
       computeRectifyCrop runs the warp engine on the displayed image and returns the rectangle the
       traced quad becomes (the crop after a warp, normalized in the warped canvas), or an invalid
       rect on a degenerate quad. */
    bool   cropIsWarp() const { return cropWarp; }
    // the crop's full-res output size while the crop tool is open, else empty (status bar)
    QSize  cropLivePixelSize() const { return cropActive() ? cropPixelSize() : QSize(); }
    void   cropQuad(double q[8]) const;
    QRectF computeRectifyCrop() const;

    /* Kaleidoscope (Effects > Kaleidoscope, shown by MW::syncDevelopKaleidoOverlay while
       that effect is on show): an overlay on the RENDERED kaleidoscope --
       a centre handle to drag, a spoke handle that turns the mirror lines, and faint
       lines on every wedge seam. Coordinates are normalized in the displayed image (the
       geometry stage's output, which is the kaleidoscope's own space). Drags emit
       kaleidoEdited; MW writes the geometry and re-renders. beginKaleido also re-syncs
       the overlay after a slider edit. segments is the number of seams to draw (0 for
       none); diskRadius > 0 also draws a circle of that multiple of half the image's
       short side (the Hyperbolic disk's rim, the Polar planet's edge). */
    void   beginKaleido(QPointF centreN, double angleDeg, int segments,
                        double diskRadius = 0.0);
    /* The same overlay for Effects > Blur (MW::syncDevelopEffectHandles), in the MASK
       space -- the oriented, uncropped frame the blur is stored in -- mapped onto the
       displayed image through the geometry (maskNormToViewport / maskViewportToNorm).
       type is ArtBlur::Type: Spin / Zoom show the centre, Motion the direction spoke,
       Tilt-shift both plus the band (bandHalf, bandRamp: fractions of the frame's long
       edge). Drags emit blurHandlesEdited. endKaleido ends either. */
    void   beginBlurHandles(QPointF centreN, double angleDeg, int type, double bandHalf,
                            double bandRamp);
    void   endKaleido();
    bool   kaleidoActive() const { return kaleidoMode && pmItem && pmItem->isVisible(); }
    /* True while an overlay is drawn in the geometry stage's INPUT space (a mask tool, a
       committed mask's tint, the spot brush): the kaleidoscope's fold cannot be mapped
       through, so MW renders without it until this goes false again. Also while the crop
       tool's level (Cmd) or warp (Opt, or a traced quad awaiting Rectify) is in play: a
       horizon or a building's edges are traced on the photo, not on the pattern. The
       plain crop frame keeps the pattern (MW::developCropFold). */
    bool   needsUnfoldedFrame() const
           { return maskEditMode || spotEditMode || (scopeHasMask && maskTintShown())
                    || (cropEditMode && (cropAltHeld || cropCmdHeld || cropWarp
                                         || cropLevelMode)); }

signals:
    void proofBadgeClicked();               // MW turns the soft proof off
    void maskLegendActionClicked();         // the submask chip's action line
    void togglePick();
    void updateStatus(bool, QString, QString);
    void setCentralMessage(QString msg);
    void killSlideshow();                   // only call when slideshow is active
    void keyPress(QKeyEvent *event);
    void mouseSideKeyPress(int direction);  // logitech mouse NativeGesture event
    void zoomChange(qreal zoomValue, QString src);
    void loupeRect(QSizeF vpSizeN, qreal vpA, QPointF vpCntr, bool refresh);
    void showLoupeRect(bool isVisible);

    void handleDrop(QString fPath);
//    void handleDrop(QDropEvent *event);
//    void handleDrop(const QMimeData *mimeData);
    void embellish(QString fPath, QString src);
    void newTile();
    void focusClick(QString path, float x, float y, QString type, QImage image);
    /* Cursor over the loupe: normalized (0..1) position within the displayed image, for the
       Develop scopes' live readout marker; cursorLeftImage when it leaves the image. */
    void cursorImagePos(double xFraction, double yFraction);
    void cursorLeftImage();
    /* The mask overlay was dragged: the active tool's new geometry as paramsJson, for the dock to
       persist into the MaskComponent. */
    void maskGeometryChanged(const QString &paramsJson);
    /* The mask overlay tint was shown/hidden (by "O", by an adjustment slider, or by
       the start of a new mask edit) so the dock's scope menu shows the matching check
       state. */
    void maskTintVisibilityChanged(bool shown);
    /* There is now (or is no longer) a mask overlay to show/hide -- a tool was expanded
       or collapsed, or a committed-mask composite appeared/vanished. Drives the enabled
       look of the Mask band's tint swatch. */
    void maskTintAvailabilityChanged(bool available);
    /* The user began SHAPING the pending submask -- a brush/object stroke, or a mask
       handle drag. The dock latches the combine op held at this instant
       (DevelopProperties::latchMaskOp) so it survives the modifier being released. */
    void maskOpActionStarted();
    /* A brush/object stroke started (true) or finished (false). While it runs Opt means
       "erase from this stroke", so MW re-reads the combine modifiers on each edge: the
       previewed op drops to Add for the stroke and returns to what is held afterwards. */
    void maskStrokeStateChanged(bool painting);
    /* Brush size changed on the canvas ([ ] keys or two-finger drag); sync the dock. */
    void maskBrushSizeRequested(double size);
    /* Feather changed on the canvas (Shift + wheel / two-finger drag over a gradient or
       brush mask); sync the dock slider + persist. */
    void maskFeatherRequested(double feather);
    /* A Linear Gradient end-handle drag set the feather (the handles ARE the ramp's
       extent). Sync the dock slider and store it only: the drag's own geometry emit
       re-composites and records the history entry. */
    void maskFeatherDragged(double feather);
    /* The Linear Gradient's rotation (degrees, see maskLinearAngle) as the canvas has it:
       on beginMaskEdit and on every end-handle drag. Syncs the Rotation slider only. */
    void maskAngleReported(double deg);
    /* Auto-mask toggled on the canvas ("A"); sync the dock checkbox. */
    void maskBrushAutoMaskRequested(bool on);
    /* [ / ] over the photo stepped the Segmenter's Detail level; the dock shows it. */
    void segmenterDetailRequested(int level);
    /* The crop rectangle changed (drag/resize/pan); normalized image coords, for persistence. */
    void cropChanged(double x, double y, double w, double h);
    /* A crop gesture finished (release, Space-pan release, aspect / flip change): the
       rectangle is final for now and MW commits it to the image (MW::commitDevelopCrop),
       so a switch to another image cannot drop it. Not emitted mid-drag or while warping. */
    void cropSettled();
    /* A free (unlocked) handle drag left the crop off its chosen ratio; the view has
       adopted the frame's own ratio and the Transform panel should show "Custom". */
    void cropAspectFreed();
    /* A level line was drawn: the leveling angle to ADD to the straighten (degrees, nearest H/V). */
    void levelAngleChanged(double deltaDeg);
    /* Warp mode: user asked to commit the traced quad (Enter/Return or double-click). */
    void warpCommitRequested();
    /* Kaleido: the centre (normalized, displayed image) or the angle was dragged.
       finished is true on the release, so history can close the gesture. */
    void kaleidoEdited(double x, double y, double angleDeg, bool finished);
    /* Effects > Blur's centre (normalized, MASK space) or angle (frame degrees) was
       dragged; finished on the release. */
    void blurHandlesEdited(double x, double y, double angleDeg, bool finished);
    /* needsUnfoldedFrame() flipped: re-render so the kaleidoscope comes off / goes back. */
    void unfoldedFrameNeedChanged();
    /* A regenerative-fill spot stroke finished: FillSpotGeom paramsJson (size/feather/
       pts), for DevelopProperties to append as a FillSpot. */
    void spotStrokeCommitted(const QString &paramsJson);
    /* The white-balance dropper was clicked at this normalized image point. skin =
       Opt/Alt was held: correct from a SKIN sample rather than a neutral one. */
    void wbSampled(double nx, double ny, bool skin);
    void wbPickExited();            // dismissed with Esc
    /* The Detail 1:1 preview's location picker was clicked at this normalized point. */
    void detailPointPicked(double nx, double ny);
    void detailPickExited();        // dismissed with Esc
    void lensFocusPicked(double nx, double ny);
    void lensFocusPickExited();     // dismissed with Esc
    void pointColorPicked(double xFraction, double yFraction);
    /* Paint, held with Opt: the same, for the color to paint with. */
    void paintColorWanted(double xFraction, double yFraction);
    void pointColorPickExited();    // dismissed with Esc
    void colorSampled(QPointF at);                          // mask space
    void colorSampleMoved(int number, QPointF at, bool done);
    void colorSampleClicked(int number);                    // pressed: light it
    void screenSampleWanted(QPoint globalPos);              // Opt/Alt click
    void colorSampleExited();       // dismissed with Esc
    /* The Curves point picker was clicked at this normalized image point. */
    void curvePointPicked(double nx, double ny);
    /* A spot pin was clicked (remove that spot), or Escape disarmed the tool. */
    void spotRemoveRequested(int index);
    void spotToolExited();
    /* Fill / Object: a painted area now waits for Replace (true), or no longer does
       (committed, cleared, mode switch, tool off). */
    void spotPendingChanged(bool hasPending);
    /* Object Mask: strokes wait for Build Mask (pending), whether they enclose
       something to build from (canBuild), and whether any stroke is down at all
       (hasStrokes). Sent when any of the three changes, and on begin/end. */
    void objectPendingChanged(bool pending, bool canBuild, bool hasStrokes);
    void spotBrushSizeChanged(double size);     // wheel, [ ], or setSpotBrushSize
    /* A Heal / Clone source pin was dragged: the new source offset from the spot's
       centroid, normalized (dx of the width, dy of the height). */
    void spotSourceMoved(int index, QPointF offset);

private slots:
    void wheelStopped();
//    void upgradeToFullSize();

protected:
    void resizeEvent(QResizeEvent *event) override;
    void scrollContentsBy(int dx, int dy) override;
    void wheelEvent(QWheelEvent *event) override;
    void wheelZoom(QWheelEvent *event);     // Develop: wheel / two-finger scroll = zoom
    void nativeGestureEvent(QNativeGestureEvent *event);
    bool event(QEvent *event) override;
    void keyPressEvent(QKeyEvent *event) override;
    void keyReleaseEvent(QKeyEvent *event) override;
    void mouseDoubleClickEvent(QMouseEvent *event) override;
    void mousePressEvent(QMouseEvent *event) override;
    void mouseMoveEvent(QMouseEvent *event) override;
    void mouseReleaseEvent(QMouseEvent *event) override;
    void enterEvent(QEnterEvent *event) override;
    void leaveEvent(QEvent *event) override;

//    void dropEvent(QDropEvent *event) override;
    void dragEnterEvent(QDragEnterEvent *event) override;

    /* Painted AFTER the scene so the white-balance loupe sits on top of every overlay
       (drawForeground has too many early-return paths to guarantee that). */
    void paintEvent(QPaintEvent *event) override;
    void drawForeground(QPainter *painter, const QRectF &rect) override;   // mask overlay

private:
    QString slidePrefetchKey;
    QImage slidePrefetchImage;
    void noJpgAvailable();
    // forget a Browse compare WITHOUT restoring (a real load is replacing the pixels)
    void dropCompare();
    QPixmap compareSavedPixmap;
    QSize   compareSavedSize;
    QString compareShownLabel;
    QString comparePath;
    QString compareSavedShownPath;      // developShownPath / Key before the compare
    qint64  compareSavedShownKey = 0;
    void scale(bool isNewImage = false);
    qreal getZoom();

    QPointF getScrollPct();
    void getScrollBarStatus();
    void setScrollBars(QPointF scrollPct);
    void scrollChange(int value);

    QWidget *mainWindow;
    Metadata *metadata;
    DataModel *dm;
    Selection *sel;
    ImageCacheData *icd;
    IconView *thumbView;
    FocusPredictor *focusPredictor;

    bool sceneBiggerThanView();
    bool resizeIsSmaller();
    void placeClassificationBadge();
    // void placeTarget(float x, float y);

    InfoString *infoString;

    QPointF focusPrediction;
    QLabel *bullseye;

    QTimer *mouseMovementTimer;                     // control cursor during slideshow
    QElapsedTimer *mouseMovementElapsedTimer;       // detect valid mouse drag
    int mouseMovementPixels;                        // detect valid mouse drag
    QTimer wheelTimer;
    bool wheelSpinningOnEntry;

    struct intSize
    {
        int w;
        int h;
        int x;
        int y;
    };

//    intSize f;     // label in fit view

    struct floatSize
    {
        float w;
        float h;
    };

    struct pt
    {
        int x;
        int y;
    };

    typedef pt pt;
    pt mouse;

    struct scrollStatus {
        int hVal;
        int hMax;
        int hMin;
        qreal hPct;
        int vVal;
        int vMax;
        int vMin;
        qreal vPct;
    } scrl;

    QPointF scrollPct;                    // current position
    QPoint mousePressPt;                  // for mouse scrolling and mouse drag
    QPoint mouseDragPt;                   // for mouse scrolling and mouse drag
    QPointF vpCntrN = QPointF(0.5,0.5);   // for vp box in IconView

//    QPointF compareMouseRelLoc;
    QSize preview;
    QSize full;

    int classificationBadgeDiam;

    bool isLoadingImage;        // suppress updates in showNormalizedViewport
    bool cursorIsHidden;        // use for slideshow and full screen - review rgh
    bool moveImageLocked;       // control when con drag image around
    bool isScrollable;
    bool isMouseDrag;
    bool isTrackpadScroll;
    bool isLeftMouseBtnPressed;
    bool isMouseDoubleClick;
    bool isLocalMouseClick = false;

    int scrollCount;

//    qreal previewScaleMax;
    qreal zoomInc = 0.1;    // 10% delta
    qreal zoomMin = 0.05;   // 5% of original  rgh add to pref
    qreal zoomMax = 8.0;    // 800% of original
//    qreal zoom100Pct;

    QPoint origin;
    QRubberBand *rubberBand;

    /* ------- Regenerative spot fill ------- */
    bool    spotEditMode = false;       // the spot-removal brush is armed
    bool    wbPickMode = false;         // the white-balance dropper is armed
    /* Detail 1:1 preview picker: armed = the next click picks the patch to magnify.
       detailPoint is the point currently magnified (a null QPointF for none), drawn as a
       small marker whenever it is set so the user can see WHERE the preview is looking --
       without it the preview is a patch of pixels with no context. */
    bool    detailPickMode = false;
    bool    lensFocusPickMode = false;    // Lens Blur's focus picker is armed
    bool    pointColorPickMode = false;   // the Point Color eyedropper is armed
    /* The color sampler: see beginColorSample. */
    bool    colorSampleMode = false;
    bool    colorSampleOneShot = false;
    /* The grid at the pointer: for the sampler and the Point Color eyedropper. */
    bool    colorSampleLoupeOn = false;
    QPoint  colorSampleVp;
    int     colorSampleOver = 0;          // number of the point under it, 0 = none
    void    aimColorSample(QPoint vp);
    void    applyCursorNow();             // macOS, when the window is not the active one
    /* The pipette, held on the photo while a dropper is armed (dropperTimer). */
    void    holdDropper();
    bool    dropperArmed() const { return colorSampleMode || pointColorPickMode || wbPickMode; }
    bool    pointerOnPhoto(QPoint &vp, QWidget **other = nullptr) const;
    QTimer *dropperTimer = nullptr;
    bool    dropperHeld = false;
    void    aimColorSampleAtPointer();    // without waiting for the mouse to move
    int     colorSampleDrag = 0;          // number of the point in hand, 0 = none
    bool    colorSampleMoving = false;    // it has left where it was pressed
    QPointF colorSampleDragAt;
    QVector<SampleMark> sampleMarks;
    int     sampleMarkAt(QPoint vp) const;
    void    drawSampleMarks(QPainter &p);
    /* The Curves panel's point picker is armed (see beginCurvePick). It is a passive
       toggle that stays armed, so it yields the canvas to any explicit tool -- see
       curvePickOwnsMouse. */
    bool    curvePickMode = false;
    QPointF detailPoint;
    bool    detailPointOn = false;
    /* White-balance loupe: the "pick a target neutral" panel that follows the cursor
       while the dropper is armed -- a magnified 5x5 grid of the pixels under the tip
       (exactly the patch onWbSampled averages) plus their RGB readout. The pixels are
       read straight from the displayed pixmap per paint, so the panel can never show a
       stale preview and nothing large is held while armed. See drawSampleLoupe. */
    void    drawSampleLoupe(QPainter &p, QPoint vp, const QString &title,
                            const QString &tip, bool accent,
                            const double *read = nullptr);
    /* Marker for the Detail preview's sample point (see setDetailPoint). */
    void    drawDetailPointMarker(QPainter *p);
    QPoint  wbLoupeVp;                  // cursor position (viewport px)
    bool    wbLoupeOn = false;          // cursor is over the image -> draw the panel
    /* Opt/Alt held = the next click samples SKIN, not a neutral. Read from the mouse
       events themselves (they carry the authoritative modifier state and the loupe
       repaints on every move anyway), so the panel needs no keyboard focus -- which it
       does not reliably have in Develop. The CLICK always uses its own modifiers, so
       the action is right even if the title has not caught up. */
    bool    wbAltHeld = false;
    static constexpr int kWbLoupeCells = 5;   // 5x5 = the patch onWbSampled averages
    /* One-shot: suppress the click-to-toggle-zoom on the NEXT mouse release. Needed by
       tools that disarm on the press (the WB dropper), so developToolActive() is already
       false when the release arrives. Consumed at the top of mouseReleaseEvent. */
    bool    suppressClickZoom = false;
    int     spotReplaceMode = 0;        // FillSpotGeom::Kind: spot fill object heal clone
    double  spotBrushSize = 8.0;        // diameter as % of the long edge ([ ] resize)
    bool    spotSizePreviewOn = false;  // ring at the view centre (previewSpotBrushSize)
    QTimer  spotSizePreviewTimer;       // ends spotSizePreviewOn
    double  spotFeather   = 40.0;       // 0..100, composite edge softness
    QVector<double> spotStrokePts;      // in-progress stroke, flat normalized x,y
    /* Fill mode paints an AREA before committing: strokes accumulate here (each with
       the brush size it was painted at; Opt/Alt strokes erase), shown as a tint in the
       overlay. Enter commits them as ONE FillSpot; Escape clears them. */
    struct SpotPendingStroke { double size; bool erase; QVector<double> pts; };
    QVector<SpotPendingStroke> spotPending;
    bool spotPendingNotified = false;     // last spotPendingChanged sent
    void notifySpotPending();
    bool    spotStrokeErase = false;    // in-progress stroke is an erase (Opt/Alt held)
    bool    spotPainting  = false;
    bool    spotHasEnd    = false;      // the image has a repair, and its last stroke...
    QPointF spotEnd;                    // ...ends here (normalized): see spotLastEnd
    bool    spotLastEnd(QPointF &end) const;    // where a Shift-click's line starts
    QPoint  spotCursorVp;               // cursor pos for the brush-size circle
    bool    spotCursorOn  = false;
    QVector<QPointF> spotPins;          // committed spot centres (normalized)
    /* Heal / Clone spots: where the pixels come from. hasSource false for the other
       kinds, and for a heal whose source the engine has not reported yet. strokes is
       the spot's geometry, drawn as outlines at the target and the source while the
       spot is hovered or its source dragged. */
    struct SpotSourceInfo {
        bool hasSource = false;
        QPointF offset;                 // normalized source offset (dx of W, dy of H)
        QVector<SpotPendingStroke> strokes;
    };
    QVector<SpotSourceInfo> spotSources;    // parallel to spotPins
    int     spotHoverPin = -1;          // pin under the cursor (delete hint), -1 none
    int     spotHoverSource = -1;       // source pin under the cursor, -1 none
    int     spotSourceDrag = -1;        // source pin being dragged, -1 none
    QPointF spotSourceGrab;             // drag: pointer minus source pin, normalized
    int     spotPinHitTest(QPoint vp) const;            // pin under vp (-1 none)
    int     spotSourceHitTest(QPoint vp) const;         // source pin under vp (-1 none)
    QPointF spotSourcePoint(int i) const;               // source pin, normalized
    double  spotSizeMin() const;                        // min size % == 3px diameter
    /* True while a Develop tool (crop / mask / spot) owns the canvas: the default loupe
       click-to-zoom / pan / pick is suppressed so a tool click can't leak to it. */
    bool    developToolActive() const;
    /* The Curves point picker actually owns this gesture: armed, and no explicit Develop
       tool (crop / mask / spot / dropper / Detail picker) is holding the canvas. Those
       are deliberate one-thing-at-a-time modes the user just picked up; the Curves
       sampler is a toggle that may have been left on, so it must not swallow their
       clicks. */
    bool    curvePickOwnsMouse() const;
    /* The Lasso or the Marquee owns this gesture. */
    bool    selectionOwnsMouse() const;
    /* The viewport point as a fraction of the DISPLAYED pixmap (pmItem), false when it is
       off the image. This is the space MW samples developShownImage in, and it is NOT
       maskViewportToNorm's space: mask / spot coordinates are normalized in the develop
       geometry stage's INPUT (the uncropped oriented frame), while the loupe shows its
       OUTPUT -- under a crop or straighten the two disagree. Both the scopes-readout
       hover (cursorImagePos) and the Curves point picker go through here so they can
       never sample different pixels for the same cursor position. */
    bool    displayedNormAt(QPoint vp, QPointF &n) const;
    /* Space held: the loupe zoom/pan gesture temporarily overrides the active tool (the
       tool's mouse branches are skipped so the base pan/zoom path runs). See
       setSpacePanOverride. spacePanDeferred holds a state change requested mid-gesture,
       applied on the next mouse release so an in-progress stroke isn't corrupted. */
    bool    spacePanOverride = false;
    bool    spacePanDeferred = false;
    bool    spacePanDeferredVal = false;
    void    applyDeferredSpacePan();    // apply a deferred Space change at a gesture edge
    /* A press inside the crop frame pans as if Space were held: spacePanOverride is on
       from that press to its release. A real Space change meanwhile is deferred. */
    bool    cropInsidePan = false;
    void    endCropInsidePan();
    /* Space is down over the plain crop tool: a press inside the frame does not pan. */
    bool    cropPanCancelled = false;
    void    drawSpotOverlay(QPainter *p, const QRectF &br);  // pins + stroke + cursor

    /* ------- Develop mask editing ------- */
    bool    maskEditMode = false;       // a spatial mask tool is the active edit target
    bool    maskHover    = false;       // cursor is over the view (overlay shown only then)
    int     maskTool     = 0;           // 0 Linear, 1 Radial (MaskTool enum value)
    int     maskOp       = 0;           // MaskOp: 0 = Add, 1 = Subtract (tint color)
    bool    maskInverted = false;       // flip the ramp
    double  maskFeather  = 50.0;        // 0..100, ramp softness
    /* Linear: endpoints in normalized image coords. The ramp runs over the middle
       feather% of p1->p2, so p1/p2 are NOT the on-screen handles: those mark the ramp's
       real extent (maskLinearHandles) and move with Feather. */
    QPointF maskP1, maskP2;
    /* Radial: centre (normalized), semi-axes rx (of W) / ry (of H), rotation in degrees. */
    QPointF maskC = QPointF(0.5, 0.5);
    double  maskRx = 0.25, maskRy = 0.30, maskAngle = 0.0;
    /* Beam: the spine is maskP1 -> maskP2 (the end handles themselves, unlike Linear's);
       half-width as a fraction of the frame's short side, taper -100..100. See
       Develop/beammask.h. 0.12 = BeamMask::kDefaultWidth. */
    double  maskBeamWidth = 0.12, maskBeamTaper = 0.0;
    /* The Beam's tint, rasterized in mask space and rebuilt only when its key (geometry,
       feather, invert, color, frame) changes. */
    QImage  maskBeamTint;
    QString maskBeamTintKey;
    /* Brush current settings (0..100; for the cursor + the next stroke). */
    double  maskBrushSize = 20.0, maskBrushFlow = 100.0;
    bool    maskBrushAutoMask = false;
    /* Brush painting state. Preview buffers are in output-oriented space, capped resolution. main =
       committed strokes; stroke = current in-progress stroke coverage; preview = cached tint image.
       strokePts is the flat [x0,y0,...] normalized point list being painted. */
    int                maskBrushW = 0, maskBrushH = 0;
    std::vector<float> maskBrushMain, maskBrushStroke, maskBrushScratch;
    QImage             maskBrushPreview;
    bool               maskPainting = false, maskBrushErase = false;
    /* Set when a stroke is released, cleared when MW pushes (or drops) the rebuilt veil:
       the window in which scopeMaskTint is one stroke out of date. See maskBrushOwnsTint. */
    bool               maskBrushVeilStale = false;
    QVector<double>    maskStrokePts;
    QJsonArray         maskBrushStrokesJson;   // committed strokes (paramsJson on commit)
    /* Throttle shared by every LIVE (mid-gesture) mask-geometry emit -- brush strokes and
       Linear/Radial handle drags both drive a proxy develop render per emit, so both go
       through maskEmitLiveGeometry. Only one such gesture can be in flight at a time, so
       one clock + one pending flag covers both. */
    QElapsedTimer      maskStrokeLiveClock;
    bool               maskStrokeLivePending = false;   // a trailing emit is scheduled
    static constexpr int kMaskStrokeLiveMs = 100;
    /* Wheel = a wheel / two-finger resize of the Radial ellipse: there is no mouse
       button held, so it has no `live` flag of its own -- see maskEmitLiveGeometry. */
    enum class LiveEmit { Brush, Handle, Wheel, Selection, Light };  // the gesture emitting
    std::shared_ptr<const BrushStamp::Guide> maskGuide;   // auto-mask color guide (this image)
    /* Guide pixels the brush DIAMETER should span; ensureAutoGuide sizes the guide from it
       and the current brush, so a small brush gets a finer guide (see there). */
    static constexpr double kGuidePxPerDab = 96.0;
    BrushStamp::AutoMaskCtx maskStrokeAM;      // current stroke's auto-mask context
    QPointF            maskBrushLast;          // last stamped point, buffer-pixel coords
    /* Distance travelled since the last SPACED dab, carried across mouse-moves so a
       slow drag costs the same as a fast one over the same path -- see
       BrushStamp::kDabSpacing. */
    double             maskBrushDabCarry = 0.0;
    QPoint             maskBrushCursorVp;      // cursor pos for the brush-size circle
    bool               maskBrushCursorOn = false;
    /* Object Mask (SAM 2), perimeter-paint: the user traces the object BOUNDARY with a
       solid brush (many strokes; Alt erases). Reuses the maskBrush* buffers -- strokes
       accumulate into maskBrushMain (the perimeter wall), maskBrushStroke is the current
       stroke, maskBrushSize the diameter, maskBrushStrokesJson the committed list.
       maskObjPerim = wall + live stroke; ObjectMask::fillEnclosed fills the enclosed
       region into maskObjFill and sets maskObjClosed (amber open, green + fill closed).
       The strokes stay HERE until Build Mask (buildObjectMask) emits {"size","strokes"};
       MW then fills + SAM-refines the closed trace. maskObjBuilt is the stroke list as
       last built (what the submask holds), so pending = strokes != built, and Cancel
       goes back to it. maskObjBuiltPath ties it to the image: a panel rebuild re-runs
       beginMaskEdit with the built params and must not drop the waiting strokes. */
    std::vector<float> maskObjPerim, maskObjFill;   // wall + filled silhouette
    /* The maskBrush* buffers cover only maskObjRoi (mask-normalized), a padded box
       around the trace, at a fixed long edge (Develop/objecttrace.h): a small object
       gets ~1000 px instead of a few dozen of a whole-frame buffer, which is what lets
       its closure be seen. maskObjLongPx = the frame's long edge in those pixels;
       maskObjFrame = the frame size the ROI was fitted for. */
    QRectF             maskObjRoi = QRectF(0, 0, 1, 1);
    double             maskObjLongPx = 0.0;
    QSizeF             maskObjFrame;
    bool               maskObjClosed  = false;      // an enclosed region was found
    bool               maskObjDrawing = false;
    int                refineBrushMode = -1;        // setRefineBrushMode
    QJsonArray         maskObjBuilt;                // strokes as last built
    QString            maskObjBuiltPath;            // the image they belong to
    bool               maskObjNotified = false;     // last objectPendingChanged sent
    bool               maskObjNotifiedCan = false;
    bool               maskObjNotifiedAny = false;
    void    objNotifyPending();     // emit objectPendingChanged when it changed
    QString objParamsJson() const;  // {"size","strokes"} of the current strokes
    /* Segmenter. segData is the image's segmentation (MW's, shared); segSel* the
       submask's selected outlines -- the JSON it persists and the same as paths, in
       mask-normalized coords. The pointer is over at most one of two things: a SELECTED
       outline (segHoverSel, a click removes it -- checked first, so a selection made at
       another Detail level can always be taken back) or an object the current level
       offers (segHover, a click adds it). A click is a press and release within a few
       pixels; anything longer is not a click. */
    std::shared_ptr<const Segmenter::Segmentation> segData;
    int                  segLevel    = 0;
    int                  segProgress = -1;          // -1 = no search running
    QString              segMessage;
    QJsonArray           segSelJson;
    QVector<QPainterPath> segSelPaths;
    int                  segHover    = -1;
    int                  segHoverSel = -1;
    bool                 segPressed  = false;
    QPoint               segPressVp;
    void    segClear();                         // drop the hover + selection state
    void    segUpdateHover(QPoint vp);          // what is under the pointer; cursor
    void    segToggleAt(QPoint vp);             // a click: add or remove that object
    void    drawSegmenter(QPainter *p, bool drawTint);   // outlines + hover, scene coords
    void    drawSegmenterChip(QPainter *p);     // progress / message (viewport coords)
    int     maskDrag     = -1;          // active handle (per tool, see maskHitTest); -1 none
    QPointF maskMoveAnchorN;            // image-norm cursor at move start
    QPointF maskP1Anchor, maskP2Anchor; // linear endpoints at move start
    /* Beam taper knob drag: the cursor's angle about the width handle and the edge's
       angle, both at press (spine coords). The drag adds the cursor's turn to the
       edge's, so grabbing the knob off-centre does not jump the taper. */
    double  maskTaperGrabAngle = 0, maskTaperEdgeAngle = 0;
    QPointF maskCAnchor;                // radial centre at move start
    double  maskAngleAnchor = 0;        // radial angle at rotate start
    /* Radial semi-axes at resize start, in FRAME PIXELS (not normalized): a Shift-drag
       scales both by one factor about the grabbed axis, so the on-screen proportions
       (and a circle's circularity) are preserved. */
    double  maskAxPxAnchor = 0, maskAyPxAnchor = 0;
    double  maskGrabAngle   = 0;        // cursor angle (rad) at rotate start

    bool    maskHandlesEditable() const { return maskEditMode && maskHover && pmItem && pmItem->isVisible(); }
    bool    pinsHidden = false;         // H: see setToolPinsHidden
    /* A Linear / Radial / Beam gradient, a Lasso, a Marquee or a Lighting mask: the
       tools whose handles and outlines H hides. */
    bool    maskHasHandles() const
            { return maskTool == 0 || maskTool == 1 || maskIsBeam() || maskIsSelection()
                     || maskIsLight(); }
    /* Show the image desaturated? Only while an overlay is actually being shown (a tool
       is expanded or a committed mask's veil is up, and "M"/"O" has not hidden it), so
       hiding the overlay brings the color back and nothing outside Develop is affected.
       Read by paintEvent, which pushes it to pmItem. */
    bool    maskGrayscaleActive() const
            { return G::maskOverlayGrayscale && maskTintShown() && pmItem
                     && pmItem->isVisible()
                     && (maskEditMode || !scopeMaskTint.isNull()); }
    /* Shift + wheel / two-finger drag over a gradient or brush mask; clamps + syncs
       the dock. */
    void    adjustMaskFeather(double delta);
    QString maskParamsJson() const;                 // serialize the active tool's geometry
    bool    parseMaskParams(const QString &json);   // load geometry (false if invalid)
    QPointF maskNormToViewport(QPointF n) const;    // normalized image -> viewport px
    QPointF maskViewportToNorm(QPoint vp) const;    // viewport px -> normalized image
    /* The same two between whole pixels, for the layer handles: a layer lands on an exact
       photo pixel, and at high zoom rounding to the screen's would show. */
    QPointF photoNormToView(QPointF n) const;
    QPointF viewToPhotoNorm(QPointF vp) const;
    LayerTool *layerCanvas = nullptr;
    ItemPicker *itemCanvas = nullptr;
    /* A press on a handle of a selected text or shape, or inside it, begins its drag;
       true = it was on one. */
    bool grabItem(QMouseEvent *event, bool justSelected = false);
    /* A double-click on a text: the Text tool, with the caret there. */
    bool openItem(QMouseEvent *event);
    void pressInText(QPointF at);
    QSizeF     layerFrame;
    SelectionTool *selectCanvas = nullptr;
    LightTool *lightCanvas = nullptr;
    bool lightOwnsMouse() const;                    // as selectionOwnsMouse
    QString        selectPath;                      // the image its submask is on
    QPointF maskViewportToImage(QPoint vp) const;   // viewport px -> image px (pmItem)
    /* ------- Mask space vs displayed space -------
       Mask / spot coordinates are normalized in the develop geometry stage's INPUT (the
       uncropped oriented frame); the loupe shows its OUTPUT. maskNormToItem maps the
       first to pmItem (displayed pixel) coords and is the ONLY place that difference is
       resolved -- with an identity geometry it is just a scale by the pixmap size, which
       is what every overlay used to do inline. maskItemToNorm is its inverse.
       maskNormFrameSize is the mask space's own pixel size (aspect), for sizing the
       overlay buffers that are rasterized in it. */
    QTransform maskNormToItem() const;
    QTransform maskItemToNorm() const;
    QSizeF     maskNormFrameSize() const;
    /* Paint a raster built in mask space (the brush / object / content tints, and MW's
       whole-mask veil) onto the photo, through that map and clipped to it: the buffer
       spans the UNCROPPED frame, so a crop would otherwise spill it over the canvas.
       Called with the painter in scene coords (drawForeground). */
    void       maskDrawSpaceImage(QPainter *painter, const QImage &img,
                                  const QRectF &roi = QRectF(0, 0, 1, 1)) const;
    /* Length in mask-normalized units of a fraction of the mask frame's long edge (brush
       radii and the like are stored that way), and the same length in displayed px. */
    double     maskNormLongEdgeItemPx() const;
    int     maskHitTest(QPoint vp) const;           // which handle is under vp (-1 none)
    /* Linear: the 0% / 100% end handles in viewport px. `ramp` gets the ramp's true ends
       (they meet at the centre at feather 0); `grab` the drawn/clickable handles, held a
       few px off the centre so a hard step can still be grabbed. */
    void    maskLinearHandles(QPointF ramp[2], QPointF grab[2]) const;
    /* Linear end-handle drag to n: sets the ramp's extent (feather) and direction about
       the fixed centre. */
    void    maskLinearDragEnd(int handle, QPointF n);
    /* Linear: on-screen direction of p1->p2 in degrees, 0 = the default (0% at the top,
       100% at the bottom), positive = clockwise, -180..180. Measured in mask-frame px so
       it matches what the eye sees, not the anisotropic normalized coords. */
    double  maskLinearAngle() const;
    /* drawTint=false draws only the tool's handles/guides/cursor/swatches (the whole-mask composite
       tint has already been painted underneath by the mask overlay). */
    void    drawLinearMask(QPainter *p, const QRectF &br, bool drawTint = true);  // overlay for the Linear tool
    void    drawRadialMask(QPainter *p, const QRectF &br, bool drawTint = true);  // overlay for the Radial tool
    void    drawBeamMask(QPainter *p, const QRectF &br, bool drawTint = true);    // Beam overlay
    void    beamEnsureTint();
    /* Beam handles in viewport px: 0 p1 end, 1 p2 end, 2 centre, 3/4 the width handles
       either side of the centre (+ / - side), 5/6 the taper knobs at the end of a short
       stem running along the edge from width handle 3 / 4. */
    void    maskBeamHandles(QPointF h[7]) const;
    void    maskBeamDragEnd(int handle, QPointF n);     // rotate + lengthen about the centre
    void    maskBeamDragWidth(QPointF n);               // width from the spine to n
    void    maskBeamDragTaper(int handle, QPointF n);   // turn an edge about its width handle
    /* n in the spine's own frame-px coordinates: s along the spine from the centre
       (toward p2), d across it along the + normal; plus the centre half-width and half
       the spine length. False when the spine has no length. */
    bool    maskBeamSpineCoords(QPointF n, double &s, double &d, double &hw,
                                double &halfLen) const;
    void    drawBrushMask(QPainter *p, const QRectF &br, bool drawTint = true);   // overlay for the Brush tool
    void    drawObjectMask(QPainter *p, const QRectF &br, bool drawTint = true);
    /* Object Mask perimeter-paint helpers (reuse brush buffers; amber/green closure). */
    void    objEnsureBuffers();     // size buffers + re-raster committed strokes
    void    objRegrow();            // refit the ROI around committed + live strokes
    bool    objLiveFits(QPointF bp) const;   // a live dab at bp stays inside the ROI
    QPointF objNormToBuf(QPointF n) const;   // mask-normalized -> local raster px
    double  objRadiusBufPx() const;          // brush radius in local raster px
    void    objRecomputeFill();     // wall(main+stroke) -> fillEnclosed -> maskObjClosed
    void    objRebuildPreview();    // amber/green wall + fill tint image
    void    objUndoStroke();        // remove + re-raster the last perimeter stroke
    /* Brush painting helpers (preview buffers in output-oriented space). */
    void    brushBuildBuffers(const QString &paramsJson);   // parse strokes + (re)build buffers
    void    brushEnsureBuffers();                           // rebuild if the pixmap size changed
    void    brushRebuildPreview(QRect region = QRect());    // composite main+stroke -> tint (region or all)
    QRect   brushSegRect(QPointF a, QPointF b) const;       // buffer-px bbox of a dab/segment
    void    scaleBrushSize(double factor);                  // two-finger / wheel: relative resize
    void    setBrushSize(double size);                      // quantise + clamp + sync dock
    double  maskBrushSizeMin() const;                       // min size % == 3px diameter
    /* The brush size step (a % of the long edge). The canvas gestures, the dock slider
       (div 10) and the sidecar all quantise to it, so they can never disagree. */
    static constexpr double kBrushSizeStep = 0.1;
    void    brushUndoStroke();                              // remove + re-raster stroke
    QJsonObject brushStrokeJson() const;                    // the stroke under the cursor
    /* The Brush submask's paramsJson: committed strokes, plus the in-progress one when
       withLiveStroke (used mid-swipe so the masked adjustment re-renders live). */
    QString brushParamsJson(bool withLiveStroke) const;
    void    maskEmitLiveGeometry(LiveEmit kind);            // throttled mid-gesture emit
    void    brushEmitLiveGeometry();               // == maskEmitLiveGeometry(Brush)
    void    toggleAutoMask();                               // "A": toggle auto-mask
    void    brushStampTo(QPointF bufPt);                    // stamp segment last..bufPt into stroke
    double  brushRadiusBufPx() const;                       // current brush radius in buffer px
    QPointF brushNormToBuf(QPointF n) const;                // normalized -> preview-buffer px
    bool    maskIsBrush() const { return maskTool == 2; }
    /* ------- Content-range mask tools (Color Range = 3, Luminance Range = 4) ------- */
    bool    maskIsRange() const { return maskTool == 3 || maskTool == 4; }
    /* AI masks (Select Subject = 5, Select Sky = 6): share the range tools' tint buffer + draw path,
       but the coverage comes from the SubjectMask/SkyMask map instead of the display-referred
       RangeRef. maskIsContent() = any tint-drawing content mask (range or AI). */
    bool    maskIsSubject()    const { return maskTool == 5; }
    bool    maskIsSky()        const { return maskTool == 6; }
    bool    maskIsBackground() const { return maskTool == 7; }   // = inverted Subject saliency
    bool    maskIsDepth()      const { return maskTool == 8; }   // depth-band over the MiDaS field
    bool    maskIsObject()     const { return maskTool == 9; }   // SAM 2 freehand-lasso object mask
    bool    maskIsSegmenter()  const { return maskTool == 11; }  // SAM 2: click objects
    bool    maskIsBeam()       const { return maskTool == 12; }  // two-sided tapered gradient
    /* Lasso, Marquee: selectCanvas has their gestures. */
    bool    maskIsSelection()  const { return maskTool == 15 || maskTool == 16; }
    /* Lighting: a content tint, and a sun on the photo that lightCanvas has. */
    bool    maskIsLight()      const { return maskTool == int(MaskTool::Lighting); }
    bool    maskIsContent() const {
        return maskIsRange() || maskIsSubject() || maskIsSky() || maskIsBackground() || maskIsDepth()
               || maskIsLight();
    }
    /* True only when the active mask tool actually consumes a canvas mouse gesture and
       shows its own cursor: Linear/Radial handles, Brush, Color Range eyedropper, Object
       perimeter-paint. The AI masks (Subject/Sky/Background/Depth) and the Luminance
       Range tool have no canvas interaction, so a click there must behave like the normal
       loupe (zoom / pan) rather than being swallowed by developToolActive(). */
    bool    maskToolUsesMouse() const {
        if (!maskEditMode) return false;
        switch (maskTool) {
        case 0: case 1:   // Linear / Radial drag handles
        case 12:          // Beam drag handles
        case 2:           // Brush paint
        case 3:           // Color Range eyedropper
        case 9:           // Object perimeter-paint
        case 11:          // Segmenter: hover + click the objects
        case 15: case 16: // Lasso / Marquee: drawn, moved, resized
        case 17:          // Lighting: the sun
            return true;
        default:          // 4 Luminance Range, 5-8 AI masks: no canvas interaction
            return false;
        }
    }
    void    rebuildContentPreview();                // dispatch to the subject / sky / depth / range builder
    QString maskRangeParams;                       // lo/hi/hue/samples JSON, active tool
    QImage  maskRangePreview;                       // coverage tint (output-oriented), like the brush
    QString renderingHint;                          // non-empty => chip shown
    QString proofBadge;                             // non-empty => soft proof badge shown
    QRect   proofBadgeRect;                         // where it was last drawn (viewport)
    QString compareTitle;                           // greycard A1 compare table
    QList<CompareRow> compareRows;                  // empty => table hidden
    QImage  scopeMaskTint;                          // whole-mask composite coverage tint (output-oriented), all tools
    QImage  scopeMaskOutline;                       // focus submask boundary, same space as the tint
    qreal   scopeMaskOutlineOpacity = 0.0;          // 0 = not drawn; driven by outlineFade
    QVariantAnimation *outlineFade = nullptr;       // hold, then fade the outline out
    void    drawRefineAnts(QPainter *painter);
    QPainterPath refineAnts;                        // setRefineAnts; empty = none
    QTimer *refineAntsTimer = nullptr;              // marches them
    int     refineAntsStep = 0;
    QImage  sharpenMaskImage;                       // sharpening gate, grayscale (displayed space)
    QImage  clipOverlayImage;                       // clipping / peaking, displayed space
    /* The mask overlay tint starts HIDDEN and is shown only by an explicit toggle (the
       tint button, "M"/"O", the scope menu) -- by request, 2026-10-07: the automatic
       re-show on scope selection got in the way. When to auto-show is to be decided. */
    bool    maskTintHidden = true;
    bool    maskTintPeek   = false;         // a submask row is hovered (maskTintShown)
    /* The active scope has a committed mask to tint, whether or not its veil is built
       (see maskTintAvailable). */
    bool    scopeHasMask = false;
    /* The geometry the displayed render carries (see setDevelopGeometry), with the
       input->output pixel transform and output size cached: the warp case builds a
       homography, and the overlays ask for it on every paint. */
    Geometry   developGeom;
    QSize      developGeomSrc;              // oriented full frame (geometry stage input)
    QTransform developGeomFwd;              // input px -> output px
    QSizeF     developGeomOut;              // output px size
    /* On-canvas op indicator (set by setMaskLegend, drawn in drawMaskLegend). */
    QString maskLegendSubmask;                      // submask being defined ("" = none)
    int     maskLegendOp = -1;                      // -1 none, 0 Add, 1 Sub, 2 Intersect
    bool    maskLegendHint = false;                 // show the Opt/Shift+Opt reminder
    QString maskLegendAction;                       // clickable line ("" = none)
    QRect   maskLegendActionRect;                   // where it was last drawn (viewport)
    bool    maskLegendActionHover = false;
    void    drawMaskLegend(QPainter *painter);
    void    drawRenderingHint(QPainter &painter, const QString &text);   // chip (viewport)
    void    drawProofBadge(QPainter &painter);
    void    drawCompareTable(QPainter &painter);
    QString renderingChipText() const;              // MW hint, else the placeholder label
    void    placeholderChipCheck(LoupeShown::Kind before);   // repaint if Placeholder came/went
    void    drawRangeMask(QPainter *p, const QRectF &br, bool drawTint = true);   // paint the tint + color swatches
    void    buildRangePreview();                    // rebuild the tint from the shared RangeRef + params
    void    buildSubjectPreview();                  // rebuild the tint from the shared SubjectRef
    void    buildSkyPreview();                      // rebuild the tint from the shared SkyRef
    void    buildDepthPreview();                    // rebuild the tint from the shared DepthRef (band)
    void    buildLightPreview();                    // ... from the shared NormalRef and the light
    void    rangeSwatchRects(QVector<QRectF> &out) const;   // on-image color swatches
    void    rangeSampleAt(QPoint vp, bool add);     // eyedropper: sample into samples
    QPoint  rangeLoupeVp;                           // Color Range sampler cursor pos
    bool    rangeLoupeOn = false;                   // cursor over image -> draw the loupe
    QColor  maskTintColor() const;          // selected tool: Add = amber, Subtract = blue
    /* Radial: the four axis-end handles in image-pixel coords (0:+x 1:-x 2:+y 3:-y). */
    void    maskRadialAxisHandles(const QRectF &br, QPointF h[4]) const;
    /* Radial: the rotate handle (viewport px), a stub beyond the +x axis handle. */
    QPointF maskRadialRotateHandleVp(const QRectF &br) const;
    /* Radial: is the viewport point inside the CORE of the ellipse (the solid part
       within the half-coverage ring), as opposed to the feathered falloff outside it? */
    bool    maskRadialCoreContains(QPoint vp) const;
    /* Radial: wheel / two-finger resize -- scales BOTH semi-axes by `factor`, keeping
       the aspect and the centre (the Shift + handle-drag gesture, without the handle). */
    void    adjustRadialSize(double factor);

    /* ------- Develop crop editing (Transform panel) -------
       The crop tool NEVER changes the view transform (no zoom, no auto-pan). cropN (normalized
       image coords) is the source of truth; cropFrameVp (the on-screen frame) is derived from it.
       Handles resize the frame over a static canvas (cropN := f(frame)). Repositioning the crop is
       done by PANNING the canvas under the fixed frame (frame stays put, cropN := f(frame) as the
       image moves). When the user zooms / the window resizes, the image transform changes and the
       frame tracks the same content (frame := f^-1(cropN)). */
    bool    cropEditMode   = false;
    QRectF  cropN          = QRectF(0.0, 0.0, 1.0, 1.0);   // crop in normalized image coords
    double  cropAspect     = 0.0;        // w/h; 0 = as shot; < 0 = Custom (resolved on use)
    bool    cropAspectLocked = false;
    bool    cropAspectFlipped = false;   // portrait: honour 1/aspect instead of aspect
    /* Flip memory: cropFlipPrevN is the crop as it was before the last flip; restoring it
       on a flip-back keeps the size stable across landscape<->portrait alternation
       (recomputing would shrink it via clamping). cropFlipResultN is what that flip
       produced, so an intervening manual crop edit is detected and the stash discarded.
       Both invalid = no stash. */
    QRectF  cropFlipPrevN;
    QRectF  cropFlipResultN;
    /* Seat memory (see cropReseatIfCanvasChanged): the crop beginCropEdit started from,
       the aspect it was given, what seating produced, and the canvas w/h it was fitted
       against. cropSeatResultN invalid = nothing to re-seat. */
    QRectF  cropSeatFromN;
    QRectF  cropSeatResultN;
    double  cropSeatAspect = 0.0;
    qreal   cropSeatCanvasAspect = 0.0;
    /* What kind of frame the loupe shows, which decides its geometry (cropShownGeometry):
       a develop render carries developGeom; a cached develop preview the stored geometry;
       a Develop decode or the embedded JPEG none; a Browse picture cropBrowseGeom. */
    enum class ShownFrame { None, Render, DevPreview, Decode, BrowseDecode, Embedded };
    ShownFrame shownFrame = ShownFrame::None;
    QString  cropCanvasPath;                 // the image the session is cropping
    Geometry cropCanvasGeom;                 // the crop-free canvas the overlay needs
    Geometry cropStoredGeom;                 // what a cached develop preview depicts
    Geometry cropBrowseGeom;                 // what a Browse picture depicts
    bool     cropCanvasPending = false;      // session open, canvas not on screen yet
    bool     cropConfirmed = false;          // seated on the right canvas at least once
    bool     cropPendingRefit = false;       // aspect / flip chosen while pending
    int     cropDrag       = -1;         // -1 none/pan; 0..7 handles (see cropHitTest)
    QRectF  cropFrameVp;                 // the frame in viewport px (derived from cropN, or dragged)

    /* Warp (4-point perspective) sub-mode: Alt-dragging a crop corner breaks the rectangle into a
       free quadrilateral whose 4 corners drag independently. cropQuadN holds the corners in
       normalized image coords (source of truth), cropQuadVp the derived on-screen positions; both
       ordered TL,TR,BR,BL. The Rectify button warps the quad back to a rectangle (pixel warp is the
       deferred engine step). */
    bool    cropWarp       = false;
    bool    cropAltHeld    = false;      // Alt/Opt down: warp tool (red "transform" rubber band)
    bool    cropCmdHeld    = false;      // Cmd (Ctrl on Win/Linux) down: level tool
    bool    cropShiftHeld  = false;      // Shift down: draw a new frame inside this one
    QPointF cropQuadN[4];
    QPointF cropQuadVp[4];
    static constexpr int kCropDrawNew = 9;   // cropDrag value while rubber-banding a brand-new crop
    QPoint  cropDrawAnchorVp;            // drag-start corner while drawing a new crop
    bool    cropDrawStarted = false;     // the new-crop drag passed its threshold (a click is not a crop)
    QCursor cropCursor;                 // arrow + corner-bracket crop glyph (built in the ctor)
    QCursor levelCursor;               // arrow + spirit-level (vial + bubble) glyph, for the Level tool
    QCursor dropperCursor;             // pipette, hotspot at tip (white balance)
    /* Level (straighten) tool: draw a line along something that should be horizontal/vertical; the
       line's tilt (reduced to the nearest H/V) is the leveling angle emitted on release. */
    bool    cropLevelMode = false;      // "draw a level line" is armed (one-shot)
    bool    cropLevelDragging = false;
    QPoint  cropLevelP1, cropLevelP2;

    /* Kaleido overlay (see beginKaleido). kaleidoDrag: -1 none, 0 centre, 1 spoke. */
    bool    kaleidoMode = false;
    QPointF kaleidoC {0.5, 0.5};
    double  kaleidoAngleDeg = 0.0;
    int     kaleidoSegs = 0;
    double  kaleidoDisk = 0.0;          // Hyperbolic: the rim, x half the short side
    int     kaleidoDrag = -1;
    QPointF kaleidoGrabOffsetVp;        // press point minus the centre, so it does not jump
    /* What the overlay is editing: 0 the kaleidoscope (displayed space, seams), 1 the
       blur (mask space; which handles show follows its type). */
    int     kaleidoKind = 0;
    bool    kaleidoShowCentre = true;
    bool    kaleidoShowSpoke = true;
    double  blurBandHalf = 0.0, blurBandRamp = 0.0;   // Tilt-shift band, long-edge fractions
    QPointF effNormToVp(QPointF n) const;               // the overlay's space -> viewport
    bool    effVpToNorm(QPointF vp, QPointF &n) const;  // ... and back (clamped)
    QPointF effDirVp(double angleDeg) const;            // a unit screen direction
    double  effAngleAt(QPointF vp) const;               // the angle from the centre to vp
    void    emitEffectEdited(bool finished);
    bool    lastNeedsUnfolded = false;  // for syncUnfoldedFrameNeed's edge detect
    QPointF kaleidoCentreVp() const;
    QPointF kaleidoSpokeVp() const;     // the angle handle, a fixed screen distance out
    int     kaleidoHitTest(QPoint vp) const;
    void    kaleidoDrawOverlay(QPainter *p);
    void    syncUnfoldedFrameNeed();    // emit unfoldedFrameNeedChanged on an edge

    void    cropSetPanSceneRect();                  // pad the scene so the image pans under the frame
    void    cropRestorePanRoom();                   // re-pad after a pixmap swap
    QRectF  cropImageOnScreenRect() const;          // image bounds in viewport px, clipped to view
    QRectF  cropVpRectToN(const QRectF &vp) const;  // a viewport rect -> normalized image rect
    QRectF  cropNToVpRect(const QRectF &n) const;   // normalized image rect -> viewport rect
    QPointF cropVpToN(QPointF vp) const;            // a viewport point -> normalized image point
    QPointF cropNToVp(QPointF n) const;             // a normalized image point -> viewport point
    void    cropEnterWarp();                        // seed the quad from the current rectangle
    QRectF  cropFrameBBoxVp() const;                // bbox of the frame/quad in viewport px
    QSize   cropPixelSize() const;                  // crop size in FULL-RES output pixels
    void    cropDrawSizeLabel(QPainter *painter, const QRectF &frameVp);
    void    cropSyncFrameFromN();                   // recompute frame/quad from cropN/cropQuadN
    void    cropEmitChanged();                      // clamp cropN to [0,1] and emit cropChanged
    int     cropHitTest(QPoint vp) const;           // handle under vp (-1 none, 8 = inside)
    bool    cropOwnsCanvas() const;                 // plain crop: no warp, no other tool
    bool    cropPansAt(QPoint vp, Qt::KeyboardModifiers m) const;   // a press there pans
    void    cropUpdateHoverCursor(QPoint vp);       // crop / pan / level / resize cursor at vp
    void    cropResizeFromHandle(QPoint vp);        // move handle cropDrag to vp (aspect-aware)
    /* The aspect the drag honours: 0 when unlocked, else cropAspect, except a locked
       "As shot" (cropAspect == 0) resolves to the image's native w/h so the frame
       keeps the original proportions. */
    qreal   cropLockedAspect() const;
    /* The aspect a RESHAPE honours: the chosen ratio whether or not the padlock is on
       (picking "16 x 9" must reshape the crop; the lock only governs dragging), flip-aware.
       0 for "As shot" unless locked, where it resolves to the image's native w/h. */
    qreal   cropTargetAspect() const;
    qreal   cropFrameAspect() const;                // cropN's own w/h in image pixels
    /* The canvas cropN is normalized in: the geometry output WITHOUT the crop. Not
       pmItem until the crop session's first render lands -- see the definition. */
    QSizeF  cropCanvasSize() const;
    /* "Custom" (cropAspect < 0) means the frame's current ratio: pin cropAspect to it,
       flip-aware, so the lock and the flip honour what is on screen. */
    void    cropResolveCustomAspect();
    void    cropClampN();                           // clamp cropN's edges into [0,1]
    void    cropRefitToAspect();                    // reshape cropN to cropTargetAspect()
    void    cropFitLargestToAspect();               // largest cropN fit at that aspect
    /* beginCropEdit's placement of the frame: the stored crop (or the largest fit for an
       uncropped image), reshaped to a locked ratio. Records the seat memory. */
    void    cropSeat(QRectF initialCrop);
    void    cropReseatIfCanvasChanged();            // redo cropSeat on the real canvas
    Geometry cropShownGeometry() const;             // the geometry of the frame on screen
    bool    cropCanvasMatches() const;              // loupe shows the session's canvas
    void    cropUpdateCanvasReady();                // latch cropCanvasPending
    void    cropPaintResult(const QRectF &n, const Geometry &committed);
    void    cropDrawNewFrom(QPoint vp);             // rubber-band a new crop, anchor -> vp
    void    cropDrawOverlay(QPainter *p, const QRectF &br);
    bool    cropActive() const {
        return cropEditMode && !cropCanvasPending && pmItem && pmItem->isVisible();
    }
};

#endif // IMAGEVIEW_H

