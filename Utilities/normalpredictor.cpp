#include "normalpredictor.h"
#include "Main/global.h"
#include "Utilities/inference/inferencesession.h"
#include <algorithm>
#include <cmath>
#include <opencv2/imgproc.hpp>

/*
    See the header, and "Lighting mask" in notes/Documentation.md.
*/

NormalPredictor::NormalPredictor(const QString &onnxPath)
{
    if (G::isLogger) G::log("NormalPredictor::NormalPredictor", onnxPath);
    session = std::make_unique<InferenceSession>(onnxPath, InferenceDevice::CPU);
    if (!session->IsLoaded())
        G::issueDedup("Error", "Lighting model did not load", "NormalPredictor", -1,
                      onnxPath);
}

NormalPredictor::~NormalPredictor() = default;

bool NormalPredictor::isLoaded() const
{
    return session && session->IsLoaded();
}

void NormalPredictor::finish(const std::vector<float> &normal,
                             const std::vector<float> &surface, int w, int h,
                             std::vector<float> &out)
{
/*
    THE GRID. On a plain wall the model leaves a faint ripple at its patch size (~20 px of
    1024), which a light turns into visible mottling. A guided filter with the normals as
    their OWN guide removes it: where they vary less than kEps in all three channels
    together they are averaged, and a fold or an outline, which varies far more, is kept.
    On the 16 first test photos it left a third of the ripple and 97% of the detail in
    folds. Guiding by the photo kept only 58%, and let its texture into the shapes.

    VALIDITY. The confidence is near 1 on things and 0.2 to 0.35 on sky and on backdrops
    with nothing in them; a ramp round the model's own threshold, 0.5, keeps edges soft.
*/
    constexpr int kRadius = 10;
    constexpr float kEps = 3e-3f;
    const size_t count = size_t(std::max(0, w)) * size_t(std::max(0, h));
    out.clear();
    if (!count || normal.size() != count * 3 || surface.size() != count) return;

    const cv::Mat n(h, w, CV_32FC3, const_cast<float *>(normal.data()));
    const cv::Size box(2 * kRadius + 1, 2 * kRadius + 1);
    auto mean = [&box](const cv::Mat &src) {
        cv::Mat dst;
        cv::boxFilter(src, dst, CV_32F, box, cv::Point(-1, -1), true, cv::BORDER_REFLECT);
        return dst;
    };
    /* A normal's length is 1, so the variance over all channels is 1 - |mean|^2. */
    const cv::Mat m = mean(n);
    cv::Mat a(h, w, CV_32F), b(h, w, CV_32FC3);
    for (int y = 0; y < h; ++y) {
        const cv::Vec3f *mp = m.ptr<cv::Vec3f>(y);
        float *ap = a.ptr<float>(y);
        cv::Vec3f *bp = b.ptr<cv::Vec3f>(y);
        for (int x = 0; x < w; ++x) {
            const float var = std::max(0.0f, 1.0f - mp[x].dot(mp[x]));
            ap[x] = var / (var + kEps);
            bp[x] = mp[x] * (1.0f - ap[x]);
        }
    }
    const cv::Mat ma = mean(a), mb = mean(b);

    out.resize(count * 4);
    for (int y = 0; y < h; ++y) {
        const cv::Vec3f *np = n.ptr<cv::Vec3f>(y), *bp = mb.ptr<cv::Vec3f>(y);
        const float *ap = ma.ptr<float>(y);
        for (int x = 0; x < w; ++x) {
            const size_t k = size_t(y) * w + x;
            cv::Vec3f v = np[x] * ap[x] + bp[x];
            const float len = std::sqrt(v.dot(v));
            v = len > 1e-6f ? v * (1.0f / len) : np[x];
            float *o = &out[k * 4];
            o[0] = v[0];
            o[1] = v[1];
            o[2] = v[2];
            o[3] = std::clamp((surface[k] - 0.4f) / 0.2f, 0.0f, 1.0f);
        }
    }
}

bool NormalPredictor::predict(const QImage &image, std::vector<float> &normals,
                              std::vector<float> &points, int &w, int &h)
{
    if (!isLoaded() || image.isNull()) return false;

    const QImage rgb = image.convertToFormat(QImage::Format_RGB888);
    cv::Mat in(rgb.height(), rgb.width(), CV_8UC3, const_cast<uchar *>(rgb.constBits()),
               size_t(rgb.bytesPerLine()));
    const int longEdge = std::max(in.cols, in.rows);
    if (longEdge > kLongEdge) {
        const double s = double(kLongEdge) / longEdge;
        cv::Mat reduced;
        cv::resize(in, reduced, cv::Size(std::max(1, int(std::lround(in.cols * s))),
                                         std::max(1, int(std::lround(in.rows * s)))),
                   0, 0, cv::INTER_AREA);
        in = reduced;
    }
    const int W = in.cols, H = in.rows;
    const size_t plane = size_t(W) * H;

    Tensor t;
    t.shape = {1, 3, H, W};
    t.data.resize(3 * plane);
    for (int y = 0; y < H; ++y) {
        const uchar *p = in.ptr<uchar>(y);
        for (int x = 0; x < W; ++x)
            for (int c = 0; c < 3; ++c)
                t.data[c * plane + size_t(y) * W + x] = p[3 * x + c] / 255.0f;
    }

    std::vector<Tensor> out;
    if (!session->Run({"pixels"}, {t}, {"normal", "mask", "points"}, out)
        || out.size() != 3) {
        G::issueDedup("Warning", "Lighting mask failed (the model run did not finish)",
                      "NormalPredictor");
        return false;
    }
    if (out[0].data.size() != 3 * plane || out[1].data.size() != plane
        || out[2].data.size() != 3 * plane) return false;
    finish(out[0].data, out[1].data, W, H, normals);
    points = std::move(out[2].data);
    w = W;
    h = H;
    return !normals.empty();
}
