#ifndef PANOCOMPOSE_H
#define PANOCOMPOSE_H

#include "ImageMerge/panoprojection.h"

#include <opencv2/core.hpp>

#include <functional>
#include <memory>
#include <string>
#include <vector>

/*
    PUTTING A PANORAMA'S FRAMES ON ITS CANVAS (Tools > Merge > Panorama), Qt-free.

    Two passes. The first runs on the frames' small analysis copies, on a canvas of about
    two megapixels: each frame's EXPOSURE GAIN (Brown & Lowe's gain compensation, on the
    median log ratio of every overlap, pulled weakly toward 1) and the SEAMS -- which
    frame each canvas pixel is taken from. A pixel starts with the frame it lies deepest
    inside (the nearest-feature transform; enblend's first seam), and each overlap's
    border is then moved to the cheapest path across it by dynamic programming, where
    the cost is the frames' disagreement: a seam runs round a person who moved, not
    through them.

    The second pass is the BLEND, at any size: the preview's, or the full panorama's.
    Each frame is resampled onto the canvas through its camera (Lanczos-4, the map built
    every 8 px and interpolated between), times its gain, and blended Burt & Adelson's
    way: a Laplacian pyramid of each frame, weighted by a Gaussian pyramid of its seam
    mask, so fine detail changes frame at the seam and broad tone changes over a wide
    band. It is done in the LOG of the linear camera values, so the bands of a high
    dynamic range picture never go negative or ring round a light.

    The canvas is blended in TILES (with margins the coarsest band reaches across), so
    memory is the tile's, never the whole canvas's; a frame is loaded when the first
    tile that needs it comes and let go after the last, so at most the frames that
    overlap one tile are held.
*/
namespace PanoCompose {

/* Where a display pixel of a frame (full resolution, turned, lens corrected) samples the
   pixels the frame loads: per channel (TCA moves them apart), and the vignetting gain. */
struct Sample {
    float sx[3], sy[3];
    float gain = 1.0f;
};
using SourceMap = std::function<void(double x, double y, Sample &s)>;

/* A frame on the canvas. */
struct Layer {
    Pano::Camera cam;
    double exposure = 1.0;              // the gain compensation
    SourceMap map;                      // null: the pixels ARE the display (identity)
    bool tca = false;                   // the channels sample apart
    int sourceW = 0, sourceH = 0;       // the loaded pixels' size
    /* The pixels, CV_32FC3 linear camera RGB, loaded when first needed. */
    std::function<std::shared_ptr<const cv::Mat>()> load;
};

/* An analysis copy: the frame as the user sees it, small. */
struct Small {
    const float *rgb = nullptr;         // interleaved camera RGB
    int w = 0, h = 0;
    double toFull = 1.0;                // full px per small px
};

/* The first pass's outcome. */
struct Seams {
    Pano::Canvas canvas;                // the seam canvas (the panorama's, scaled down)
    cv::Mat labels;                     // CV_8U: 0 nothing, i + 1 frame i
    cv::Mat coverage;                   // CV_8U: 255 where any frame is
    std::vector<double> gains;          // per frame
    std::vector<std::string> notes;
};

/* Gains and seams for frames (cams[i], small[i]) on canvas, done at about pixels. */
Seams FindSeams(const Pano::Canvas &canvas, const std::vector<Pano::Camera> &cams,
                const std::vector<Small> &lowRes, double pixels = 2e6,
                bool gainCompensate = true);

/* Output pixel -> canvas pixel (a boundary warp), or null for the identity. */
using Warp = std::function<void(double x, double y, double &cx, double &cy)>;

struct Options {
    int bands = 0;                      // 0: by the canvas's short side
    int tile = 3072;                    // a tile's core
    std::function<bool()> aborted;
    std::function<void(int done, int of)> progress;
};

/* The blended tile: rect in the output, CV_32FC3 linear camera RGB, CV_8U coverage. */
using Put = std::function<void(const cv::Rect &rect, const cv::Mat &rgb, const cv::Mat &mask)>;

/* The bands Options::bands = 0 picks for an output whose short side is shortSide. */
int AutoBands(int shortSide);

/*
    Blend layers onto an outW x outH output, canvas px = warp(output px). seams are from
    FindSeams on the same panorama (any canvas scale). False on abort, or a frame that
    fails to load (err says which).
*/
bool Blend(const Pano::Canvas &canvas, int outW, int outH, const Warp &warp,
           const std::vector<Layer> &layers, const Seams &seams, const Options &o,
           const Put &put, std::string *err = nullptr);

/* Fill img's pixels where mask is 0 with a smooth extension of the rest (push-pull on a
   pyramid of masked averages). img CV_32FC3 or CV_32FC1, mask CV_8U. levels > 0 stops
   the pyramid there, so the fill near the known pixels depends only on what is within
   2^levels of them (the blend's tiles need that); farther pixels take the top level's
   nearest held cell. */
void PushPull(cv::Mat &img, const cv::Mat &mask, int levels = 0);

} // namespace PanoCompose

#endif // PANOCOMPOSE_H
