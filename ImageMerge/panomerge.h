#ifndef PANOMERGE_H
#define PANOMERGE_H

#include "ImageMerge/mergeframe.h"
#include "ImageMerge/panocompose.h"
#include "ImageMerge/panogeometry.h"
#include "ImageMerge/panoprojection.h"
#include "ImageMerge/panomergejob.h"
#include "Metadata/imagemetadata.h"

#include <QAtomicInt>
#include <QImage>
#include <QRectF>
#include <QStringList>

#include <functional>
#include <memory>
#include <vector>

/*
    TOOLS > MERGE > PANORAMA...: Winnow's own stitcher, after Lightroom's Panorama Merge.

    Two halves. The ANALYSIS runs once, when the dialog opens: every frame is decoded
    (MergeFrame, one decoding ahead), shrunk to an analysis copy of kAnalysisEdge px as
    the user sees it (turned, its lens profile applied), its SIFT features found, and the
    cameras solved (PanoGeometry). The frames themselves are let go; the Model keeps only
    the copies, the features' outcome and each frame's description.

    The MERGE runs from the Model and the dialog's Settings: the projection's canvas
    (panoprojection.h; Auto picks by the field of view), the gains and seams
    (PanoCompose::FindSeams on the copies), then the full-resolution blend in tiles, each
    frame decoded again when the first tile needs it and let go after the last. The canvas
    is half floats (6 bytes a pixel) and a coverage byte. Boundary Warp, when set, bends the
    picture toward the canvas's rectangle (PanoRectangle::BoundaryWarp, solved on the
    seams' coverage, applied as the blend's output -> canvas map). Auto Crop finds the largest
    rectangle of picture (PanoRectangle); the outside is filled smooth, or by Fill Edges
    (PanoFill, LaMa). The DNG is a Linear Raw of the reference frame's camera, with the
    coverage as its transparency mask (none when Fill Edges made it all picture) and the
    crop in its XMP, as Lightroom writes it; MW writes the crop and Auto Settings into
    Winnow's own sidecar too, with lens correction off (the frames were corrected).

    The preview is the same merge on the analysis copies, at the dialog's size.
*/
namespace PanoMerge {

constexpr int kAnalysisEdge = 1600;     // an analysis copy's long edge, px
constexpr int kPreviewEdge = 1400;      // the dialog's preview canvas, px
constexpr int kDngPreviewEdge = 4096;   // the DNG's embedded preview, px

struct Frame {
    QString path;
    ImageMetadata meta;
    MergeFrame::View view;
    CameraColor cam;
    std::vector<float> lowRes;           // the analysis copy, camera RGB
    int sw = 0, sh = 0;
    double toFull = 1.0;
};

struct Model {
    QStringList paths;
    std::vector<Frame> frames;
    PanoGeometry::Result geo;
    int reference = 0;                  // the frame whose camera describes the DNG
    QStringList notes;                  // for the issue log: lens per frame, dropped...
    QString dropped;                    // "a.ARW, b.ARW", the frames that joined none
    bool raw = true;                    // raw frames; else JPEG, TIFF, PNG, JPEG XL
    /* Scene data (raws, a scene-linear JPEG XL); false for display-referred frames,
       which only the rendered formats (Settings::rendered) can be written from. */
    bool sceneReferred = true;
};

/* Analyze paths: raw files of one camera, or rendered files (JPEG, TIFF, PNG, JPEG XL),
   not a mix. progress(done, of, what); null (why set) on failure or abort. Any thread. */
ModelPtr Analyze(const QStringList &paths, const QAtomicInt *abort,
                 const std::function<void(int, int, const QString &)> &progress,
                 QString &why);


/* What a Model makes under Settings: the projection, its canvas and why. */
struct Plan {
    bool ok = false;
    QString why;                        // !ok: the reason
    Pano::Projection projection = Pano::Projection::Spherical;
    QString autoWhy;                    // Auto's reason (and what it picked)
    QString feasible[3];                // per projection: empty, or why it is not
    std::vector<int> used;              // model frames in the panorama
    std::vector<Pano::Camera> cams;     // theirs, full resolution
    Pano::Canvas canvas;                // full resolution (capped)
    QString capped;                     // non-empty when the canvas was scaled to fit
};
Plan MakePlan(const Model &m, const Settings &s);

/* The seams for a plan (fast: the copies on a ~2 MP canvas). */
PanoCompose::Seams FindSeams(const Model &m, const Plan &p);

/* The preview: the merge on the copies at longEdge, as rendered by default. crop is
   Auto Crop's rectangle in the image (the whole image without it). */
struct Preview {
    QImage image;
    QRect crop;
    int fullW = 0, fullH = 0;           // the panorama's size, before the crop
    QRect fullCrop;                     // the crop at full size
};
bool RenderPreview(const Model &m, const Plan &p, const PanoCompose::Seams &seams,
                   const Settings &s, int longEdge, Preview &out,
                   const std::function<bool()> &aborted, QString &why);

} // namespace PanoMerge


#endif // PANOMERGE_H
