#ifndef PANOGEOMETRY_H
#define PANOGEOMETRY_H

#include "ImageMerge/panoprojection.h"

#include <opencv2/core.hpp>

#include <atomic>
#include <functional>
#include <string>
#include <vector>

/*
    WHERE EACH FRAME OF A PANORAMA LOOKED (Tools > Merge > Panorama), Qt-free.

    The camera model is Brown & Lowe's (2007): the camera turned about its own center
    between frames, so every frame is a rotation R and a focal f (one for all frames of
    one focal length) and, where no lens profile corrected the frames first, one shared
    radial term k1.

      1. Features: OpenCV's SIFT on each frame's analysis copy (a log-luminance 8-bit
         image, so a darker frame matches a lighter one), up to kMaxFeatures, in
         full-resolution display pixels.
      2. Candidates: every pair matched on its strongest kPreFeatures features; each
         frame keeps its kCandidates best partners.
      3. Pairs: the candidates matched in full (FLANN k-d tree, Lowe's ratio, both ways),
         then a homography by RANSAC on 4-point DLTs (Winnow's own; the frames of a
         turned camera are related by one exactly) and kept when its inliers pass Brown &
         Lowe's test: inliers > 8 + 0.3 x matches.
      4. Focal: from EXIF (focal length x crop factor) when known; else Szeliski's
         estimate from every pair's homography, the median.
      5. Rotations: the maximum spanning tree of the pairs by inliers, from the frame with
         the most, each rotation chained from its parent's through the homography.
      6. Bundle adjustment: Levenberg-Marquardt on the angle between matched rays (in
         pixels at the focal), Huber-weighted, every rotation (the first fixed), the
         focal and k1 together.
      7. Straightening (Brown & Lowe's wave correction): the vertical is the direction
         every camera's x axis is square to; the heading is turned so the panorama's
         middle faces forward and its widest gap, if any, is behind.

    Frames that join no pair are left out and named (Lightroom fails the whole merge).
*/
namespace PanoGeometry {

constexpr int kMaxFeatures = 4000;
constexpr int kPreFeatures = 600;
constexpr int kCandidates = 6;
constexpr double kRatio = 0.75;

/* A frame's features: positions in full-resolution display pixels, SIFT descriptors. */
struct Features {
    std::vector<cv::Point2f> pts;
    cv::Mat desc;                       // CV_32F, one row a feature
    std::vector<float> response;
};

/* The analysis copy (interleaved camera RGB, aw x ah) and how many full-resolution
   pixels one of its pixels is. */
Features Detect(const float *rgb, int aw, int ah, double toFull,
                int maxFeatures = kMaxFeatures);

/* Lowe's ratio, both ways: index pairs (a in A, b in B). */
std::vector<std::pair<int, int>> Match(const Features &A, const Features &B,
                                       double ratio = kRatio);

/* RANSAC homography (B ~ H A) on a's and b's points; the inliers' indices into the
   match list, within threshold px (in B). False when too few support any. */
bool FitHomography(const std::vector<cv::Point2f> &a, const std::vector<cv::Point2f> &b,
                   double threshold, cv::Matx33d &H, std::vector<int> &inliers,
                   unsigned seed = 1);

/* Szeliski's focal estimate from one homography between frames (pixel coordinates
   about each frame's center); 0 when it says nothing. */
double FocalFromHomography(const cv::Matx33d &H);

/* A matched pair of frames: its inlier points. */
struct Pair {
    int a = -1, b = -1;
    std::vector<cv::Point2f> pa, pb;
    cv::Matx33d H = cv::Matx33d::eye();         // pixel coords about the centers, b ~ H a
    int matches = 0;
};

struct FrameInfo {
    int width = 0, height = 0;          // display size, full resolution
    double focal = 0.0;                 // px from EXIF, 0 = unknown
    double toFull = 1.0;                // full px per analysis px (feature precision)
    bool fitK1 = false;                 // no lens profile corrected it
};

struct Result {
    bool ok = false;
    std::string error;
    std::vector<int> used;              // frames in the model
    std::vector<int> dropped;           // frames that matched no other
    std::vector<Pano::Camera> cams;     // per frame (meaningful for used ones)
    Pano::Fov fov;
    int pairs = 0;
    double rmsPx = 0.0;                 // after the bundle adjustment
    bool focalFromExif = false;
    std::vector<std::string> notes;     // for the issue log
};

/* Steps 2-7 for frames with their features. progress(done, of, what); aborted() is
   polled between pairs and iterations. */
Result Solve(const std::vector<FrameInfo> &frames, const std::vector<Features> &features,
             const std::function<bool()> &aborted = {},
             const std::function<void(int, int, const std::string &)> &progress = {});

/* Bundle adjustment alone (step 6) over pairs, for the tests. fixed is held. */
double BundleAdjust(std::vector<Pano::Camera> &cams, const std::vector<Pair> &pairs,
                    int fixed, bool fitK1, bool sharedFocal,
                    const std::function<bool()> &aborted = {});

/* Step 7 on cams (all of them used). */
void Straighten(std::vector<Pano::Camera> &cams);

} // namespace PanoGeometry

#endif // PANOGEOMETRY_H
