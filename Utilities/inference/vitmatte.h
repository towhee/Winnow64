#ifndef VITMATTE_H
#define VITMATTE_H

#include <atomic>
#include <memory>
#include <vector>
#include <QString>
#include "opencv2/core.hpp"

class InferenceSession;

/*
    VITMATTE, the matting model behind the mask-level Refine Edge (Develop/edgematte.h):
    ViTMatte-S (Yao et al. 2023, MIT code), the Composition-1k weights in Xenova's ONNX
    export. Given the photo and a trimap -- sure subject, sure background, and an unknown
    band between them -- it answers how much of each unknown pixel is subject.

    WEIGHTS: trained on Adobe's Deep Image Matting set, so NON-COMMERCIAL, with
    attribution (THIRD_PARTY_NOTICES.md). The Distinctions-646 weights are the freer
    choice and were measured beside them: worse from every starting mask (2026-12-22).

    Contract (checked against the file): input "pixel_values" [1,4,H,W] float, H and W
    multiples of 32: R,G,B as (v - 0.5) / 0.5, then the trimap as 0 / 0.5 / 1, NOT
    normalized. Output "alphas" [1,1,H,W], 0..1.

    TILES. Its attention is global, so memory grows with the square of the area: 2.1 GB
    at 1024 x 1024, 12.8 GB at 2048 x 1376. solve() therefore works in tiles of kTile
    with kOverlap between them, cross-faded, and skips a tile with nothing unknown in it.

    CPU only: about 1 s a tile. Core ML answers the same in 0.4 s but takes 27 s to
    compile the model on first use. The session's arena keeps the 2 GB for as long as the
    session lives, so make one of these per job and let it go.
*/
class ViTMatte
{
public:
    explicit ViTMatte(const QString &onnxPath);
    ~ViTMatte();
    bool isLoaded() const;

    /* rgb: CV_8UC3 in R,G,B order. trimap: CV_32F, 0 background, 1 subject, anything
       between is unknown. alpha: CV_32F at the same size; exactly 0 or 1 where the trimap
       is sure. Worker thread. False when cancelled, or when a run failed (logged). pct is
       set to 0..100 as tiles finish. */
    bool solve(const cv::Mat &rgb, const cv::Mat &trimap, cv::Mat &alpha,
               const std::atomic<bool> *cancel = nullptr, std::atomic<int> *pct = nullptr);

    static constexpr int kTile = 1024;
    static constexpr int kOverlap = 128;

    /* The tiles that cover w x h: at most kTile a side, neighbors sharing at least
       kOverlap, the last one flush with the far edge. */
    static std::vector<cv::Rect> tiles(int w, int h);

private:
    std::unique_ptr<InferenceSession> session;
};

#endif // VITMATTE_H
