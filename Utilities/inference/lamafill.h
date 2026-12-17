#ifndef LAMAFILL_H
#define LAMAFILL_H

#include <QImage>
#include <QVector>
#include <QPointF>
#include <functional>

#include <opencv2/core.hpp>
#include "Develop/editstack.h"        // FillSpot

/*
    The Fill Replace heal engine. Each FillSpot's paramsJson "kind" (Develop/fillspot.h,
    set by the Replace panel mode) picks how it heals:
      heal / clone: ONE source offset for the whole stroke -- the stored "src", or one
                    searched for like a spot's and reported through autoSource(). Heal
                    Poisson-blends it, Clone copies it as it is (feathered edge).
      spot / fill : exemplar CLONE heal -- the best-matching nearby source patch is
                    template-matched, Poisson-blended over the hole and feathered by the
                    brush alpha (Lightroom heal-brush algorithm; real texture at every
                    frequency, no model). Falls back to the model path when no clean
                    source exists (e.g. the hole touches a frame edge).
      object      : regenerative model fill with LaMa inpainting through the unified
                    inference layer, on the Apple GPU (ORT CoreML EP, CPUAndGPU) -- see
                    project_lama_coreml_gpu. LaMa contract:
                      image: 1x3x512x512 RGB [0,1]; mask: 1x1x512x512, 1 = inpaint
                      output: 1x3x512x512 RGB [0,255]
    MiganFill stays available and is selected instead when G::useLamaSpotFill is false.

    apply() runs on the developed, oriented, FULL-FRAME image (before the geometry stage)
    so heals stay glued to content when later cropped/straightened -- called from
    developCompositeStack just before CropTransform::applyGeometry. Warn-if-absent: with
    no model (or ORT not built) the MODEL path no-ops (clone heals still work), like the
    masks.
*/
namespace LamaFill {

/* True once lama.onnx is loaded and the inference runtime is available. */
bool isAvailable();

/* Heal every enabled spot into img (in place). Spots carry output-normalized brush
   geometry (FillSpotGeom), applied in order so each heals over the accumulation of
   prior ones. cachePath (the image's file path) keys the pinned-source-offset cache so
   a spot's clone geometry stays stable across re-renders (develop-slider drags) --
   empty disables pinning. Returns true if anything was applied.

   onSpot, when given, is called on the calling (render) thread as each spot's heal
   begins, with its FillSpotGeom::Kind. It names the operation in the "Processing ..."
   popup (applySpots in mainwindow.cpp). */
using Progress = std::function<void(int kind)>;

/* What one apply() spent on the model (Inpaint spots and model fallbacks): inferences
   run and their time, model fills reused from the Inpaint cache (modelfillcache.h), and
   cached fills refused because the develop change under them was not a tone change. */
struct Stats {
    int modelRuns = 0;
    qint64 modelMs = 0;
    int modelCached = 0;
    int modelRefused = 0;

    /* Where the rest of apply() goes, ms, summed over spots: the frame to RGB888 and
       back, each spot's coverage raster, and for MODEL heals the tile prep (cut, hole,
       resize to the net), the cache retarget, the level correction (Poisson), the
       upscale + feather, the grain match and the composite. Clone heals (Spot / Heal /
       Clone / Fill) are counted whole in cloneMs. */
    qint64 toRgbMs = 0, fromRgbMs = 0, rasterMs = 0;
    qint64 tileMs = 0, retargetMs = 0, correctMs = 0, upscaleMs = 0, grainMs = 0,
           compositeMs = 0, cloneMs = 0;
};

/* cachePath also keys the Inpaint cache: a model fill is inferred once per spot and
   frame size, and later renders retarget it to the current develop (modelfillcache.h). */
bool apply(QImage &img, const QVector<FillSpot> &spots,
           const QString &cachePath = QString(), const Progress &onSpot = {},
           Stats *stats = nullptr);

/*
    FILL A MASK (Tools > Merge > Panorama's Fill Edges): every pixel of rgb (CV_8UC3, RGB
    order) where hole (CV_8U) is nonzero, by LaMa at its native 512 px, in tiles walked
    over the holes: the tiles with the most picture in them first, each tile's settled
    core then counting as picture for the tiles after it, overlaps blended with linear
    windows. The known pixels are left as they are. False (why set) when the model is
    missing or does not run, or on aborted(); rgb is then unchanged. progress(done, of)
    per tile. Thread-safe, any thread.
*/
bool FillMask(cv::Mat &rgb, const cv::Mat &hole, const std::function<bool()> &aborted = {},
              const std::function<void(int, int)> &progress = {}, QString *why = nullptr);

/* The source a Heal/Clone spot (paramsJson without "src") was healed from by a render
   of cachePath, as a normalized offset (dx of the width, dy of the height). False until
   such a render has run. Thread-safe; read on the GUI thread after a render lands. */
bool autoSource(const QString &cachePath, const QString &paramsJson, QPointF &offset);

} // namespace LamaFill

#endif // LAMAFILL_H
