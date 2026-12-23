#include "Develop/Layers/layermatch.h"
#include "ImageMerge/panogeometry.h"
#include <opencv2/imgproc.hpp>
#include <algorithm>
#include <cmath>
#include <complex>
#include <random>
#include <vector>

namespace {

constexpr int kPhotoLong = 3000;        // the photo's analysis copy, long edge
constexpr int kLayerLong = 600;         // the layer's is not shrunk below this
constexpr int kMinInliers = 12;
constexpr double kMinShare = 0.25;      // of the matches, that must agree

/* Linear-ish float RGB for PanoGeometry::Detect, shrunk by f (<= 1), with the coverage
   beside it. Transparent pixels take the mean color of the solid ones, so the layer's
   outline is not itself a feature. */
struct Analysis {
    int w = 0, h = 0;
    std::vector<float> rgb;
    cv::Mat alpha;                      // CV_8U
};

Analysis Analyse(const QImage &in, double f)
{
    const QImage img = in.convertToFormat(QImage::Format_RGBA8888);
    const cv::Mat full(img.height(), img.width(), CV_8UC4,
                       const_cast<uchar *>(img.constBits()), size_t(img.bytesPerLine()));
    cv::Mat reduced;
    const cv::Size sz(std::max(1, int(std::lround(img.width() * f))),
                      std::max(1, int(std::lround(img.height() * f))));
    if (sz == full.size()) reduced = full;
    else cv::resize(full, reduced, sz, 0, 0, cv::INTER_AREA);

    Analysis a;
    a.w = reduced.cols;
    a.h = reduced.rows;
    a.rgb.resize(size_t(a.w) * a.h * 3);
    a.alpha.create(a.h, a.w, CV_8U);
    double sum[3] = {0, 0, 0};
    qint64 solid = 0;
    for (int y = 0; y < a.h; ++y) {
        const uchar *s = reduced.ptr<uchar>(y);
        uchar *al = a.alpha.ptr<uchar>(y);
        for (int x = 0; x < a.w; ++x) {
            al[x] = s[x * 4 + 3];
            if (al[x] < 250) continue;
            for (int c = 0; c < 3; ++c) sum[c] += s[x * 4 + c];
            ++solid;
        }
    }
    float mean[3] = {0.2f, 0.2f, 0.2f};
    auto lin = [](double v) { return float(std::pow(v / 255.0, 2.2)); };
    if (solid) for (int c = 0; c < 3; ++c) mean[c] = lin(sum[c] / double(solid));
    for (int y = 0; y < a.h; ++y) {
        const uchar *s = reduced.ptr<uchar>(y);
        float *o = a.rgb.data() + size_t(y) * a.w * 3;
        for (int x = 0; x < a.w; ++x)
            for (int c = 0; c < 3; ++c)
                o[x * 3 + c] = s[x * 4 + 3] < 250 ? mean[c] : lin(s[x * 4 + c]);
    }
    return a;
}

/* Only the features on solid pixels, a few pixels clear of the edge. */
PanoGeometry::Features OnSolid(const PanoGeometry::Features &f, const Analysis &a,
                               double toFull)
{
    cv::Mat core;
    cv::erode(a.alpha >= 250, core,
              cv::getStructuringElement(cv::MORPH_RECT, cv::Size(9, 9)),
              cv::Point(-1, -1), 1, cv::BORDER_CONSTANT, cv::Scalar(255));
    PanoGeometry::Features out;
    std::vector<int> rows;
    for (size_t i = 0; i < f.pts.size(); ++i) {
        const int x = int(std::lround((f.pts[i].x + 0.5) / toFull - 0.5));
        const int y = int(std::lround((f.pts[i].y + 0.5) / toFull - 0.5));
        if (x < 0 || y < 0 || x >= a.w || y >= a.h || !core.at<uchar>(y, x)) continue;
        out.pts.push_back(f.pts[i]);
        out.response.push_back(f.response[i]);
        rows.push_back(int(i));
    }
    out.desc.create(int(rows.size()), f.desc.cols, CV_32F);
    for (size_t i = 0; i < rows.size(); ++i)
        f.desc.row(rows[i]).copyTo(out.desc.row(int(i)));
    return out;
}

using Cx = std::complex<double>;
struct Similar {
    Cx z = 1.0, t = 0.0;                // b = z a + t: scale and turn in one number
    Cx map(const Cx &a) const { return z * a + t; }
};

/* Least squares over the chosen pairs. */
bool Fit(const std::vector<Cx> &a, const std::vector<Cx> &b, const std::vector<int> &idx,
         Similar &s)
{
    if (idx.size() < 2) return false;
    Cx ma = 0, mb = 0;
    for (int i : idx) { ma += a[size_t(i)]; mb += b[size_t(i)]; }
    ma /= double(idx.size());
    mb /= double(idx.size());
    Cx num = 0;
    double den = 0;
    for (int i : idx) {
        const Cx da = a[size_t(i)] - ma;
        num += (b[size_t(i)] - mb) * std::conj(da);
        den += std::norm(da);
    }
    if (den < 1e-9) return false;
    s.z = num / den;
    s.t = mb - s.z * ma;
    return std::abs(s.z) > 1e-6;
}

std::vector<int> Inliers(const std::vector<Cx> &a, const std::vector<Cx> &b,
                         const Similar &s, double within)
{
    std::vector<int> in;
    for (size_t i = 0; i < a.size(); ++i)
        if (std::abs(s.map(a[i]) - b[i]) < within) in.push_back(int(i));
    return in;
}

/* Gray, float, for Refine. */
cv::Mat Gray(const QImage &in)
{
    const QImage g = in.convertToFormat(QImage::Format_Grayscale8);
    cv::Mat m(g.height(), g.width(), CV_32F);
    for (int y = 0; y < g.height(); ++y) {
        const uchar *s = g.constScanLine(y);
        float *o = m.ptr<float>(y);
        for (int x = 0; x < g.width(); ++x) o[x] = s[x];
    }
    return m;
}

} // namespace

LayerMatch::Result LayerMatch::Find(const QImage &layer, const QImage &photo, QSize full)
{
    Result r;
    if (layer.isNull() || photo.isNull() || full.isEmpty()) return r;
    const double toFull = double(std::max(full.width(), full.height())) /
                          std::max(photo.width(), photo.height());
    const double fp = std::min(1.0, double(kPhotoLong) /
                                        std::max(photo.width(), photo.height()));
    /* The layer shrunk as much as the photo was: SIFT forgives a scale difference, but
       matches best without one, and "same photo, same size" is the common case. */
    const int ll = std::max(layer.width(), layer.height());
    const double fl = std::min(1.0, std::max(fp / toFull, double(kLayerLong) / ll));

    const Analysis ap = Analyse(photo, fp);
    const Analysis al = Analyse(layer, fl);
    const double pFull = double(std::max(full.width(), full.height())) /
                         std::max(ap.w, ap.h);
    const double lFull = double(ll) / std::max(al.w, al.h);
    /* More features than a panorama frame takes: the layer may be a small part of the
       photo, and only the photo's features inside it are any use. */
    const PanoGeometry::Features P =
        PanoGeometry::Detect(ap.rgb.data(), ap.w, ap.h, pFull, 20000);
    const PanoGeometry::Features L = OnSolid(
        PanoGeometry::Detect(al.rgb.data(), al.w, al.h, lFull, 6000), al, lFull);
    if (L.pts.size() < size_t(kMinInliers) || P.pts.size() < size_t(kMinInliers)) return r;
    const auto pairs = PanoGeometry::Match(L, P);
    r.matches = int(pairs.size());
    if (r.matches < kMinInliers) return r;

    std::vector<Cx> a, b;
    for (const auto &m : pairs) {
        a.emplace_back(L.pts[size_t(m.first)].x + 0.5, L.pts[size_t(m.first)].y + 0.5);
        b.emplace_back(P.pts[size_t(m.second)].x + 0.5, P.pts[size_t(m.second)].y + 0.5);
    }
    const double within = 2.0 * pFull + 1.0;
    std::mt19937 rng(1);                                    // the same answer every time
    std::uniform_int_distribution<int> pick(0, r.matches - 1);
    std::vector<int> best;
    Similar fit;
    for (int it = 0; it < 3000; ++it) {
        const int i = pick(rng), j = pick(rng);
        if (std::abs(a[size_t(i)] - a[size_t(j)]) < 8.0) continue;  // too close to tell
        Similar s;
        if (!Fit(a, b, {i, j}, s)) continue;
        if (std::abs(s.z) < 0.05 || std::abs(s.z) > 20.0) continue;
        std::vector<int> in = Inliers(a, b, s, within);
        if (in.size() > best.size()) { best = std::move(in); fit = s; }
    }
    /* The two-point fit is only as good as its two points. Least squares over the pairs
       that agree, tightening to what they themselves scatter by: a loose bound lets
       pairs a few pixels out pull the fit, and SIFT places most to a fraction of one.
       A round may well keep FEWER pairs and is the better for it. */
    double tol = within;
    for (int round = 0; round < 8 && best.size() >= size_t(kMinInliers); ++round) {
        Similar s;
        if (!Fit(a, b, best, s)) break;
        fit = s;
        std::vector<double> off;
        for (int i : best) off.push_back(std::abs(s.map(a[size_t(i)]) - b[size_t(i)]));
        std::nth_element(off.begin(), off.begin() + off.size() / 2, off.end());
        tol = std::clamp(3.0 * off[off.size() / 2], 0.15 * pFull, tol);
        std::vector<int> in = Inliers(a, b, s, tol);
        if (in == best) break;
        best = std::move(in);
    }
    /* Accepted on how many agree with the final fit to the original bound. */
    r.inliers = int(Inliers(a, b, fit, within).size());
    if (r.inliers < kMinInliers || r.inliers < kMinShare * r.matches) return r;

    r.ok = true;
    r.scale = std::abs(fit.z);
    r.rotation = std::arg(fit.z) * 180.0 / 3.14159265358979323846;
    const Cx mid = fit.map(Cx(layer.width() * 0.5, layer.height() * 0.5));
    r.center = QPointF(mid.real(), mid.imag());
    /* Within what the features can measure of size 1, not turned: it is the photo's own
       pixels, so say so rather than resample it by a thousandth. The far corner is held
       to a pixel and a half. */
    const double half = 0.5 * std::hypot(layer.width(), layer.height());
    r.oneToOne = std::abs(fit.z - Cx(1.0, 0.0)) * half < 1.5;
    r.topLeft = r.center - QPointF(layer.width() * 0.5, layer.height() * 0.5);
    if (r.oneToOne) { r.scale = 1.0; r.rotation = 0.0; }
    return r;
}

QRect LayerMatch::SolidSquare(const QImage &layer, int side)
{
    if (layer.isNull() || side <= 0) return QRect();
    const QImage a = layer.convertToFormat(QImage::Format_Alpha8);
    const cv::Mat alpha(a.height(), a.width(), CV_8U, const_cast<uchar *>(a.constBits()),
                        size_t(a.bytesPerLine()));
    const int w = std::min(side, layer.width()), h = std::min(side, layer.height());
    cv::Mat sum;
    cv::integral(alpha, sum, CV_64F);
    const double cx = (layer.width() - w) * 0.5, cy = (layer.height() - h) * 0.5;
    QRect best(int(cx), int(cy), w, h);
    double top = -1.0;
    const int step = std::max(1, side / 8);
    for (int y = 0; y + h <= layer.height(); y += step)
        for (int x = 0; x + w <= layer.width(); x += step) {
            const double s = sum.at<double>(y + h, x + w) - sum.at<double>(y, x + w)
                           - sum.at<double>(y + h, x) + sum.at<double>(y, x);
            if (s > top) { top = s; best = QRect(x, y, w, h); }
        }
    return best;
}

QPoint LayerMatch::Refine(const QImage &layer, const QImage &patch, QPoint patchAt,
                          QPointF guess)
{
    const QPoint g(int(std::lround(guess.x())), int(std::lround(guess.y())));
    if (layer.isNull() || patch.isNull()) return g;
    const cv::Mat L = Gray(layer), P = Gray(patch);
    const QImage alpha = layer.convertToFormat(QImage::Format_Alpha8);

    double bestScore = 0.5;                 // below this nothing agrees
    QPoint best = g;
    for (int dy = -kReach; dy <= kReach; ++dy)
        for (int dx = -kReach; dx <= kReach; ++dx) {
            /* Normalized correlation, blind to brightness and contrast, over the solid
               pixels both have. */
            const QPoint off = g + QPoint(dx, dy) - patchAt;    // layer px -> patch px
            const int x0 = std::max(0, -off.x()), y0 = std::max(0, -off.y());
            const int x1 = std::min(L.cols, P.cols - off.x());
            const int y1 = std::min(L.rows, P.rows - off.y());
            double n = 0, sa = 0, sb = 0, saa = 0, sbb = 0, sab = 0;
            for (int y = y0; y < y1; ++y) {
                const float *a = L.ptr<float>(y);
                const float *b = P.ptr<float>(y + off.y());
                const uchar *m = alpha.constScanLine(y);
                for (int x = x0; x < x1; ++x) {
                    if (m[x] < 250) continue;
                    const double va = a[x], vb = b[x + off.x()];
                    n += 1; sa += va; sb += vb;
                    saa += va * va; sbb += vb * vb; sab += va * vb;
                }
            }
            if (n < 256) continue;
            const double da = saa - sa * sa / n, db = sbb - sb * sb / n;
            if (da < 1e-6 || db < 1e-6) continue;
            const double score = (sab - sa * sb / n) / std::sqrt(da * db);
            if (score > bestScore) { bestScore = score; best = g + QPoint(dx, dy); }
        }
    return best;
}
