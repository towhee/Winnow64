#ifndef EDITSTACK_H
#define EDITSTACK_H

#include <QString>
#include <QByteArray>
#include <QVector>
#include <QRectF>
#include <QRegularExpression>
#include <QSet>
#include <QJsonObject>
#include <QJsonArray>
#include <QJsonDocument>
#include "Develop/editparams.h"
#include "Develop/developschema.h"

/*
    Per-image Develop edit state, persisted in the image's XMP sidecar (winnow:Develop).

    An EditStack is an ordered list of EditScopes; each scope carries a mask (reserved -- mask
    editing and the compositor land in a later increment, so today the mask is always empty =
    global) and an EditParams (the slider values). This is the on-disk shape the docs call the
    "EditStack / Scope & masking model": it stores scope = mask + settings so the format does not
    change when masks arrive.

    INCREMENT 1: the dock edits a single (global) scope; the renderer reads effectiveParams()
    which today returns the first enabled scope's params. The multi-scope compositor (opacity /
    mask blending over N scopes) is deferred (roadmap item 2), but the format already supports it.

    Serialization is JSON, then base64 for the sidecar attribute (raw JSON quotes are awkward in
    an XML attribute value). It is VERSIONED and FORWARD-TOLERANT: unknown keys are ignored and
    missing keys fall back to identity, so older builds tolerate newer sidecars and vice versa.
    This header is intentionally free of any dependency on the render hot path (develop.cpp does
    NOT include it), so pulling in Qt's JSON types here costs nothing there.
*/

/*
    Masking model (UI increment -- compositor + canvas overlay deferred). A mask's
    effect area is the combination of an ordered list of MaskComponents. Each component is created
    with a tool (gradient/brush/range/AI-select), contributes (Add) or removes (Subtract) area,
    and may be inverted/feathered. The whole scope combines its Add components by MaskCombine
    (Union = any, Intersect = overlap); Subtract components are removed from that result. Tool
    geometry (gradient line, brush strokes, sampled colors) lives in paramsJson, kept opaque here
    so the sidecar format does not change as tools gain parameters. tool/op/combine are stored as
    int for trivial, forward-tolerant JSON.
*/
enum class MaskTool {
    LinearGradient, RadialGradient, Brush,
    ColorRange, LuminanceRange, Subject, Sky, Background, Depth,
    Object,                             // APPEND ONLY (tool is serialized as int; keep order stable)
    /* Refine Brush: a painted REGION in which the mask folded so far is re-matted against
       the photo's own colors (Develop/maskrefine.h). Brush strokes on the canvas; its
       mode is the op (Add = add, Subtract/Intersect = remove) unless paramsJson says
       "mode":"edge" (Fix Edge). */
    RefineBrush,
    /* Segmenter: SAM 2 cuts the photo into its objects; the user clicks the ones wanted
       and the submask is their union (Utilities/segmenter.h). paramsJson holds the
       selected outlines, so the render needs no model. */
    Segmenter,
    /* Beam Gradient: a band along a spine, feathered on both sides, optionally tapered
       (Develop/beammask.h). paramsJson {x1,y1,x2,y2,width,taper}. */
    Beam,
    /* Embedded: a matte the camera stored in the file -- an iPhone ProRAW semantic mask
       (person, skin, hair, sky, ...; Develop/embeddedmask.h). paramsJson {"name": urn}. */
    Embedded,
    /* Model: a mask from a named model and part -- BiRefNet's subject, EoMT's sky /
       water / foliage / ..., SAM 3's people parts (Develop/modelmask.h; ported from
       greycard). paramsJson {"model": id, "part": id}. Built by MW::ensureModelMask;
       renders blank (and says so) without the model. */
    Model,
    /* Lasso and Marquee: areas drawn round by hand, as a selection is (Develop/
       selectionmask.h). paramsJson {"outlines":[{"pts":[..],"cut":bool}]}, and the Radial
       gradient's {cx,cy,rx,ry,angle}. A recipe holding one is stamped schema 4. */
    Lasso, Marquee,
    /* Lighting: the surfaces an imaginary light would reach (Develop/lightmask.h).
       paramsJson {az,el,spread,ambient}. A recipe holding one is stamped schema 7. */
    Lighting
};
/* The last MaskTool. A loaded mask whose tool is past it is dropped as "unknown tool"
   (sanitize). MOVE THIS when appending a tool: it was left at RefineBrush when Segmenter
   was added, so every Segmenter mask was dropped on load -- and a preview top-up then
   wrote the stripped stack back to the sidecar. */
constexpr MaskTool kLastMaskTool = MaskTool::Lighting;

/* Does this tool work out its area from each photo's own content, with nothing drawn or
   sampled on one of them? A mask made only of these goes to every selected photo
   (DevelopProperties::isPortableScope). Model masks could too, but do not (2026-12-29:
   some take ten seconds a photo). */
inline bool maskToolFitsAnyPhoto(int tool)
{
    return tool == int(MaskTool::Subject) || tool == int(MaskTool::Background)
           || tool == int(MaskTool::Sky) || tool == int(MaskTool::Lighting);
}

/*
    REFINE EDGE (mask level, 2026-12-22; EditScope::maskRefine / maskRefineStrokes,
    Develop/edgematte.h) -- THE OFF SWITCH. Set false to withdraw it again: the Mask
    attributes band hides its rows, the canvas cannot paint its region, and the render
    ignores whatever a sidecar stored, so a hidden control never changes a pixel. The
    stored values are kept (still read, written and copied) and come back when this is
    true again. Here, not in Develop/maskrefine.h, so the panel code that tests it does
    not pull in OpenCV.

    Its first two mattes were color math and made masks worse against hand-made mattes. The
    matting model that replaced them is measured, on photos it was not chosen on, in
    notes/Documentation.md, "Refine Edge".
*/
inline constexpr bool kRefineEdgeEnabled = true;
enum class MaskOp      { Add, Subtract, Intersect };   // APPEND ONLY (serialized as int)
enum class MaskCombine { Union, Intersect };

struct MaskComponent {
    int     tool     = int(MaskTool::LinearGradient);
    int     op       = int(MaskOp::Add);
    bool    enabled  = true;
    bool    inverted = false;
    float   feather  = 50.0f;
    /* Grow (+) or shrink (-) this submask's boundary, in FULL-RESOLUTION pixels. Feather
       softens an edge; edge MOVES it, which is the only way to choke or spread a cutout
       (see Develop/maskedge.h). Applied to this submask's own coverage before it is
       folded into the mask; EditScope::maskEdge does the same to the folded result. */
    float   edge     = 0.0f;
    QString paramsJson;                 // opaque per-tool geometry/sample blob (forward-tolerant)
};

/*
    WHAT A LAYER IS (EditScope::kind; "Layers in Develop" in notes/Documentation.md).

      Adjust  adjustments applied to everything below it: Base (index 0, "Global" in the
              code and the sidecar) and every mask. All there was before 2026-12-23.
      Pixel   its own pixels laid over everything below: a pasted Photoshop selection, a
              file, paint, a baked picture, text or a shape. EditScope::pixels says which,
              where, and what has been brushed on it.

    APPEND ONLY (serialized as int). A kind this build does not know is dropped on load.
*/
enum class LayerKind { Adjust, Pixel };
constexpr LayerKind kLastLayerKind = LayerKind::Pixel;      // MOVE when one is added

/*
    A pixel layer's content. The pixels themselves are NOT here: asset names them by the
    SHA-1 of their file bytes in the photo's companion .wlayers file
    (Develop/Layers/layerassets.h), so a History step, a version or a duplicated layer
    costs a few bytes and shares the one copy.

    WHERE IT SITS is stored as the masks are: normalized in the ORIENTED frame, before
    the crop. size is the layer's width as a fraction of the photo's LONG edge, so the
    layer keeps its place and extent when the same photo renders at another resolution
    (the proxy, an embedded preview, another raw engine's crop).
*/
struct PixelContent {
    QString asset;              // the pixels (LayerAssets id); empty = paint or a drawing
    int     w = 0, h = 0;       // the asset's own pixel dimensions
    double  cx = 0.5, cy = 0.5; // centre, normalized in the oriented frame
    double  size = 0.25;        // drawn width / the photo's long edge
    double  rotation = 0.0;     // degrees, clockwise on screen, -180..180
    /* What has been brushed on it, in order (Develop/Layers/layerstrokes.h has the
       format), in the LAYER's own normalized coordinates, so it moves, scales and turns
       with the layer. strokeAsset names the older strokes, packed in the .wlayers file
       once the JSON gets long; strokes come after those. Empty = none. */
    QString strokes;
    QString strokeAsset;
    bool hasStrokes() const { return !strokes.isEmpty() || !strokeAsset.isEmpty(); }
    /* A PAINT LAYER has no pixels of its own, only strokes: w x h is the size of the photo
       it was made on, and paintBox what has been painted, in the strokes' coordinates.
       That follows from the strokes, but some of those may be in the file, and Move and
       the panel need the box at once. */
    QRectF paintBox;
    bool isPaint() const { return asset.isEmpty() && drawing.isEmpty() && hasStrokes(); }
    /* TEXT OR SHAPES, any number of them (Develop/Layers/layerdrawing.h has the format),
       drawn afresh for each render. Like a paint layer it has no pixels, and w x h is the
       size of the photo it was made on, so what is brushed on it stays put when the words
       change. */
    QString drawing;
    bool isDrawing() const { return asset.isEmpty() && !drawing.isEmpty(); }
    /* What it has in the file that it cannot do without; empty = nothing. */
    QString storedAs() const { return asset.isEmpty() ? strokeAsset : asset; }
    QString source;             // where the pixels came from, as the user typed it
    /* Copied from this photo (Copy to New Layer). The pixels are as the photo has them just
       BEFORE the output step fits its colors into the output's gamut, and take that step
       with it (OutputTransform::Space::Layer), so the copy looks the same in every output
       space. A pasted picture has been through one of its own. */
    bool    fromPhoto = false;
    /* A BAKED PICTURE (Bake Layers): the whole photo as it stood under this layer. A key
       of everything it was made from (DevelopProperties::bakeKey), so the panel can say
       when that has changed since; empty = not one. It can be made again, so a History
       step does not keep its pixels (EditStack::assetIds). */
    QString bakedFrom;
    /* A baked picture without the camera profile's LookTable (Space::LayerBeforeLook): it
       takes that in the output, with whatever is edited over it, as the photo would. Only
       one that has no pasted or copied pixels in it, which must not take it. */
    bool    beforeLook = false;
    bool isBaked() const { return !bakedFrom.isEmpty(); }
    /* A picture that was pasted, opened or copied: the kind the fringe sliders work on. A
       bake has Base's corrections in it, and text, shapes and paint have no fringes. */
    bool isPicture() const { return !asset.isEmpty() && !isBaked(); }
    /* CLEAN EDGE, on a picture (Develop/Layers/layeredge.h): how much of the background it
       was cut out of is taken out of its edge, 0..1, 0 = none. How far in that reaches is
       found from the picture. edgeClean is for the whole edge; edgeStrokes (JSON as
       `strokes`, LayerStrokes::Do::Clean) have amounts of their own, each in place of
       what is under it. Before the other strokes, so what is erased or painted has the
       edge it was given. */
    float   edgeClean = 0.0f;
    QString edgeStrokes;
    bool cleansEdge() const {
        return (edgeClean > 0.0f || !edgeStrokes.isEmpty()) && isPicture();
    }

    bool operator==(const PixelContent &o) const {
        return asset == o.asset && w == o.w && h == o.h && cx == o.cx && cy == o.cy &&
               size == o.size && rotation == o.rotation &&
               strokes == o.strokes && strokeAsset == o.strokeAsset &&
               paintBox == o.paintBox && drawing == o.drawing &&
               source == o.source && fromPhoto == o.fromPhoto &&
               bakedFrom == o.bakedFrom && beforeLook == o.beforeLook &&
               edgeClean == o.edgeClean && edgeStrokes == o.edgeStrokes;
    }
    bool operator!=(const PixelContent &o) const { return !(*this == o); }
};

struct EditScope {
    QString    name    = "Global";      // index 0 = Global; masks are named for their tool
    int        kind    = int(LayerKind::Adjust);
    PixelContent pixels;                // kind == Pixel only
    QString    mask;                    // empty = global; reserved (legacy single-mask slot)
    /* Mask OPACITY, 0..1 (the Mask band's "Opacity", under Halo): scales the folded
       coverage, so the scope's adjustment lands at that strength everywhere its mask
       reaches. A scope with no mask (whole image) has no coverage to scale and ignores
       it. Always written (it predates the control, as a reserved key). */
    float      opacity = 1.0f;
    /* Invert the WHOLE mask (the Mask band's "Invert", under Opacity): the folded
       coverage after Edge, Halo and Feather becomes 1 - coverage, before Opacity scales
       it. Distinct from MaskComponent::inverted, which flips one submask before it is
       folded. Ignored by a scope with no mask. Sidecar key "invert", written only when
       true. */
    bool       inverted = false;
    bool       enabled = true;
    int        combine = int(MaskCombine::Union);   // how this scope's masks combine
    QVector<MaskComponent> components;       // empty (Global scope) = whole image
    /* Grow (+) or shrink (-) the COMBINED mask -- every submask folded together -- in
       full-resolution pixels, so an assembled mask can be choked or spread without
       walking each submask. Composes with MaskComponent::edge. Meaningless with no
       components, and the panel hides its row there. */
    float      maskEdge = 0.0f;
    /* Feather the COMBINED mask, 0..100, 0 = off: a Gaussian blur of the folded coverage
       with sigma a fraction of the image's short side (MaskFeather::blurInPlace), so an
       assembled mask can be softened as a whole. Runs after Edge and Halo, so it is the
       softness the user sees. Composes with each MaskComponent::feather. Sidecar key
       "maskFeather" on the scope, written only when non-zero. */
    float      maskFeather = 0.0f;
    /* Halo suppression on the COMBINED mask, 0..100, 0 = off. Where the mask boundary
       does not land on the subject's real edge, the masked adjustment spills onto a rim
       of background; this refines the alpha against the image so it follows that edge.
       Needs a real edge to find, so it is meaningless on a purely gradient mask and the
       panel disables its row there. See Develop/maskhalo.h. */
    float      maskHalo = 0.0f;
    /* REFINE EDGE on the COMBINED mask (Develop/edgematte.h; the Mask attributes
       band's "Refine Edge" row): the half-width, in FULL-RESOLUTION pixels (0..250, 0 =
       off), of a band around the folded mask's boundary that is re-matted against the
       photo's colors, so the edge lands on hair, fur and foliage. Runs on the folded
       mask BEFORE Edge, Halo and Feather. Sidecar key "maskRefine", written only when
       non-zero. Ignored while kRefineEdgeEnabled is false. */
    float      maskRefine = 0.0f;
    /* The brush strokes that widen (paint) or narrow (Opt = erase) that band, in the
       Brush tool's paramsJson format ({"size", "strokes":[...]}) so BrushStamp
       rasterizes them as it does any brush. Empty = the radius alone. Painted on the
       canvas while "Paint refine area" is ticked. Sidecar key "maskRefineStrokes",
       written only when non-empty. */
    QString    maskRefineStrokes;
    /* MULTI-IMAGE LINK. Scopes on different images that are "the same AI mask" share
       this id, so an edit made to one while several images are selected finds its
       counterpart on each of the others (DevelopProperties::queuePropagation). Set only
       on a scope built purely from Subject/Sky/Background submasks -- a selection the
       model redraws from each image's own pixels -- the first time it is edited with
       more than one image selected. Empty = this image only. Sidecar key "link". */
    QString    link;
    /* RETIRED KEY: sidecars written during the halo evaluation carry "maskHaloMode", the
       algorithm selector. Only one algorithm survived, so it is no longer read or
       written -- but the NAME must never be reused for anything else. */
    EditParams params;

    /* Preview (show/ignore) flags for the panel's per-section eye toggles. NON-DESTRUCTIVE: false
       bypasses that group at render (its fields fold to identity in effectiveScopeParams) while the
       stored values in `params` are kept, so re-showing restores them. showScope bypasses the whole
       scope's params (Basic+Color+Effects together) and is distinct from `enabled` -- `enabled`
       drives the compositor's scope on/off, showScope is the editing-side preview and leaves the
       compositor semantics untouched. All default true so older sidecars are unaffected. */
    bool showScope      = true;
    bool showBasic      = true;
    bool showCurves     = true;
    bool showColor      = true;
    bool showCalibrate  = true;
    bool showColorGrade = true;
    bool showPointColor = true;
    bool showMixer      = true;     // the Color panel's Mix mode (Color Mixer)
    bool showDetail     = true;
    bool showEffects    = true;
    bool showLens       = true;     // Global only: the Lens section
    /* Per-effect eyes on the Effects dropdown row, inside showEffects (both must be on);
       effectiveScopeParams folds each. */
    bool showVignette   = true;
    bool showGrain      = true;
    bool showKaleido    = true;
    bool showBlur       = true;
    bool showOrton      = true;
    /* GLOBAL scope only: "Show masked areas only" (the scope bar's menu). The picture is
       cut out to the mask scopes -- only the pixels their masks cover show (folded with
       any kaleidoscope), everything else is transparent -- in the loupe and in every
       export, like the eyes. Applied after the geometry and the folds
       (developCompositeStack). */
    bool maskedOnly     = false;

    bool isPixelLayer() const { return kind == int(LayerKind::Pixel); }
};

/* The params the renderer should apply for one scope: a COPY of the stored params with any
   previewed-off group folded back to identity. Never mutates the stored scope. */
inline EditParams effectiveScopeParams(const EditScope &l) {
    EditParams p = l.params;
    if (!l.showScope) {
        EditParams::resetGroup(p, EditParams::Group::Basic);
        EditParams::resetGroup(p, EditParams::Group::Curves);
        EditParams::resetGroup(p, EditParams::Group::Color);
        EditParams::resetGroup(p, EditParams::Group::Calibrate);
        EditParams::resetGroup(p, EditParams::Group::ColorGrade);
        EditParams::resetGroup(p, EditParams::Group::PointColor);
        EditParams::resetGroup(p, EditParams::Group::Mixer);
        EditParams::resetGroup(p, EditParams::Group::Detail);
        EditParams::resetGroup(p, EditParams::Group::Effects);
        EditParams::resetGroup(p, EditParams::Group::Lens);
        EditParams::resetRendering(p);                      // Profile + Tone mapping
        if (l.params.removeCA >= 0) p.removeCA = 0;         // see the showLens fold
        if (l.params.lensProfile >= 0) p.lensProfile = 0;
        return p;
    }
    if (!l.showBasic)      EditParams::resetGroup(p, EditParams::Group::Basic);
    if (!l.showCurves)     EditParams::resetGroup(p, EditParams::Group::Curves);
    if (!l.showColor)      EditParams::resetGroup(p, EditParams::Group::Color);
    if (!l.showCalibrate)  EditParams::resetGroup(p, EditParams::Group::Calibrate);
    if (!l.showColorGrade) EditParams::resetGroup(p, EditParams::Group::ColorGrade);
    if (!l.showPointColor) EditParams::resetGroup(p, EditParams::Group::PointColor);
    if (!l.showMixer)      EditParams::resetGroup(p, EditParams::Group::Mixer);
    if (!l.showDetail)     EditParams::resetGroup(p, EditParams::Group::Detail);
    if (!l.showEffects)    EditParams::resetGroup(p, EditParams::Group::Effects);
    const EditParams def;
    if (!l.showVignette) {
        p.vignetteExposure = def.vignetteExposure;
        p.vignetteFeather  = def.vignetteFeather;
    }
    if (!l.showGrain) {
        p.grainAmount    = def.grainAmount;
        p.grainSize      = def.grainSize;
        p.grainRoughness = def.grainRoughness;
    }
    if (!l.showKaleido) p.kaleidoSegments = def.kaleidoSegments;   // off, settings kept
    if (!l.showBlur)    p.blurAmount = def.blurAmount;             // likewise
    if (!l.showOrton)   p.ortonOpacity = def.ortonOpacity;
    if (!l.showLens) {
        EditParams::resetGroup(p, EditParams::Group::Lens);
        /* An explicit removeCA / lensProfile previews as OFF; the reset's unset would
           still follow the auto preference on a raw. An unset recipe stays unset:
           forcing 0 there would make an untouched scope non-identity (and composited). */
        if (l.params.removeCA >= 0) p.removeCA = 0;
        if (l.params.lensProfile >= 0) p.lensProfile = 0;
    }
    return p;
}

/*
    Geometry (Transform tool): crop + straighten + 4-point perspective warp. PER-IMAGE (not per
    scope) and applied LAST in the render -- after the develop ops + EXIF orientation -- so it is
    non-destructive and the develop edits stay calibrated to the full frame. Pipeline order on the
    output image is: straighten (rotate) -> warp (perspective) -> crop. Identity defaults => no-op.

    Coordinate spaces (all normalized 0..1): quad corners are in the developed/oriented image (the
    input to the geometry stage), order TL,TR,BR,BL; crop is in the POST-warp output image. Plain
    doubles so JSON round-trips trivially.
*/
struct Geometry {
    double cropX = 0.0, cropY = 0.0, cropW = 1.0, cropH = 1.0;   // crop rect, post-warp output space
    /* The w/h ratio the crop was made at (16 x 9 -> 1.777..., portrait 9 x 16 -> 0.5625),
       0 when the crop is free. The rect above only approximates it: it is normalized,
       and in a canvas that may be the loupe's proxy, so its rounding to whole pixels is
       what decides the shape. With a ratio, the render sizes the crop from the ratio
       (CropTransform::cropPixelRect) and the export derives the short edge from it
       (ImageExporter::OutputSize), so 16 x 9 at 3840 is always 3840 x 2160. */
    double cropAspect = 0.0;
    double straighten = 0.0;                                     // degrees (deferred UI)
    bool   hasWarp = false;                                      // 4-point perspective active
    double quad[8] = {0,0, 1,0, 1,1, 0,1};                       // TL,TR,BR,BL, oriented-image space
    bool   fillCanvas = false;                                   // content-aware fill (deferred)
    bool   show = true;                                          // Transform Preview: false bypasses
                                                                 // the geometry stage at render, but
                                                                 // keeps the stored crop/warp so the
                                                                 // overlay still draws (default true)
    /* RENDER-TIME ONLY, never stored or serialized: whether the frame this geometry
       travels with has its kaleidoscopes (per-scope Effects, folded after the geometry)
       on. MW sets it on the render job and sameDevelopGeometry compares it, so a fold
       switching on or off counts as the frame changing shape, exactly as a crop does. */
    bool   renderFolds = false;
    /* RENDER-TIME ONLY, like renderFolds: the kaleidoscope FOLD WINDOW (normalized in the
       geometry stage's output, as the crop is). Identity except while the crop tool shows
       the uncropped canvas: then it is the crop the image had when the session (or the
       image, or the last level / rectify / reset) began, so the pattern is folded as it was
       under that crop and carried on past it (CropTransform::Kaleido::winX). */
    double foldX = 0.0, foldY = 0.0, foldW = 1.0, foldH = 1.0, foldAspect = 0.0;

    bool cropIsIdentity() const {
        return cropX == 0.0 && cropY == 0.0 && cropW == 1.0 && cropH == 1.0;
    }
    bool isIdentity() const {
        return cropIsIdentity() && straighten == 0.0 && !hasWarp;
    }
};

/*
    Regenerative fill (spot removal). PER-IMAGE like Geometry: an ordered history of
    spot heals. Each spot is a brush region synthesized by MI-GAN and composited BEFORE
    the geometry stage, so spots stay glued to the photo content when it is later cropped
    or straightened. Surfaced in the dock as a single pinned "Fill" pseudo-scope (always
    last); it carries no adjustment params.

    Parametric + non-destructive: only the brush geometry is stored (points in oriented-
    image normalized coords -- the geometry stage's input space -- plus size/feather, all
    opaque in paramsJson, forward-tolerant like MaskComponent). Heals are re-synthesized
    deterministically at render (MI-GAN is deterministic) and cached in memory. Spots
    apply in order so each heals over the accumulation of prior ones. `enabled` toggles a
    history entry off without deleting it.
*/
struct FillSpot {
    bool    enabled = true;
    QString paramsJson;   // stroke blob: points, size, feather
};

struct EditStack {
    /* Schema version this build reads and writes: the shared develop schema
       (Develop/developschema.h). A stack stamped lower is migrated in fromJson; one
       stamped higher was written by a newer Winnow and is reported on load (fromBase64).
       The per-scope EditParams::version is NOT this: it is frozen at 1 (see there). */
    static constexpr int kVersion = DevelopSchema::kVersion;

    int                 version = DevelopSchema::current();
    /* Runtime only, never persisted: the schema version this stack was migrated FROM
       when it was read, 0 when it was read as current. Drives the Develop panel's
       "Settings updated" note. A stack written back is current, so this does not
       survive a save + reload. */
    int                 migratedFrom = 0;
    QVector<EditScope>  scopes;
    Geometry            geometry;       // crop/straighten/warp, applied last
    QVector<FillSpot>   spots;          // per-image spot heals (applied before geometry)

    /* The params the renderer should apply. Today: the first enabled scope's params (one scope
       in Increment 1). When the compositor lands this becomes a true multi-scope composite. */
    EditParams effectiveParams() const {
        for (const EditScope &l : scopes)
            if (l.enabled) return effectiveScopeParams(l);
        return EditParams();
    }

    /* True when the image has no edits, so there is nothing to save. NOT the same as "nothing
       would change a pixel": edits that are hidden (EditScope::enabled off) are still edits. */
    bool isIdentity() const {
        if (!geometry.isIdentity() || !geometry.show) return false;
        for (const FillSpot &s : spots)
            if (s.enabled) return false;
        /* A layer that is not an adjustment is an edit whatever its sliders say -- and
           switched off, too, or an image whose only edit is a hidden layer would be
           written back as unedited and the layer lost. */
        if (hasContentLayers()) return false;
        /* So are the adjustments on Base and on a mask, shown or hidden: an eye that is
           off keeps them, so they must still be saved. */
        for (const EditScope &l : scopes)
            if (!l.params.isIdentity() || !l.components.isEmpty() ||
                !l.showScope || !l.showBasic || !l.showCurves || !l.showColor ||
                !l.showCalibrate || !l.showColorGrade || !l.showPointColor ||
                !l.showMixer || !l.showDetail || !l.showEffects || !l.showLens ||
                !l.showVignette || !l.showGrain || !l.showKaleido ||
                !l.showBlur || !l.showOrton || l.maskedOnly)
                return false;
        return true;
    }

    /* Does any layer carry content of its own (LayerKind other than Adjust)? */
    bool hasContentLayers() const {
        for (const EditScope &l : scopes)
            if (l.kind != int(LayerKind::Adjust)) return true;
        return false;
    }

    /* The oldest schema version whose build reads this recipe whole, by what is IN it
       (DevelopSchema::stampFor); 1 when it holds nothing newer than the first. */
    int formatNeeded() const {
        int v = hasContentLayers() ? 3 : 1;
        /* Newest first: the first match is the answer. */
        for (const EditScope &l : scopes)
            for (const MaskComponent &m : l.components)
                if (m.tool == int(MaskTool::Lighting)) return 7;
        for (const EditScope &l : scopes)
            if (l.isPixelLayer() && !l.pixels.drawing.isEmpty()) return 6;
        for (const EditScope &l : scopes)
            if (l.isPixelLayer() && l.pixels.hasStrokes()) return 5;
        for (const EditScope &l : scopes)
            for (const MaskComponent &m : l.components)
                if (m.tool == int(MaskTool::Lasso) || m.tool == int(MaskTool::Marquee))
                    return 4;
        return v;
    }

    /* Every LayerAssets id this recipe draws from. What must stay in the .wlayers file.
       baked false leaves out the baked pictures, which can be made again: a History step
       asks for the rest only. What was brushed on one is the user's work, and stays. */
    QSet<QString> assetIds(bool baked = true) const {
        QSet<QString> ids;
        for (const EditScope &l : scopes) {
            if (!l.pixels.asset.isEmpty() && (baked || !l.pixels.isBaked()))
                ids.insert(l.pixels.asset);
            if (!l.pixels.strokeAsset.isEmpty()) ids.insert(l.pixels.strokeAsset);
        }
        return ids;
    }

    /* The scope the dock edits (Increment 1: scope 0), created from identity if the stack is
       empty. */
    EditScope &activeScope() {
        if (scopes.isEmpty()) scopes.append(EditScope());
        return scopes.first();
    }

    /* ---- Serialization ------------------------------------------------------------------- */

    static QJsonObject paramsToJson(const EditParams &p) {
        QJsonObject o;
        o["temp"]            = p.temp;      // Kelvin; 0 = as shot
        o["tint"]            = p.tint;
        o["wbPreset"]        = p.wbPreset;
        o["exposure"]        = p.exposure;
        o["contrast"]        = p.contrast;
        o["highlights"]      = p.highlights;
        o["shadows"]         = p.shadows;
        o["whites"]          = p.whites;
        o["blacks"]          = p.blacks;
        o["toneShadowCenter"]    = p.toneShadowCenter;
        o["toneCrossover"]       = p.toneCrossover;
        o["toneHighlightCenter"] = p.toneHighlightCenter;
        /* Tone curve: ONE key holding ToneCurve's compact encoding, empty (and so
           harmless) when every channel is the diagonal. Adding it here is what also
           gives the per-scope render cache correct invalidation, since
           MW::developCompositeStack keys that cache on this object's serialization. */
        o["curves"]              = ToneCurve::encode(p.curveN, p.curveX, p.curveY);
        o["texture"]         = p.texture;
        o["clarity"]         = p.clarity;
        o["dehaze"]          = p.dehaze;
        o["red"]             = p.red;
        o["green"]           = p.green;
        o["blue"]            = p.blue;
        o["hue"]             = p.hue;
        o["saturation"]      = p.saturation;
        o["vibrance"]        = p.vibrance;
        o["luminance"]       = p.luminance;
        /* Point Color: one key holding PointColor's encoding, written ONLY when there are
           points, so a sidecar (and every recipe key hashed from it) written before the
           panel existed is byte-identical to the one written now. pointColorVisualize
           is view state and is deliberately absent. */
        if (p.pointColorN > 0)
            o["pointColors"] = PointColor::encode(p.pointColorN, p.pointColor);
        o["calRedHue"]       = p.calRedHue;
        o["calRedSat"]       = p.calRedSat;
        o["calGreenHue"]     = p.calGreenHue;
        o["calGreenSat"]     = p.calGreenSat;
        o["calBlueHue"]      = p.calBlueHue;
        o["calBlueSat"]      = p.calBlueSat;
        /* Written only when set, so sidecars (and the recipe keys hashed from them)
           written before Shadows Tint existed are unchanged. */
        if (p.calShadowTint != 0.0f) o["calShadowTint"] = p.calShadowTint;
        /* Color Mixer: each of the 24 written only when set, for the same reason. */
        for (int k = 0; k < ColorMixer::kKinds; ++k)
            for (int b = 0; b < ColorMixer::kBands; ++b)
                if (p.*EditParams::mixerMember(k, b) != 0.0f)
                    o[ColorMixer::key(k, b)] = p.*EditParams::mixerMember(k, b);
        /* Consumed by OutputTransform, not Develop -- but it must be HERE, because this
           function is both the sidecar format AND the per-scope render-cache key
           (MW::developCompositeStack). A field the pipeline reads but this omits renders
           stale from cache and never persists. */
        o["viewTransform"]   = p.viewTransform;
        /* Omitted when empty -- the default -- so an untouched raw writes exactly the
           sidecar it always did and its devPreview key does not move. */
        if (!p.cameraProfile.isEmpty()) o["cameraProfile"] = p.cameraProfile;
        o["gradeShadowHue"]  = p.gradeShadowHue;
        o["gradeShadowSat"]  = p.gradeShadowSat;
        o["gradeShadowLum"]  = p.gradeShadowLum;
        o["gradeMidHue"]     = p.gradeMidHue;
        o["gradeMidSat"]     = p.gradeMidSat;
        o["gradeMidLum"]     = p.gradeMidLum;
        o["gradeHighHue"]    = p.gradeHighHue;
        o["gradeHighSat"]    = p.gradeHighSat;
        o["gradeHighLum"]    = p.gradeHighLum;
        o["gradeGlobalHue"]  = p.gradeGlobalHue;
        o["gradeGlobalSat"]  = p.gradeGlobalSat;
        o["gradeGlobalLum"]  = p.gradeGlobalLum;
        o["gradeBlending"]   = p.gradeBlending;
        o["gradeBalance"]    = p.gradeBalance;
        /* Written only when SET (>= 0): unset (-1) follows the remembered amounts, and
           this object is also the devPreview key, so emitting it would re-key untouched
           images. See EditParams::denoiseLuma. */
        if (p.denoiseLuma >= 0.0f)   o["denoiseLuma"]   = p.denoiseLuma;
        if (p.denoiseChroma >= 0.0f) o["denoiseChroma"] = p.denoiseChroma;
        /* Written only when SET. -1 means "follow the Auto run preference", i.e. nothing
           was decided -- and this object is also the devPreview key and the per-scope
           render cache's invalidation key, so emitting it unconditionally would change
           the hash of every recipe ever saved to record an absence. */
        if (p.denoiseRaw >= 0) o["denoiseRaw"] = p.denoiseRaw;
        /* The raw renderer: written only when SET, for the same reason. The version only
           means something under Apple, and 0 ("newest") is its default. */
        if (p.rawEngine >= 0) o["rawEngine"] = p.rawEngine;
        if (p.rawEngine == 1 && p.appleRawVersion > 0)
            o["appleRawVersion"] = p.appleRawVersion;
        /* Only a real pin (an unlisted body's edited image): Follow and Legacy are
           absent, so every recipe that existed before pins keeps its JSON and hash. */
        if (p.hasBaselinePin()) o["baselineExposure"] = p.baselinePin;
        /* Lens corrections: also written only when SET, for the same reason. */
        if (p.removeCA >= 0)          o["removeCA"]       = p.removeCA;
        if (p.defringePurple > 0.0f)  o["defringePurple"] = p.defringePurple;
        if (p.defringeGreen  > 0.0f)  o["defringeGreen"]  = p.defringeGreen;
        if (p.lensProfile >= 0)       o["lensProfile"]    = p.lensProfile;
        if (p.lensDistortion != 1.0f) o["lensDistortion"] = p.lensDistortion;
        if (p.lensVignetting != 1.0f) o["lensVignetting"] = p.lensVignetting;
        if (!p.lensProfileId.isEmpty()) o["lensProfileId"] = p.lensProfileId;
        if (p.lensManualDistortion != 0.0f) o["lensManualDistortion"] = p.lensManualDistortion;
        if (p.lensManualVignetting != 0.0f) o["lensManualVignetting"] = p.lensManualVignetting;
        if (p.lensManualMidpoint != 0.5f)   o["lensManualMidpoint"]   = p.lensManualMidpoint;
        /* Lens Blur: only when on, so existing recipes keep their JSON (and hash). */
        if (p.lensBlurAmount != 0.0f) {
            o["lensBlurAmount"] = p.lensBlurAmount;
            o["lensBlurFocus"]  = p.lensBlurFocus;
            o["lensBlurRange"]  = p.lensBlurRange;
            o["lensBlurShape"]  = p.lensBlurShape;
            o["lensBlurBoost"]  = p.lensBlurBoost;
        }
        if (p.lensBlurRefine != 0.0f) o["lensBlurRefine"] = p.lensBlurRefine;
        o["localDenoiseLuma"]= p.localDenoiseLuma;
        o["localDenoiseChroma"]= p.localDenoiseChroma;
        o["sharpenAmount"]   = p.sharpenAmount;
        o["sharpenRadius"]   = p.sharpenRadius;
        o["sharpenDetail"]   = p.sharpenDetail;
        o["sharpenMasking"]  = p.sharpenMasking;
        o["vignetteExposure"]= p.vignetteExposure;
        o["vignetteFeather"] = p.vignetteFeather;
        o["grainAmount"]     = p.grainAmount;
        o["grainSize"]       = p.grainSize;
        o["grainRoughness"]  = p.grainRoughness;
        /* Only when on, so an existing recipe's JSON (and its hash) does not change. */
        if (p.hasKaleido()) {
            o["kaleidoSegments"] = p.kaleidoSegments;
            o["kaleidoX"]        = p.kaleidoX;
            o["kaleidoY"]        = p.kaleidoY;
            o["kaleidoAngle"]    = p.kaleidoAngle;
            o["kaleidoSource"]   = p.kaleidoSource;
            if (p.kaleidoZoom != 1.0f) o["kaleidoZoom"] = p.kaleidoZoom;
            if (p.kaleidoOpacity != 1.0f) o["kaleidoOpacity"] = p.kaleidoOpacity;
            if (p.kaleidoType != 0) {
                o["kaleidoType"]   = p.kaleidoType;
                o["kaleidoVertex"] = p.kaleidoVertex;
                if (p.kaleidoRadius != 1.0f) o["kaleidoRadius"] = p.kaleidoRadius;
                if (p.kaleidoInvert != 0) o["kaleidoInvert"] = p.kaleidoInvert;
                if (p.kaleidoWrap != 0) o["kaleidoWrap"] = p.kaleidoWrap;
                if (p.kaleidoNest != 0.25f) o["kaleidoNest"] = p.kaleidoNest;
                if (p.kaleidoGroup != 16) o["kaleidoGroup"] = p.kaleidoGroup;
                if (p.kaleidoTile != 0.25f) o["kaleidoTile"] = p.kaleidoTile;
                if (p.kaleidoFlute != 0.04f) o["kaleidoFlute"] = p.kaleidoFlute;
                if (p.kaleidoBend != 0.5f) o["kaleidoBend"] = p.kaleidoBend;
                if (p.kaleidoShade != 0.3f) o["kaleidoShade"] = p.kaleidoShade;
            }
        }
        /* Blur: only when on, so existing recipes keep their JSON (and hash). */
        if (p.blurAmount != 0.0f) {
            o["blurType"]    = p.blurType;
            o["blurAmount"]  = p.blurAmount;
            o["blurAngle"]   = p.blurAngle;
            o["blurX"]       = p.blurX;
            o["blurY"]       = p.blurY;
            o["blurSize"]    = p.blurSize;
            o["blurFeather"] = p.blurFeather;
        }
        /* Orton: likewise only when on. */
        if (p.ortonOpacity != 0.0f) {
            o["ortonOpacity"]    = p.ortonOpacity;
            o["ortonSize"]       = p.ortonSize;
            o["ortonBrightness"] = p.ortonBrightness;
        }
        o["version"]         = p.version;
        return o;
    }

    /* Forward-tolerant: any field absent from o keeps its identity default. */
    static EditParams paramsFromJson(const QJsonObject &o) {
        EditParams p;
        p.temp            = static_cast<float>(o.value("temp").toDouble(p.temp));
        p.tint            = static_cast<float>(o.value("tint").toDouble(p.tint));
        p.wbPreset        = o.value("wbPreset").toInt(p.wbPreset);
        p.exposure        = static_cast<float>(o.value("exposure").toDouble(p.exposure));
        p.contrast        = static_cast<float>(o.value("contrast").toDouble(p.contrast));
        p.highlights      = static_cast<float>(o.value("highlights").toDouble(p.highlights));
        p.shadows         = static_cast<float>(o.value("shadows").toDouble(p.shadows));
        p.whites          = static_cast<float>(o.value("whites").toDouble(p.whites));
        p.blacks          = static_cast<float>(o.value("blacks").toDouble(p.blacks));
        p.toneShadowCenter    = static_cast<float>(o.value("toneShadowCenter").toDouble(p.toneShadowCenter));
        p.toneCrossover       = static_cast<float>(o.value("toneCrossover").toDouble(p.toneCrossover));
        p.toneHighlightCenter = static_cast<float>(o.value("toneHighlightCenter").toDouble(p.toneHighlightCenter));
        if (o.contains("curves"))
            ToneCurve::decode(o.value("curves").toString(), p.curveN, p.curveX, p.curveY);
        p.texture         = static_cast<float>(o.value("texture").toDouble(p.texture));
        p.clarity         = static_cast<float>(o.value("clarity").toDouble(p.clarity));
        p.dehaze          = static_cast<float>(o.value("dehaze").toDouble(p.dehaze));
        p.red             = static_cast<float>(o.value("red").toDouble(p.red));
        p.green           = static_cast<float>(o.value("green").toDouble(p.green));
        p.blue            = static_cast<float>(o.value("blue").toDouble(p.blue));
        p.hue             = static_cast<float>(o.value("hue").toDouble(p.hue));
        p.saturation      = static_cast<float>(o.value("saturation").toDouble(p.saturation));
        p.vibrance        = static_cast<float>(o.value("vibrance").toDouble(p.vibrance));
        p.luminance       = static_cast<float>(o.value("luminance").toDouble(p.luminance));
        if (o.contains("pointColors"))
            PointColor::decode(o.value("pointColors").toString(), p.pointColorN,
                               p.pointColor);
        p.calRedHue       = static_cast<float>(o.value("calRedHue").toDouble(p.calRedHue));
        p.calRedSat       = static_cast<float>(o.value("calRedSat").toDouble(p.calRedSat));
        p.calGreenHue     = static_cast<float>(o.value("calGreenHue").toDouble(p.calGreenHue));
        p.calGreenSat     = static_cast<float>(o.value("calGreenSat").toDouble(p.calGreenSat));
        p.calBlueHue      = static_cast<float>(o.value("calBlueHue").toDouble(p.calBlueHue));
        p.calBlueSat      = static_cast<float>(o.value("calBlueSat").toDouble(p.calBlueSat));
        p.calShadowTint   = static_cast<float>(o.value("calShadowTint").toDouble(p.calShadowTint));
        for (int k = 0; k < ColorMixer::kKinds; ++k)
            for (int b = 0; b < ColorMixer::kBands; ++b) {
                float &f = p.*EditParams::mixerMember(k, b);
                f = static_cast<float>(o.value(ColorMixer::key(k, b)).toDouble(f));
            }
        p.viewTransform   = o.value("viewTransform").toInt(p.viewTransform);
        p.cameraProfile   = o.value("cameraProfile").toString(p.cameraProfile);
        p.gradeShadowHue  = static_cast<float>(o.value("gradeShadowHue").toDouble(p.gradeShadowHue));
        p.gradeShadowSat  = static_cast<float>(o.value("gradeShadowSat").toDouble(p.gradeShadowSat));
        p.gradeShadowLum  = static_cast<float>(o.value("gradeShadowLum").toDouble(p.gradeShadowLum));
        p.gradeMidHue     = static_cast<float>(o.value("gradeMidHue").toDouble(p.gradeMidHue));
        p.gradeMidSat     = static_cast<float>(o.value("gradeMidSat").toDouble(p.gradeMidSat));
        p.gradeMidLum     = static_cast<float>(o.value("gradeMidLum").toDouble(p.gradeMidLum));
        p.gradeHighHue    = static_cast<float>(o.value("gradeHighHue").toDouble(p.gradeHighHue));
        p.gradeHighSat    = static_cast<float>(o.value("gradeHighSat").toDouble(p.gradeHighSat));
        p.gradeHighLum    = static_cast<float>(o.value("gradeHighLum").toDouble(p.gradeHighLum));
        p.gradeGlobalHue  = static_cast<float>(o.value("gradeGlobalHue").toDouble(p.gradeGlobalHue));
        p.gradeGlobalSat  = static_cast<float>(o.value("gradeGlobalSat").toDouble(p.gradeGlobalSat));
        p.gradeGlobalLum  = static_cast<float>(o.value("gradeGlobalLum").toDouble(p.gradeGlobalLum));
        p.gradeBlending   = static_cast<float>(o.value("gradeBlending").toDouble(p.gradeBlending));
        p.gradeBalance    = static_cast<float>(o.value("gradeBalance").toDouble(p.gradeBalance));
        p.denoiseLuma     = static_cast<float>(o.value("denoiseLuma").toDouble(p.denoiseLuma));
        p.denoiseChroma   = static_cast<float>(o.value("denoiseChroma").toDouble(p.denoiseChroma));
        p.denoiseRaw      = o.value("denoiseRaw").toInt(p.denoiseRaw);   // absent = unset
        p.rawEngine       = o.value("rawEngine").toInt(p.rawEngine);     // absent = unset
        p.appleRawVersion = o.value("appleRawVersion").toInt(p.appleRawVersion);
        /* Absent stays Follow here: fromJson, which knows this is a SAVED recipe, is
           what turns an absent pin into Legacy. */
        if (o.contains("baselineExposure"))
            p.baselinePin = static_cast<float>(o.value("baselineExposure").toDouble());
        p.removeCA        = o.value("removeCA").toInt(p.removeCA);       // absent = unset
        p.defringePurple  = static_cast<float>(o.value("defringePurple").toDouble(p.defringePurple));
        p.defringeGreen   = static_cast<float>(o.value("defringeGreen").toDouble(p.defringeGreen));
        p.lensProfile     = o.value("lensProfile").toInt(p.lensProfile); // absent = unset
        p.lensDistortion  = static_cast<float>(o.value("lensDistortion").toDouble(p.lensDistortion));
        p.lensVignetting  = static_cast<float>(o.value("lensVignetting").toDouble(p.lensVignetting));
        p.lensProfileId   = o.value("lensProfileId").toString(p.lensProfileId);
        p.lensManualDistortion = static_cast<float>(
            o.value("lensManualDistortion").toDouble(p.lensManualDistortion));
        p.lensManualVignetting = static_cast<float>(
            o.value("lensManualVignetting").toDouble(p.lensManualVignetting));
        p.lensManualMidpoint   = static_cast<float>(
            o.value("lensManualMidpoint").toDouble(p.lensManualMidpoint));
        p.lensBlurAmount = static_cast<float>(o.value("lensBlurAmount").toDouble(p.lensBlurAmount));
        p.lensBlurFocus  = static_cast<float>(o.value("lensBlurFocus").toDouble(p.lensBlurFocus));
        p.lensBlurRange  = static_cast<float>(o.value("lensBlurRange").toDouble(p.lensBlurRange));
        p.lensBlurShape  = o.value("lensBlurShape").toInt(p.lensBlurShape);
        p.lensBlurBoost  = static_cast<float>(o.value("lensBlurBoost").toDouble(p.lensBlurBoost));
        p.lensBlurRefine = static_cast<float>(o.value("lensBlurRefine").toDouble(p.lensBlurRefine));
        p.localDenoiseLuma= static_cast<float>(o.value("localDenoiseLuma").toDouble(p.localDenoiseLuma));
        p.localDenoiseChroma= static_cast<float>(o.value("localDenoiseChroma").toDouble(p.localDenoiseChroma));
        p.sharpenAmount   = static_cast<float>(o.value("sharpenAmount").toDouble(p.sharpenAmount));
        p.sharpenRadius   = static_cast<float>(o.value("sharpenRadius").toDouble(p.sharpenRadius));
        p.sharpenDetail   = static_cast<float>(o.value("sharpenDetail").toDouble(p.sharpenDetail));
        p.sharpenMasking  = static_cast<float>(o.value("sharpenMasking").toDouble(p.sharpenMasking));
        p.vignetteExposure= static_cast<float>(o.value("vignetteExposure").toDouble(p.vignetteExposure));
        p.vignetteFeather = static_cast<float>(o.value("vignetteFeather").toDouble(p.vignetteFeather));
        p.grainAmount     = static_cast<float>(o.value("grainAmount").toDouble(p.grainAmount));
        p.grainSize       = static_cast<float>(o.value("grainSize").toDouble(p.grainSize));
        p.grainRoughness  = static_cast<float>(o.value("grainRoughness").toDouble(p.grainRoughness));
        p.kaleidoSegments = o.value("kaleidoSegments").toInt(p.kaleidoSegments);
        p.kaleidoX        = static_cast<float>(o.value("kaleidoX").toDouble(p.kaleidoX));
        p.kaleidoY        = static_cast<float>(o.value("kaleidoY").toDouble(p.kaleidoY));
        p.kaleidoAngle    = static_cast<float>(o.value("kaleidoAngle").toDouble(p.kaleidoAngle));
        p.kaleidoSource   = static_cast<float>(o.value("kaleidoSource").toDouble(p.kaleidoSource));
        p.kaleidoZoom     = static_cast<float>(o.value("kaleidoZoom").toDouble(p.kaleidoZoom));
        p.kaleidoOpacity  = static_cast<float>(o.value("kaleidoOpacity").toDouble(p.kaleidoOpacity));
        p.kaleidoType     = o.value("kaleidoType").toInt(p.kaleidoType);
        p.kaleidoVertex   = o.value("kaleidoVertex").toInt(p.kaleidoVertex);
        p.kaleidoRadius   = static_cast<float>(o.value("kaleidoRadius").toDouble(p.kaleidoRadius));
        p.kaleidoInvert   = o.value("kaleidoInvert").toInt(p.kaleidoInvert);
        p.kaleidoWrap     = o.value("kaleidoWrap").toInt(p.kaleidoWrap);
        p.kaleidoNest     = static_cast<float>(o.value("kaleidoNest").toDouble(p.kaleidoNest));
        p.kaleidoGroup    = o.value("kaleidoGroup").toInt(p.kaleidoGroup);
        p.kaleidoTile     = static_cast<float>(o.value("kaleidoTile").toDouble(p.kaleidoTile));
        p.kaleidoFlute    = static_cast<float>(o.value("kaleidoFlute").toDouble(p.kaleidoFlute));
        p.kaleidoBend     = static_cast<float>(o.value("kaleidoBend").toDouble(p.kaleidoBend));
        p.kaleidoShade    = static_cast<float>(o.value("kaleidoShade").toDouble(p.kaleidoShade));
        p.blurType        = o.value("blurType").toInt(p.blurType);
        p.blurAmount      = static_cast<float>(o.value("blurAmount").toDouble(p.blurAmount));
        p.blurAngle       = static_cast<float>(o.value("blurAngle").toDouble(p.blurAngle));
        p.blurX           = static_cast<float>(o.value("blurX").toDouble(p.blurX));
        p.blurY           = static_cast<float>(o.value("blurY").toDouble(p.blurY));
        p.blurSize        = static_cast<float>(o.value("blurSize").toDouble(p.blurSize));
        p.blurFeather     = static_cast<float>(o.value("blurFeather").toDouble(p.blurFeather));
        p.ortonOpacity    = static_cast<float>(o.value("ortonOpacity").toDouble(p.ortonOpacity));
        p.ortonSize       = static_cast<float>(o.value("ortonSize").toDouble(p.ortonSize));
        p.ortonBrightness = static_cast<float>(o.value("ortonBrightness").toDouble(p.ortonBrightness));
        p.version         = o.value("version").toInt(p.version);
        return p;
    }

    QJsonObject toJson() const {
        QJsonArray arr;
        for (const EditScope &l : scopes) {
            QJsonObject lo;
            lo["name"]    = l.name;
            /* Only when not an adjustment, so every recipe without a pixel layer keeps
               the JSON (and so the preview keys hashed from it) it always had. */
            if (l.kind != int(LayerKind::Adjust)) lo["kind"] = l.kind;
            if (l.isPixelLayer()) lo["pixels"] = pixelsToJson(l.pixels);
            lo["mask"]    = l.mask;
            lo["opacity"] = l.opacity;
            if (l.inverted) lo["invert"] = true;
            lo["enabled"] = l.enabled;
            lo["combine"] = l.combine;
            lo["maskEdge"] = l.maskEdge;
            if (l.maskFeather != 0.0f) lo["maskFeather"] = l.maskFeather;
            lo["maskHalo"] = l.maskHalo;
            if (l.maskRefine != 0.0f) lo["maskRefine"] = l.maskRefine;
            if (!l.maskRefineStrokes.isEmpty()) lo["maskRefineStrokes"] = l.maskRefineStrokes;
            if (!l.link.isEmpty()) lo["link"] = l.link;
            /* Preview flags: only emit the non-default (false = previewed off) ones, so a normal
               untouched scope serializes exactly as before (forward/backward tolerant). */
            if (!l.showScope)      lo["showLayer"]      = false;
            if (!l.showBasic)      lo["showBasic"]      = false;
            if (!l.showCurves)     lo["showCurves"]     = false;
            if (!l.showColor)      lo["showColor"]      = false;
            if (!l.showCalibrate)  lo["showCalibrate"]  = false;
            if (!l.showColorGrade) lo["showColorGrade"] = false;
            if (!l.showPointColor) lo["showPointColor"] = false;
            if (!l.showMixer)      lo["showMixer"]      = false;
            if (!l.showDetail)     lo["showDetail"]     = false;
            if (!l.showEffects)    lo["showEffects"]    = false;
            if (!l.showLens)       lo["showLens"]       = false;
            if (!l.showVignette)   lo["showVignette"]   = false;
            if (!l.showGrain)      lo["showGrain"]      = false;
            if (!l.showKaleido)    lo["showKaleido"]    = false;
            if (!l.showBlur)       lo["showBlur"]       = false;
            if (!l.showOrton)      lo["showOrton"]      = false;
            if (l.maskedOnly)      lo["hideImage"]      = true;  // old key name
            QJsonArray marr;
            for (const MaskComponent &m : l.components) {
                QJsonObject mo;
                mo["tool"]     = m.tool;
                mo["op"]       = m.op;
                mo["enabled"]  = m.enabled;
                mo["inverted"] = m.inverted;
                mo["feather"]  = m.feather;
                mo["edge"]     = m.edge;
                if (!m.paramsJson.isEmpty()) mo["params"] = m.paramsJson;
                marr.append(mo);
            }
            lo["masks"]   = marr;
            lo["params"]  = paramsToJson(l.params);
            arr.append(lo);
        }
        QJsonObject o;
        /* Always the CURRENT schema: whatever version the stack was read as, fromJson
           has already migrated it, so it is current-shaped. The stamp is the oldest
           version that can read it whole (DevelopSchema::stampFor). */
        o["version"] = DevelopSchema::stampFor(formatNeeded());
        o["scopes"]  = arr;      // wire key kept: sidecars written before the rename
        if (!geometry.isIdentity() || !geometry.show) o["geometry"] = geometryToJson(geometry);
        if (!spots.isEmpty()) {
            QJsonArray sarr;
            for (const FillSpot &s : spots) {
                QJsonObject so;
                so["enabled"] = s.enabled;
                if (!s.paramsJson.isEmpty()) so["params"] = s.paramsJson;
                sarr.append(so);
            }
            o["fill"] = sarr;
        }
        return o;
    }

    static QJsonObject pixelsToJson(const PixelContent &p) {
        QJsonObject o;
        o["asset"] = p.asset;
        o["w"] = p.w;
        o["h"] = p.h;
        o["cx"] = p.cx;
        o["cy"] = p.cy;
        o["size"] = p.size;
        if (p.rotation != 0.0)         o["rotation"]     = p.rotation;
        if (!p.strokes.isEmpty())      o["strokes"]      = p.strokes;
        if (!p.strokeAsset.isEmpty())  o["strokeAsset"]  = p.strokeAsset;
        if (!p.paintBox.isNull())
            o["paintBox"] = QJsonArray{p.paintBox.left(), p.paintBox.top(),
                                       p.paintBox.right(), p.paintBox.bottom()};
        if (!p.drawing.isEmpty())      o["drawing"]      = p.drawing;
        if (!p.source.isEmpty())       o["source"]       = p.source;
        if (p.fromPhoto)               o["fromPhoto"]    = true;
        if (p.isBaked())               o["bakedFrom"]    = p.bakedFrom;
        if (p.beforeLook)              o["beforeLook"]   = true;
        if (p.edgeClean > 0.0f)        o["edgeClean"]    = p.edgeClean;
        if (!p.edgeStrokes.isEmpty())  o["edgeStrokes"]  = p.edgeStrokes;
        return o;
    }

    static PixelContent pixelsFromJson(const QJsonObject &o) {
        PixelContent p;
        p.asset        = o.value("asset").toString();
        p.w            = o.value("w").toInt(p.w);
        p.h            = o.value("h").toInt(p.h);
        p.cx           = o.value("cx").toDouble(p.cx);
        p.cy           = o.value("cy").toDouble(p.cy);
        p.size         = o.value("size").toDouble(p.size);
        p.rotation     = o.value("rotation").toDouble(p.rotation);
        p.strokes      = o.value("strokes").toString();
        p.strokeAsset  = o.value("strokeAsset").toString();
        const QJsonArray box = o.value("paintBox").toArray();
        if (box.size() == 4)
            p.paintBox = QRectF(QPointF(box[0].toDouble(), box[1].toDouble()),
                                QPointF(box[2].toDouble(), box[3].toDouble()));
        p.drawing      = o.value("drawing").toString();
        p.source       = o.value("source").toString();
        p.fromPhoto    = o.value("fromPhoto").toBool(false);
        p.bakedFrom    = o.value("bakedFrom").toString();
        p.beforeLook   = o.value("beforeLook").toBool(false);
        p.edgeClean    = float(o.value("edgeClean").toDouble(p.edgeClean));
        p.edgeStrokes  = o.value("edgeStrokes").toString();
        return p;
    }

    static QJsonObject geometryToJson(const Geometry &g) {
        QJsonObject o;
        o["cropX"] = g.cropX; o["cropY"] = g.cropY;
        o["cropW"] = g.cropW; o["cropH"] = g.cropH;
        if (g.cropAspect > 0.0) o["cropAspect"] = g.cropAspect;   // only when set
        o["straighten"] = g.straighten;
        o["hasWarp"] = g.hasWarp;
        o["fillCanvas"] = g.fillCanvas;
        if (!g.show) o["show"] = false;         // only when previewed off (default true)
        if (g.hasWarp) {
            QJsonArray q;
            for (double v : g.quad) q.append(v);
            o["quad"] = q;
        }
        return o;
    }

    static Geometry geometryFromJson(const QJsonObject &o) {
        Geometry g;
        g.cropX = o.value("cropX").toDouble(g.cropX);
        g.cropY = o.value("cropY").toDouble(g.cropY);
        g.cropW = o.value("cropW").toDouble(g.cropW);
        g.cropH = o.value("cropH").toDouble(g.cropH);
        g.cropAspect = o.value("cropAspect").toDouble(g.cropAspect);
        g.straighten = o.value("straighten").toDouble(g.straighten);
        g.hasWarp = o.value("hasWarp").toBool(g.hasWarp);
        g.fillCanvas = o.value("fillCanvas").toBool(g.fillCanvas);
        g.show = o.value("show").toBool(g.show);
        const QJsonArray q = o.value("quad").toArray();
        if (q.size() == 8) for (int i = 0; i < 8; ++i) g.quad[i] = q[i].toDouble(g.quad[i]);
        return g;
    }

    /* A mask nobody renamed was once named for the model that made it, "Person (SAM 3) 2"
       (2026-11-30 to 2026-12-22). Models are not named on screen any more, so such a name
       reads as it would be given today. Any other name comes back as it is. */
    static QString plainScopeName(const QString &name) {
        static const QRegularExpression named(
            "^([A-Z][A-Za-z ]*) \\((BiRefNet|EoMT|skyseg \\+ EoMT|SAM 3|SAM 2\\.1)\\)(?=$| )");
        const QRegularExpressionMatch m = named.match(name);
        if (!m.hasMatch()) return name;
        return m.captured(1)
               + (m.captured(2) == QLatin1String("BiRefNet") ? QStringLiteral(" (detailed)")
                                                             : QString())
               + name.mid(m.capturedEnd());
    }

    static EditStack fromJson(const QJsonObject &in) {
        EditStack s;
        /* Bring an older recipe up to the current schema BEFORE any value is parsed,
           so every step sees raw JSON (absent keys still absent). An absent stamp is 1. */
        QJsonObject o = in;
        s.migratedFrom = DevelopSchema::migrateStack(o);
        s.version = o.value("version").toInt(1);
        if (o.contains("geometry")) s.geometry = geometryFromJson(o.value("geometry").toObject());
        const QJsonArray sarr = o.value("fill").toArray();
        for (const QJsonValue &sv : sarr) {
            const QJsonObject so = sv.toObject();
            FillSpot fs;
            fs.enabled    = so.value("enabled").toBool(fs.enabled);
            fs.paramsJson = so.value("params").toString();
            s.spots.append(fs);
        }
        const QJsonArray arr = o.value("scopes").toArray();
        QSet<QString> names;                        // for plainScopeName: stay unique
        for (const QJsonValue &v : arr) names.insert(v.toObject().value("name").toString());
        for (const QJsonValue &v : arr) {
            const QJsonObject lo = v.toObject();
            EditScope l;
            l.name    = lo.value("name").toString(l.name);
            if (const QString plain = plainScopeName(l.name); plain != l.name) {
                l.name = plain;
                for (int n = 2; names.contains(l.name); ++n)
                    l.name = plain + ' ' + QString::number(n);
                names.insert(l.name);
            }
            l.kind    = lo.value("kind").toInt(l.kind);
            if (l.isPixelLayer()) l.pixels = pixelsFromJson(lo.value("pixels").toObject());
            l.mask    = lo.value("mask").toString(l.mask);
            l.opacity = static_cast<float>(lo.value("opacity").toDouble(l.opacity));
            l.inverted = lo.value("invert").toBool(l.inverted);
            l.enabled = lo.value("enabled").toBool(l.enabled);
            l.combine = lo.value("combine").toInt(l.combine);
            l.maskEdge = static_cast<float>(lo.value("maskEdge").toDouble(l.maskEdge));
            l.maskFeather =
                static_cast<float>(lo.value("maskFeather").toDouble(l.maskFeather));
            l.maskHalo = static_cast<float>(lo.value("maskHalo").toDouble(l.maskHalo));
            l.maskRefine =
                static_cast<float>(lo.value("maskRefine").toDouble(l.maskRefine));
            l.maskRefineStrokes = lo.value("maskRefineStrokes").toString();
            l.link = lo.value("link").toString();
            l.showScope = lo.value("showLayer").toBool(l.showScope);
            l.showBasic = lo.value("showBasic").toBool(l.showBasic);
            l.showCurves = lo.value("showCurves").toBool(l.showCurves);
            l.showColor = lo.value("showColor").toBool(l.showColor);
            l.showCalibrate = lo.value("showCalibrate").toBool(l.showCalibrate);
            /* The color-grading section was called "Color Mix" until its rename, so
               sidecars written before that carry the old key. Read the legacy spelling
               first, then let the current one win if both are present. */
            l.showColorGrade = lo.value("showColorMix").toBool(l.showColorGrade);
            l.showColorGrade = lo.value("showColorGrade").toBool(l.showColorGrade);
            l.showPointColor = lo.value("showPointColor").toBool(l.showPointColor);
            l.showMixer = lo.value("showMixer").toBool(l.showMixer);
            l.showDetail = lo.value("showDetail").toBool(l.showDetail);
            l.showEffects = lo.value("showEffects").toBool(l.showEffects);
            l.showLens = lo.value("showLens").toBool(l.showLens);
            l.showVignette = lo.value("showVignette").toBool(l.showVignette);
            l.showGrain = lo.value("showGrain").toBool(l.showGrain);
            l.showKaleido = lo.value("showKaleido").toBool(l.showKaleido);
            l.showBlur = lo.value("showBlur").toBool(l.showBlur);
            l.showOrton = lo.value("showOrton").toBool(l.showOrton);
            l.maskedOnly = lo.value("hideImage").toBool(l.maskedOnly);
            const QJsonArray marr = lo.value("masks").toArray();
            for (const QJsonValue &mv : marr) {
                const QJsonObject mo = mv.toObject();
                MaskComponent m;
                m.tool     = mo.value("tool").toInt(m.tool);
                m.op       = mo.value("op").toInt(m.op);
                m.enabled  = mo.value("enabled").toBool(m.enabled);
                m.inverted = mo.value("inverted").toBool(m.inverted);
                m.feather  = static_cast<float>(mo.value("feather").toDouble(m.feather));
                m.edge     = static_cast<float>(mo.value("edge").toDouble(m.edge));
                m.paramsJson = mo.value("params").toString();
                l.components.append(m);
            }
            l.params  = paramsFromJson(lo.value("params").toObject());
            s.scopes.append(l);
        }
        /* A saved Global with no baseline pin was edited before pins existed, so under
           BaselineExposure::kUnlistedEv: Legacy keeps it there if its body is later
           learned (EditParams::baselinePin). Inert for a listed body or a DNG. */
        if (!s.scopes.isEmpty() && !s.scopes[0].params.hasBaselinePin())
            s.scopes[0].params.baselinePin = EditParams::kBaselineLegacy;
        return s;
    }

    /* Base64(compact JSON) -- the value stored in the winnow:Develop sidecar
       attribute. */
    QString toBase64() const {
        const QByteArray json = QJsonDocument(toJson()).toJson(QJsonDocument::Compact);
        return QString::fromLatin1(json.toBase64());
    }

    /* ----------------------------------------------------------------------------------
       Loading a POSSIBLY CORRUPT sidecar.

       A sidecar is a user file: it can be truncated by a crash, mangled by a sync client,
       hand-edited, or written by a future build. Forward tolerance (unknown keys ignored,
       absent keys defaulted) handles VERSION drift, but it cannot tell "this image has no
       edits" apart from "this image's edits could not be read" -- both used to come back
       as a default EditStack, silently. Callers need that distinction, because the second
       case means the user's work is missing from the panel and their next edit will
       overwrite whatever is still on disk.

       So the load reports a Status and an issue list, and every value that reaches the
       render pipeline is range-checked by sanitize(). See notes/Documentation.txt
       "Corrupted or changed develop settings".
       ------------------------------------------------------------------------------- */

    enum class Status {
        Ok,         // parsed cleanly (possibly with repairs -- see the issue list)
        Absent,     // no sidecar / empty attribute: a normal unedited image, NOT an error
        Corrupt     // present but unreadable: bad base64, bad JSON, or not a JSON object
    };

    /* Clamp helper: rejects NaN / infinity as well as out-of-range. JSON cannot encode a
       non-finite number, but a hand-edited or partially-overwritten file can still yield
       one via a huge exponent, and a single NaN reaching the pipeline turns the whole
       image black. Returns true when v had to be changed. */
    static bool clampF(float &v, float lo, float hi, float fallback) {
        if (!(v == v) || v < -3.0e38f || v > 3.0e38f) { v = fallback; return true; }
        if (v < lo) { v = lo; return true; }
        if (v > hi) { v = hi; return true; }
        return false;
    }

    static bool clampD(double &v, double lo, double hi, double fallback) {
        if (!(v == v) || v < -1.0e300 || v > 1.0e300) { v = fallback; return true; }
        if (v < lo) { v = lo; return true; }
        if (v > hi) { v = hi; return true; }
        return false;
    }

    /* Longest camera-profile name accepted from a sidecar. Real names are short ("Adobe
       Standard", "Camera Neutral"); this is a bound on hand-edited or corrupt input, not a
       format limit. */
    static constexpr int kMaxProfileNameLen = 128;

    /* Force one EditParams into its documented ranges (the same limits the panel sliders
       enforce, so a repaired value is always one the user could have dialled in). Appends
       a short description of anything it had to change. */
    static void sanitizeParams(EditParams &p, const QString &where, QStringList *issues) {
        const EditParams def;
        int fixed = 0;
        /* Temp is ABSOLUTE Kelvin with 0 as the "as shot" sentinel, so 0 is legal but
           anything between 0 and kMinKelvin is not (see Develop/whitebalance.h --
           duplicated as literals here to keep this header off the render hot path). */
        if (p.temp != 0.0f && clampF(p.temp, 2000.0f, 50000.0f, def.temp)) ++fixed;
        if (clampF(p.tint, -150.0f, 150.0f, def.tint)) ++fixed;
        if (p.wbPreset < 0 || p.wbPreset > 32) { p.wbPreset = def.wbPreset; ++fixed; }

        if (clampF(p.exposure,   -5.0f,   5.0f,   def.exposure))   ++fixed;
        if (clampF(p.contrast,   -100.0f, 100.0f, def.contrast))   ++fixed;
        if (clampF(p.highlights, -100.0f, 100.0f, def.highlights)) ++fixed;
        if (clampF(p.shadows,    -100.0f, 100.0f, def.shadows))    ++fixed;
        if (clampF(p.whites,     -100.0f, 100.0f, def.whites))     ++fixed;
        if (clampF(p.blacks,     -100.0f, 100.0f, def.blacks))     ++fixed;
        if (clampF(p.texture,    -100.0f, 100.0f, def.texture))    ++fixed;
        if (clampF(p.clarity, -100.0f, 100.0f, 0.0f)) ++fixed;
        if (clampF(p.dehaze,     -100.0f, 100.0f, def.dehaze))     ++fixed;

        if (clampF(p.toneShadowCenter,    0.0f, 1.0f, def.toneShadowCenter))    ++fixed;
        if (clampF(p.toneCrossover,       0.0f, 1.0f, def.toneCrossover))       ++fixed;
        if (clampF(p.toneHighlightCenter, 0.0f, 1.0f, def.toneHighlightCenter)) ++fixed;
        /* The splits must stay ordered or the tone curve's region weights invert. */
        if (!(p.toneShadowCenter <= p.toneCrossover &&
              p.toneCrossover <= p.toneHighlightCenter)) {
            p.toneShadowCenter    = def.toneShadowCenter;
            p.toneCrossover       = def.toneCrossover;
            p.toneHighlightCenter = def.toneHighlightCenter;
            ++fixed;
        }

        /* Tone curve: ToneCurve::sanitize repairs each channel in place (clamping,
           re-pinning the endpoints) and falls back to the diagonal for anything it
           cannot repair -- unordered x, too few or too many points. */
        for (int c = 0; c < ToneCurve::kChannels; ++c)
            if (ToneCurve::sanitize(p.curveN[c], p.curveX[c], p.curveY[c])) ++fixed;

        if (clampF(p.red,        -100.0f, 100.0f, def.red))        ++fixed;
        if (clampF(p.green,      -100.0f, 100.0f, def.green))      ++fixed;
        if (clampF(p.blue,       -100.0f, 100.0f, def.blue))       ++fixed;
        if (clampF(p.hue,        -100.0f, 100.0f, def.hue))        ++fixed;
        if (clampF(p.saturation, -100.0f, 100.0f, def.saturation)) ++fixed;
        if (clampF(p.vibrance,   -100.0f, 100.0f, def.vibrance))   ++fixed;
        if (clampF(p.luminance,  -100.0f, 100.0f, def.luminance))  ++fixed;

        /* Calibration: all six are plain -100..100 slider values. */
        if (clampF(p.calRedHue,   -100.0f, 100.0f, def.calRedHue))   ++fixed;
        if (clampF(p.calRedSat,   -100.0f, 100.0f, def.calRedSat))   ++fixed;
        if (clampF(p.calGreenHue, -100.0f, 100.0f, def.calGreenHue)) ++fixed;
        if (clampF(p.calGreenSat, -100.0f, 100.0f, def.calGreenSat)) ++fixed;
        if (clampF(p.calBlueHue,  -100.0f, 100.0f, def.calBlueHue))  ++fixed;
        if (clampF(p.calBlueSat,  -100.0f, 100.0f, def.calBlueSat))  ++fixed;
        if (clampF(p.calShadowTint, -100.0f, 100.0f, def.calShadowTint)) ++fixed;
        /* Color Mixer: 24 plain -100..100 slider values. */
        for (int k = 0; k < ColorMixer::kKinds; ++k)
            for (int b = 0; b < ColorMixer::kBands; ++b)
                if (clampF(p.*EditParams::mixerMember(k, b), -100.0f, 100.0f, 0.0f)) ++fixed;
        /* An UNKNOWN value falls back to the default rather than failing: a sidecar
           written by a later build that added a transform must still open here, showing
           the default look, not refuse to load. */
        if (p.viewTransform < 0 || p.viewTransform > 6) {   // ViewTransform::Auto
            p.viewTransform = def.viewTransform;
            ++fixed;
        }

        /* A profile NAME cannot be range-checked -- whether it resolves depends on what is
           installed, which is a render-time question, not a sanitising one, and a name that
           resolves on the machine the sidecar came from must survive a round trip here.
           What CAN be checked is that it is a plausible name rather than a hand-edited
           sidecar's worth of text arriving in a QComboBox and a QHash key. */
        if (p.cameraProfile.size() > kMaxProfileNameLen ||
            p.cameraProfile.contains(QChar(u'\0'))) {
            p.cameraProfile = def.cameraProfile;
            ++fixed;
        }

        /* Color grading: hue degrees wrap, sat 0..1, lum -100..100. */
        float *hues[] = {&p.gradeShadowHue, &p.gradeMidHue, &p.gradeHighHue,
                         &p.gradeGlobalHue};
        float *sats[] = {&p.gradeShadowSat, &p.gradeMidSat, &p.gradeHighSat,
                         &p.gradeGlobalSat};
        float *lums[] = {&p.gradeShadowLum, &p.gradeMidLum, &p.gradeHighLum,
                         &p.gradeGlobalLum};
        for (int i = 0; i < 4; ++i) {
            if (clampF(*hues[i], 0.0f, 360.0f, 0.0f)) ++fixed;
            if (clampF(*sats[i], 0.0f, 1.0f,   0.0f)) ++fixed;
            if (clampF(*lums[i], -100.0f, 100.0f, 0.0f)) ++fixed;
        }
        /* Point Color: clamp every live point (a preset or a history snapshot reaches
           here without passing through decode) and keep the tail at defaults. */
        if (PointColor::sanitize(p.pointColorN, p.pointColor)) ++fixed;
        /* Window shape: defaults are 50 / 0, NOT 0 / 0 -- restoring a bad blending to 0
           would silently re-shape every range. */
        if (clampF(p.gradeBlending, 0.0f, 100.0f, def.gradeBlending)) ++fixed;
        if (clampF(p.gradeBalance, -100.0f, 100.0f, def.gradeBalance)) ++fixed;

        /* Amounts: -1 (unset) is legal; any other negative is damage, and unset is the
           safe way back. */
        for (float *a : {&p.denoiseLuma, &p.denoiseChroma}) {
            if (*a < 0.0f) {
                if (*a != -1.0f) { *a = -1.0f; ++fixed; }
            }
            else if (clampF(*a, 0.0f, 1.0f, -1.0f)) ++fixed;
        }
        /* Tri-state: anything outside -1/0/1 is a damaged sidecar, and "unset" is the
           safe way back -- it renders as the preference says, which is what the image did
           before it was ever denoised. */
        if (p.denoiseRaw < -1 || p.denoiseRaw > 1) { p.denoiseRaw = def.denoiseRaw; ++fixed; }
        if (p.rawEngine < -1 || p.rawEngine > 1)   { p.rawEngine = def.rawEngine; ++fixed; }
        if (p.appleRawVersion < 0 || p.appleRawVersion > 99) {
            p.appleRawVersion = def.appleRawVersion; ++fixed;
        }
        /* A pin is a sentinel or a plausible EV (Adobe's table spans -0.78..+1.15).
           Damage falls back to Legacy: the EV every pre-pin recipe rendered at. */
        if (p.baselinePin != EditParams::kBaselineFollow &&
            p.baselinePin != EditParams::kBaselineLegacy &&
            !(p.baselinePin >= -5.0f && p.baselinePin <= 5.0f)) {
            p.baselinePin = EditParams::kBaselineLegacy; ++fixed;
        }
        if (p.removeCA < -1 || p.removeCA > 1)     { p.removeCA = def.removeCA; ++fixed; }
        if (clampF(p.defringePurple, 0.0f, 1.0f, 0.0f)) ++fixed;
        if (clampF(p.defringeGreen,  0.0f, 1.0f, 0.0f)) ++fixed;
        if (p.lensProfile < -1 || p.lensProfile > 1) { p.lensProfile = def.lensProfile; ++fixed; }
        if (clampF(p.lensDistortion, 0.0f, 2.0f, def.lensDistortion)) ++fixed;
        if (clampF(p.lensVignetting, 0.0f, 2.0f, def.lensVignetting)) ++fixed;
        if (clampF(p.lensManualDistortion, -1.0f, 1.0f, 0.0f)) ++fixed;
        if (clampF(p.lensManualVignetting, -1.0f, 1.0f, 0.0f)) ++fixed;
        if (clampF(p.lensManualMidpoint, 0.0f, 1.0f, def.lensManualMidpoint)) ++fixed;
        if (clampF(p.lensBlurAmount, 0.0f, 1.0f, 0.0f)) ++fixed;
        if (clampF(p.lensBlurFocus,  0.0f, 1.0f, def.lensBlurFocus)) ++fixed;
        if (clampF(p.lensBlurRange,  0.0f, 1.0f, def.lensBlurRange)) ++fixed;
        if (p.lensBlurShape < 0 || p.lensBlurShape > 5) { p.lensBlurShape = def.lensBlurShape; ++fixed; }
        if (clampF(p.lensBlurBoost,  0.0f, 1.0f, 0.0f)) ++fixed;
        if (clampF(p.lensBlurRefine, -1.0f, 1.0f, 0.0f)) ++fixed;
        if (clampF(p.localDenoiseLuma,   0.0f, 1.0f, 0.0f)) ++fixed;
        if (clampF(p.localDenoiseChroma, 0.0f, 1.0f, 0.0f)) ++fixed;
        if (clampF(p.sharpenAmount,  0.0f, 1.5f, 0.0f)) ++fixed;
        if (clampF(p.sharpenRadius,  0.5f, 3.0f, def.sharpenRadius)) ++fixed;
        if (clampF(p.sharpenDetail,  0.0f, 1.0f, def.sharpenDetail)) ++fixed;
        if (clampF(p.sharpenMasking, 0.0f, 1.0f, 0.0f)) ++fixed;

        if (clampF(p.vignetteExposure, -5.0f, 5.0f, 0.0f)) ++fixed;
        if (clampF(p.vignetteFeather,  0.0f, 1.0f, def.vignetteFeather)) ++fixed;
        if (clampF(p.grainAmount,    0.0f, 1.0f, 0.0f)) ++fixed;
        if (clampF(p.grainSize,      0.0f, 1.0f, def.grainSize)) ++fixed;
        if (clampF(p.grainRoughness, 0.0f, 1.0f, def.grainRoughness)) ++fixed;
        if (p.kaleidoSegments != 0) {
            /* 0 = off, else even 2..32: an odd count leaves one seam unmirrored. */
            const int n = p.kaleidoSegments;
            const int fixedN = (n < 2 || n > 32) ? 0 : n + (n & 1);
            if (fixedN != n) { p.kaleidoSegments = fixedN; ++fixed; }
        }
        if (clampF(p.kaleidoX,      0.0f, 1.0f, def.kaleidoX)) ++fixed;
        if (clampF(p.kaleidoY,      0.0f, 1.0f, def.kaleidoY)) ++fixed;
        if (clampF(p.kaleidoAngle,  -180.0f, 180.0f, 0.0f)) ++fixed;
        if (clampF(p.kaleidoSource, -180.0f, 180.0f, 0.0f)) ++fixed;
        if (clampF(p.kaleidoZoom,   0.25f, 8.0f, def.kaleidoZoom)) ++fixed;
        if (clampF(p.kaleidoOpacity, 0.0f, 1.0f, def.kaleidoOpacity)) ++fixed;
        if (p.kaleidoType < 0 || p.kaleidoType > 5) { p.kaleidoType = def.kaleidoType; ++fixed; }
        if (clampF(p.kaleidoFlute, 0.01f, 0.25f, def.kaleidoFlute)) ++fixed;
        if (clampF(p.kaleidoBend, -1.0f, 1.0f, def.kaleidoBend)) ++fixed;
        if (clampF(p.kaleidoShade, 0.0f, 1.0f, def.kaleidoShade)) ++fixed;
        if (p.kaleidoGroup < 0 || p.kaleidoGroup > 16) { p.kaleidoGroup = def.kaleidoGroup; ++fixed; }
        if (clampF(p.kaleidoTile, 0.02f, 1.0f, def.kaleidoTile)) ++fixed;
        if (p.kaleidoInvert != 0 && p.kaleidoInvert != 1) { p.kaleidoInvert = 1; ++fixed; }
        if (p.kaleidoWrap != 0 && p.kaleidoWrap != 1) { p.kaleidoWrap = 1; ++fixed; }
        if (clampF(p.kaleidoNest, 0.05f, 0.8f, def.kaleidoNest)) ++fixed;
        if (clampF(p.kaleidoRadius, 0.25f, 4.0f, def.kaleidoRadius)) ++fixed;
        if (p.kaleidoVertex < 3 || p.kaleidoVertex > 16) {
            p.kaleidoVertex = def.kaleidoVertex; ++fixed;
        }
        if (p.kaleidoType == 1 && p.kaleidoSegments != 0) {
            /* Hyperbolic: at least a triangle (6 segments), and enough polygons at each
               corner for the {p,q} tiling to be hyperbolic. */
            if (p.kaleidoSegments < 6) { p.kaleidoSegments = 6; ++fixed; }
            const int qMin = EditParams::kaleidoMinVertex(p.kaleidoSegments / 2);
            if (p.kaleidoVertex < qMin) { p.kaleidoVertex = qMin; ++fixed; }
        }
        if (p.blurType < 0 || p.blurType > 5) { p.blurType = def.blurType; ++fixed; }
        if (clampF(p.blurAmount,  0.0f, 1.0f, 0.0f)) ++fixed;
        if (clampF(p.blurAngle,   -180.0f, 180.0f, 0.0f)) ++fixed;
        if (clampF(p.blurX,       0.0f, 1.0f, def.blurX)) ++fixed;
        if (clampF(p.blurY,       0.0f, 1.0f, def.blurY)) ++fixed;
        if (clampF(p.blurSize,    0.0f, 1.0f, def.blurSize)) ++fixed;
        if (clampF(p.blurFeather, 0.0f, 1.0f, def.blurFeather)) ++fixed;
        if (clampF(p.ortonOpacity,    0.0f, 1.0f, 0.0f)) ++fixed;
        if (clampF(p.ortonSize,       0.0f, 1.0f, def.ortonSize)) ++fixed;
        if (clampF(p.ortonBrightness, 0.0f, 2.0f, 0.0f)) ++fixed;

        if (fixed && issues)
            issues->append(QStringLiteral("%1: %2 adjustment%3 out of range")
                           .arg(where).arg(fixed).arg(fixed == 1 ? "" : "s"));
    }

    /* A layer may hang off the photo, but not so far, or so small or large, that it can
       never be found or would ask the resampler for an absurd size. */
    static bool sanitizePixels(PixelContent &p) {
        bool fixed = clampD(p.cx, -4.0, 5.0, 0.5);
        fixed |= clampD(p.cy, -4.0, 5.0, 0.5);
        fixed |= clampD(p.size, 0.0005, 16.0, 0.25);
        fixed |= clampD(p.rotation, -180.0, 180.0, 0.0);
        fixed |= clampF(p.edgeClean, 0.0f, 1.0f, 0.0f);
        return fixed;
    }

    /* Range-check a whole stack in place. Anything that cannot be repaired into a legal
       value is DROPPED rather than rendered: an unknown mask tool has no geometry we can
       interpret, so keeping it would paint an arbitrary area. */
    static void sanitize(EditStack &s, QStringList *issues = nullptr) {
        /* Geometry. A zero / negative / non-finite crop divides by zero downstream. */
        Geometry &g = s.geometry;
        bool geomFixed = false;
        geomFixed |= clampD(g.cropX, 0.0, 1.0, 0.0);
        geomFixed |= clampD(g.cropY, 0.0, 1.0, 0.0);
        geomFixed |= clampD(g.cropW, 0.0001, 1.0, 1.0);
        geomFixed |= clampD(g.cropH, 0.0001, 1.0, 1.0);
        geomFixed |= clampD(g.straighten, -45.0, 45.0, 0.0);
        // an out-of-range ratio is dropped (free crop), not clamped to a wrong shape
        if (g.cropAspect != 0.0 && !(g.cropAspect >= 0.01 && g.cropAspect <= 100.0)) {
            g.cropAspect = 0.0; geomFixed = true;
        }
        if (g.cropX + g.cropW > 1.0) { g.cropX = 0.0; g.cropW = 1.0; geomFixed = true; }
        if (g.cropY + g.cropH > 1.0) { g.cropY = 0.0; g.cropH = 1.0; geomFixed = true; }
        if (g.hasWarp) {
            /* geometryFromJson only fills quad when the array is exactly 8 long, so a
               truncated quad would otherwise warp through the DEFAULT corners. */
            bool quadBad = false;
            for (double &q : g.quad) quadBad |= clampD(q, -4.0, 5.0, 0.0);
            if (quadBad) { g.hasWarp = false; geomFixed = true; }
        }
        if (geomFixed && issues)
            issues->append(QStringLiteral("Crop / perspective was out of range"));

        /* Layers. One this build cannot draw -- a kind from a newer Winnow, or a pixel
           layer with neither pixels, strokes nor a drawing -- is dropped. Never index 0:
           Global is always an adjustment, whatever the file says. A drawing that cannot
           be read is kept: it is a user's words, and the panel says what is wrong. */
        int droppedLayers = 0;
        for (int i = s.scopes.size() - 1; i >= 0; --i) {
            EditScope &l = s.scopes[i];
            if (i == 0) { l.kind = int(LayerKind::Adjust); l.pixels = PixelContent(); }
            const bool unknown = l.kind < 0 || l.kind > int(kLastLayerKind);
            const bool empty = l.isPixelLayer() &&
                               ((l.pixels.asset.isEmpty() && !l.pixels.hasStrokes() &&
                                 l.pixels.drawing.isEmpty()) ||
                                l.pixels.w <= 0 || l.pixels.h <= 0);
            if (!unknown && !empty) {
                if (l.isPixelLayer() && sanitizePixels(l.pixels) && issues)
                    issues->append(QStringLiteral("%1: its position was out of range")
                                   .arg(l.name));
                continue;
            }
            s.scopes.removeAt(i);
            ++droppedLayers;
        }
        if (droppedLayers && issues)
            issues->append(QStringLiteral("%1 layer%2 could not be read and %3 skipped")
                           .arg(droppedLayers).arg(droppedLayers == 1 ? "" : "s")
                           .arg(droppedLayers == 1 ? "was" : "were"));

        /* Scopes. */
        int droppedMasks = 0;
        for (EditScope &l : s.scopes) {
            if (l.combine < 0 || l.combine > int(MaskCombine::Intersect))
                l.combine = int(MaskCombine::Union);
            clampF(l.opacity, 0.0f, 1.0f, 1.0f);
            clampF(l.maskEdge, -100.0f, 100.0f, 0.0f);
            clampF(l.maskFeather, 0.0f, 100.0f, 0.0f);
            clampF(l.maskHalo, 0.0f, 100.0f, 0.0f);
            clampF(l.maskRefine, 0.0f, 250.0f, 0.0f);
            for (int i = l.components.size() - 1; i >= 0; --i) {
                MaskComponent &m = l.components[i];
                /* tool / op are serialized as int and both enums are APPEND ONLY, so a
                   value past the end is either corruption or a tool from a newer build.
                   Either way this build cannot render it -- drop it. */
                if (m.tool < 0 || m.tool > int(kLastMaskTool) ||
                    m.op   < 0 || m.op   > int(MaskOp::Intersect)) {
                    l.components.removeAt(i);
                    ++droppedMasks;
                    continue;
                }
                clampF(m.feather, 0.0f, 100.0f, 50.0f);
                clampF(m.edge, -100.0f, 100.0f, 0.0f);
            }
            sanitizeParams(l.params, l.name.isEmpty() ? QStringLiteral("Scope") : l.name,
                           issues);
        }
        if (droppedMasks && issues)
            issues->append(QStringLiteral("%1 mask%2 used an unknown tool and %3 skipped")
                           .arg(droppedMasks).arg(droppedMasks == 1 ? "" : "s")
                           .arg(droppedMasks == 1 ? "was" : "were"));

        /* Scope 0 is Global by contract -- several call sites index it directly. */
        if (s.scopes.isEmpty()) s.scopes.append(EditScope());
        s.scopes[0].name = QStringLiteral("Global");
    }

    /* Parse + range-check. status/issues may be null when the caller does not care (the
       one-argument form preserves the original behaviour for existing call sites). */
    static EditStack fromBase64(const QString &b64, Status *status = nullptr,
                                QStringList *issues = nullptr) {
        auto report = [status](Status st) { if (status) *status = st; };
        if (b64.isEmpty()) { report(Status::Absent); return EditStack(); }
        /* Qt's tolerant base64 decode silently skips invalid characters, so garbage in
           gives a short QByteArray rather than an error -- the JSON parse below is what
           actually catches it. */
        const QByteArray json = QByteArray::fromBase64(b64.toLatin1());
        QJsonParseError err;
        const QJsonDocument doc = QJsonDocument::fromJson(json, &err);
        if (err.error != QJsonParseError::NoError || !doc.isObject()) {
            report(Status::Corrupt);
            if (issues)
                issues->append(QStringLiteral("Develop settings could not be read (%1)")
                               .arg(err.error == QJsonParseError::NoError
                                    ? QStringLiteral("not a settings record")
                                    : err.errorString()));
            return EditStack();
        }
        EditStack s = fromJson(doc.object());
        if (s.version > DevelopSchema::current() && issues)
            issues->append(QStringLiteral("Written by a newer version of Winnow "
                                          "(format %1, this build reads %2) -- unknown "
                                          "settings were ignored")
                           .arg(s.version).arg(DevelopSchema::current()));
        sanitize(s, issues);
        report(Status::Ok);
        return s;
    }
};

#endif // EDITSTACK_H
