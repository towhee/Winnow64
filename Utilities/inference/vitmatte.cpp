#include "Utilities/inference/vitmatte.h"
#include "Utilities/inference/inferencesession.h"
#include "Main/global.h"
#include <algorithm>
#include <cmath>

/*
    Refine Edge's matting model. See the header.
*/

namespace {

/* Where the tiles along one side start. */
std::vector<int> starts(int n)
{
    std::vector<int> s{0};
    const int step = ViTMatte::kTile - ViTMatte::kOverlap;
    while (s.back() + ViTMatte::kTile < n)
        s.push_back(std::min(s.back() + step, n - ViTMatte::kTile));
    return s;
}

/* A tile's share at i of n pixels along one side: ramps up over the overlap at an end
   that has a neighbor, 1 elsewhere. Never 0, so a pixel only one tile covers counts. */
float share(int i, int n, bool before, bool after)
{
    float s = 1.0f;
    if (before) s = std::min(s, (i + 1.0f) / ViTMatte::kOverlap);
    if (after)  s = std::min(s, float(n - i) / ViTMatte::kOverlap);
    return s;
}

}   // namespace

ViTMatte::ViTMatte(const QString &onnxPath)
{
    if (G::isLogger) G::log("ViTMatte::ViTMatte", onnxPath);
    session = std::make_unique<InferenceSession>(onnxPath, InferenceDevice::CPU);
}

ViTMatte::~ViTMatte() = default;

bool ViTMatte::isLoaded() const { return session && session->IsLoaded(); }

std::vector<cv::Rect> ViTMatte::tiles(int w, int h)
{
    std::vector<cv::Rect> r;
    for (int y : starts(h))
        for (int x : starts(w))
            r.emplace_back(x, y, std::min(kTile, w - x), std::min(kTile, h - y));
    return r;
}

bool ViTMatte::solve(const cv::Mat &rgb, const cv::Mat &trimap, cv::Mat &alpha,
                     const std::atomic<bool> *cancel, std::atomic<int> *pct)
{
    if (G::isLogger) G::log("ViTMatte::solve");
    if (!isLoaded() || rgb.empty() || rgb.type() != CV_8UC3 || trimap.type() != CV_32F
        || trimap.size() != rgb.size()) return false;

    std::vector<cv::Rect> todo;
    for (const cv::Rect &t : tiles(rgb.cols, rgb.rows)) {
        const cv::Mat tri = trimap(t);
        const cv::Mat unknown = (tri > 0.0f) & (tri < 1.0f);
        if (cv::countNonZero(unknown)) todo.push_back(t);
    }

    cv::Mat sum = cv::Mat::zeros(rgb.size(), CV_32F), weight = cv::Mat::zeros(rgb.size(), CV_32F);
    for (size_t i = 0; i < todo.size(); ++i) {
        if (cancel && cancel->load()) return false;
        const cv::Rect &t = todo[i];
        const int W = (t.width + 31) / 32 * 32, H = (t.height + 31) / 32 * 32;
        const size_t n = size_t(W) * H;
        Tensor in;
        in.shape = {1, 4, H, W};
        in.data.assign(4 * n, 0.0f);                 // the rounding up to 32 stays 0
        for (int y = 0; y < t.height; ++y) {
            const uchar *p = rgb.ptr<uchar>(t.y + y) + t.x * 3;
            const float *q = trimap.ptr<float>(t.y + y) + t.x;
            float *o = in.data.data() + size_t(y) * W;
            for (int x = 0; x < t.width; ++x) {
                for (int c = 0; c < 3; ++c) o[c * n + x] = p[x * 3 + c] / 127.5f - 1.0f;
                o[3 * n + x] = q[x] <= 0.0f ? 0.0f : q[x] >= 1.0f ? 1.0f : 0.5f;
            }
        }
        std::vector<Tensor> out;
        if (!session->Run({"pixel_values"}, {in}, {"alphas"}, out) || out.empty())
            return false;
        if (out[0].data.size() != n) {
            G::issueDedup("Warning", QString("ViTMatte answered %1 values, not %2")
                          .arg(out[0].data.size()).arg(n), "ViTMatte::solve");
            return false;
        }
        const bool l = t.x > 0, r = t.x + t.width < rgb.cols;
        const bool a = t.y > 0, b = t.y + t.height < rgb.rows;
        for (int y = 0; y < t.height; ++y) {
            const float *v = out[0].data.data() + size_t(y) * W;
            float *sp = sum.ptr<float>(t.y + y) + t.x, *wp = weight.ptr<float>(t.y + y) + t.x;
            const float sy = share(y, t.height, a, b);
            for (int x = 0; x < t.width; ++x) {
                if (!std::isfinite(v[x])) {
                    G::issueDedup("Warning", "ViTMatte answered a value that is not finite",
                                  "ViTMatte::solve");
                    return false;
                }
                const float s = sy * share(x, t.width, l, r);
                sp[x] += s * std::clamp(v[x], 0.0f, 1.0f);
                wp[x] += s;
            }
        }
        if (pct) pct->store(int(100 * (i + 1) / todo.size()));
    }

    alpha.create(rgb.size(), CV_32F);
    for (int y = 0; y < rgb.rows; ++y) {
        const float *q = trimap.ptr<float>(y), *sp = sum.ptr<float>(y), *wp = weight.ptr<float>(y);
        float *o = alpha.ptr<float>(y);
        for (int x = 0; x < rgb.cols; ++x)
            o[x] = q[x] <= 0.0f ? 0.0f : q[x] >= 1.0f ? 1.0f
                 : wp[x] > 0.0f ? sp[x] / wp[x] : q[x];
    }
    return true;
}
