#include "Utilities/inference/sam21predictor.h"
#include "Utilities/inference/inferencesession.h"
#include "Utilities/inference/maskmodelutil.h"
#include "Utilities/segrefine.h"
#include "Main/global.h"

#include <algorithm>
#include <cmath>

/*
    Object (SAM 2.1), ported from greycard. See the header.
*/

namespace {

constexpr float kOutsideLogit = -20.0f;

/* Up to `n` points deep inside `inner` (CV_8U 0/255): the distance transform's highest
   peak, then each next peak at least a third of the first's depth away from those
   taken, so the clicks spread over the object rather than bunching at its widest. */
std::vector<cv::Point> interiorPoints(const cv::Mat &inner, int n)
{
    std::vector<cv::Point> pts;
    if (cv::countNonZero(inner) == 0) return pts;
    cv::Mat dt;
    cv::distanceTransform(inner, dt, cv::DIST_L2, 3);
    double first = 0.0;
    cv::Point at;
    cv::minMaxLoc(dt, nullptr, &first, nullptr, &at);
    if (first <= 0.0) return pts;
    pts.push_back(at);
    const double apart = std::max(2.0, first / 3.0);
    for (int k = 1; k < n; ++k) {
        for (const cv::Point &p : pts)
            cv::circle(dt, p, int(std::ceil(std::max(apart, first))), cv::Scalar(0), -1);
        double v = 0.0;
        cv::minMaxLoc(dt, nullptr, &v, nullptr, &at);
        if (v < apart) break;                 // nothing deep enough is left
        pts.push_back(at);
    }
    return pts;
}

/* As ObjectMaskPredictor::cleanupMask: the largest part, its holes filled, the rest
   pushed to background; SAM's soft edge logits inside the part are left alone. */
void cleanup(cv::Mat &logits)
{
    cv::Mat fg = logits > 0.0f;
    if (cv::countNonZero(fg) == 0) return;
    cv::morphologyEx(fg, fg, cv::MORPH_OPEN,
                     cv::getStructuringElement(cv::MORPH_ELLIPSE, {3, 3}));
    cv::Mat labels, stats, centroids;
    const int n = cv::connectedComponentsWithStats(fg, labels, stats, centroids, 8);
    if (n <= 1) return;
    int best = 1;
    for (int i = 2; i < n; ++i)
        if (stats.at<int>(i, cv::CC_STAT_AREA) > stats.at<int>(best, cv::CC_STAT_AREA))
            best = i;
    cv::Mat kept = (labels == best);
    cv::Mat ff = kept.clone();
    cv::copyMakeBorder(ff, ff, 1, 1, 1, 1, cv::BORDER_CONSTANT, 0);
    cv::floodFill(ff, {0, 0}, 255);
    cv::Mat holes = (ff(cv::Rect(1, 1, kept.cols, kept.rows)) == 0);
    cv::Mat filled = kept | holes;
    logits.setTo(kOutsideLogit, filled == 0);
    logits.setTo(-kOutsideLogit, holes);
}

} // namespace

Sam21Predictor::Sam21Predictor(const QString &encoderPath, const QString &decoderPath)
{
    if (G::isLogger) G::log("Sam21Predictor::Sam21Predictor", encoderPath);
    encoder = std::make_unique<InferenceSession>(encoderPath, InferenceDevice::CPU);
    decoder = std::make_unique<InferenceSession>(decoderPath, InferenceDevice::CPU);
}

Sam21Predictor::~Sam21Predictor() = default;

bool Sam21Predictor::isLoaded() const
{
    return encoder && encoder->IsLoaded() && decoder && decoder->IsLoaded();
}

bool Sam21Predictor::setImage(const QImage &image)
{
    if (G::isLogger) G::log("Sam21Predictor::setImage");
    imageSet = false;
    if (!isLoaded() || image.isNull()) return false;
    Tensor in;
    in.shape = {1, 3, kSize, kSize};
    in.data = MaskModelUtil::planes(MaskModelUtil::rgb8(image), kSize, kSize);
    std::vector<Tensor> out;
    if (!encoder->Run({"pixel_values"}, {in},
                      {"image_embeddings.0", "image_embeddings.1", "image_embeddings.2"}, out)
        || out.size() != 3)
        return false;
    if (out[0].data.size() != size_t(32) * 256 * 256
        || out[1].data.size() != size_t(64) * 128 * 128
        || out[2].data.size() != size_t(256) * 64 * 64) {
        G::issueDedup("Warning", "SAM 2.1 encoder answered the wrong shapes",
                      "Sam21Predictor::setImage");
        return false;
    }
    emb0 = std::move(out[0]);  emb0.shape = {1, 32, 256, 256};
    emb1 = std::move(out[1]);  emb1.shape = {1, 64, 128, 128};
    emb2 = std::move(out[2]);  emb2.shape = {1, 256, 64, 64};
    guideImage = image;
    imageSet = true;
    return true;
}

bool Sam21Predictor::refine(const std::vector<float> &fillCov,
                            const std::vector<float> &bandCov, int bw, int bh,
                            std::vector<float> &cov, int &w, int &h)
{
    if (G::isLogger) G::log("Sam21Predictor::refine");
    if (!imageSet || !isLoaded()) return false;
    if (bw <= 0 || bh <= 0 || fillCov.size() != size_t(bw) * size_t(bh)) return false;
    const bool haveBand = bandCov.size() == size_t(bw) * size_t(bh);

    cv::Mat fill(bh, bw, CV_32F, const_cast<float *>(fillCov.data()));
    cv::Mat fillBin = fill > 0.5f;
    const cv::Rect bb = cv::boundingRect(fillBin);
    if (bb.width <= 0 || bb.height <= 0) return false;
    cv::Mat bandBin = haveBand
        ? (cv::Mat(bh, bw, CV_32F, const_cast<float *>(bandCov.data())) > 0.5f)
        : cv::Mat::zeros(bh, bw, CV_8U);

    /* The prompt: the trace's box and up to three clicks deep in its interior (the fill
       less the band), all in the 1024 square the encoder saw. */
    const float sx = float(kSize) / bw, sy = float(kSize) / bh;
    cv::Mat inner = fillBin & ~bandBin;
    if (cv::countNonZero(inner) == 0) inner = fillBin;
    const std::vector<cv::Point> pts = interiorPoints(inner, 3);

    Tensor points, labels, boxes;
    points.shape = {1, 1, int64_t(pts.size()), 2};
    labels.shape = {1, 1, int64_t(pts.size())};
    labels.type = ElemType::I64;
    for (const cv::Point &p : pts) {
        points.data.push_back((p.x + 0.5f) * sx);
        points.data.push_back((p.y + 0.5f) * sy);
        labels.data.push_back(1.0f);
    }
    boxes.shape = {1, 1, 4};
    boxes.data = {bb.x * sx, bb.y * sy, (bb.x + bb.width) * sx, (bb.y + bb.height) * sy};
    if (pts.empty()) {
        /* A trace too thin for a click: the box alone (no points, a zero-length dim). */
        points.shape = {1, 1, 0, 2};
        labels.shape = {1, 1, 0};
    }

    std::vector<Tensor> out;
    if (!decoder->Run({"input_points", "input_labels", "input_boxes",
                       "image_embeddings.0", "image_embeddings.1", "image_embeddings.2"},
                      {points, labels, boxes, emb0, emb1, emb2},
                      {"iou_scores", "pred_masks"}, out) || out.size() != 2)
        return false;
    const size_t plane = size_t(kMask) * kMask;
    if (out[0].data.size() < 3 || out[1].data.size() != 3 * plane) {
        G::issueDedup("Warning", QString("SAM 2.1 decoder answered %1 mask values")
                      .arg(out[1].data.size()), "Sam21Predictor::refine");
        return false;
    }
    int best = 0;
    for (int k = 1; k < 3; ++k) if (out[0].data[k] > out[0].data[best]) best = k;
    cv::Mat logits(kMask, kMask, CV_32F);
    std::copy(out[1].data.begin() + best * plane, out[1].data.begin() + (best + 1) * plane,
              logits.ptr<float>());
    for (int y = 0; y < kMask; ++y)
        for (int x = 0; x < kMask; ++x)
            if (!std::isfinite(logits.at<float>(y, x))) {
                G::issueDedup("Warning", "SAM 2.1 answered values that are not finite",
                              "Sam21Predictor::refine");
                return false;
            }

    /* Kept inside the trace: outside the fill and its band, grown a little for the
       edge SAM finds just past the painted wall, is background. */
    cv::Mat allowed = fillBin | bandBin;
    const int grow = std::max(1, int(std::lround(0.01 * std::max(bw, bh))));
    cv::dilate(allowed, allowed, cv::getStructuringElement(
                   cv::MORPH_ELLIPSE, {2 * grow + 1, 2 * grow + 1}));
    cv::Mat allowed256;
    cv::resize(allowed, allowed256, cv::Size(kMask, kMask), 0, 0, cv::INTER_AREA);
    logits.setTo(kOutsideLogit, allowed256 < 64);
    cleanup(logits);
    return SegRefine::refine(logits, guideImage, cov, w, h, SegRefine::Mode::AlphaLogits);
}
