#include "Utilities/inference/birefnet.h"
#include "Utilities/inference/inferencesession.h"
#include "Utilities/inference/maskmodelutil.h"
#include "Main/global.h"

/*
    Subject (BiRefNet), ported from greycard. See the header.
*/

BiRefNet::BiRefNet(const QString &onnxPath)
{
    if (G::isLogger) G::log("BiRefNet::BiRefNet", onnxPath);
    session = std::make_unique<InferenceSession>(onnxPath, InferenceDevice::CPU);
}

BiRefNet::~BiRefNet() = default;

bool BiRefNet::isLoaded() const { return session && session->IsLoaded(); }

bool BiRefNet::predict(const QImage &image, std::vector<float> &cov, int &w, int &h)
{
    if (G::isLogger) G::log("BiRefNet::predict");
    if (!isLoaded() || image.isNull()) return false;

    const cv::Mat rgb = MaskModelUtil::rgb8(image);
    Tensor in;
    in.shape = {1, 3, kSize, kSize};
    in.data = MaskModelUtil::planes(rgb, kSize, kSize);

    std::vector<Tensor> out;
    if (!session->Run({"input_image"}, {in}, {"output_image"}, out) || out.empty())
        return false;
    if (out[0].data.size() != size_t(kSize) * kSize) {
        G::issueDedup("Warning", QString("BiRefNet answered %1 values, not %2")
                      .arg(out[0].data.size()).arg(kSize * kSize), "BiRefNet::predict");
        return false;
    }

    cv::Mat m(kSize, kSize, CV_32F);
    const float *l = out[0].data.data();
    for (int y = 0; y < kSize; ++y) {
        float *o = m.ptr<float>(y);
        for (int x = 0; x < kSize; ++x) {
            const float v = l[size_t(y) * kSize + x];
            if (!std::isfinite(v)) {
                G::issueDedup("Warning", "BiRefNet answered a value that is not finite",
                              "BiRefNet::predict");
                return false;
            }
            o[x] = MaskModelUtil::sigmoid(v);
        }
    }
    const cv::Mat g = MaskModelUtil::luma(rgb);
    const cv::Mat r = MaskModelUtil::refine(m, g, MaskModelUtil::refineRadius(g.cols), 1e-3);
    cov = MaskModelUtil::toVector(r);
    w = r.cols;
    h = r.rows;
    return true;
}
