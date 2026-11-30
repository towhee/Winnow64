#include "Develop/CameraMatch/cameramatch.h"

#include "Develop/cameracurve.h"
#include "Develop/cameraprofile.h"
#include "Develop/colorspace.h"
#include "Develop/develop.h"
#include "Develop/editparams.h"
#include "Develop/huesatmap.h"
#include "Develop/outputtransform.h"

#include <QImage>
#include <algorithm>
#include <array>
#include <cmath>
#include <numeric>

namespace CameraMatch {

namespace {

using ColorSpaceMath::Matrix3;

constexpr double kPi = 3.14159265358979323846;

/* ---------------------------------------------------------------- color */

double Enc(double v)
{
    if (!(v > 0.0)) return 0.0;
    return v <= 0.0031308 ? 12.92 * v : 1.055 * std::pow(v, 1.0 / 2.4) - 0.055;
}

double Dec(double v)
{
    if (!(v > 0.0)) return 0.0;
    return v <= 0.04045 ? v / 12.92 : std::pow((v + 0.055) / 1.055, 2.4);
}

/* Oklab of a linear sRGB color (Bjorn Ottosson's matrices, as camjpeg.py). */
void Oklab(const double c[3], double lab[3])
{
    static const double M1[3][3] = {{0.4122214708, 0.5363325363, 0.0514459929},
                                    {0.2119034982, 0.6806995451, 0.1073969566},
                                    {0.0883024619, 0.2817188376, 0.6299787005}};
    static const double M2[3][3] = {{0.2104542553, 0.7936177850, -0.0040720468},
                                    {1.9779984951, -2.4285922050, 0.4505937099},
                                    {0.0259040371, 0.7827717662, -0.8086757660}};
    double lms[3];
    for (int i = 0; i < 3; ++i)
        lms[i] = std::cbrt(std::max(0.0, M1[i][0] * c[0] + M1[i][1] * c[1] +
                                             M1[i][2] * c[2]));
    for (int i = 0; i < 3; ++i)
        lab[i] = M2[i][0] * lms[0] + M2[i][1] * lms[1] + M2[i][2] * lms[2];
}

double Chroma(const double lab[3]) { return std::hypot(lab[1], lab[2]); }

double LumSrgb(const double c[3]) { return 0.2126 * c[0] + 0.7152 * c[1] + 0.0722 * c[2]; }

void Mul(const double m[3][3], const double in[3], double out[3])
{
    for (int i = 0; i < 3; ++i)
        out[i] = m[i][0] * in[0] + m[i][1] * in[1] + m[i][2] * in[2];
}

/* The fixed hops the fit's model works in: working <-> linear ProPhoto (the profile
   tables' space, CameraProfile::workingToProPhoto) and working <-> linear sRGB. */
struct Spaces {
    double toPP[3][3], fromPP[3][3];
    double w2s[3][3], s2w[3][3];
};

const Spaces &spaces()
{
    static const Spaces s = [] {
        Spaces k{};
        float to[3][3], from[3][3];
        CameraProfile::workingToProPhoto(to, from);
        const Matrix3 w2s = ColorSpaceMath::matrix(ColorSpaceMath::kWorking,
                                                   ColorSpaceMath::ColorSpace::LinearSRGB);
        double inv[3][3];
        ColorSpaceMath::invert3x3(w2s.m, inv);
        for (int i = 0; i < 3; ++i)
            for (int j = 0; j < 3; ++j) {
                k.toPP[i][j] = to[i][j];
                k.fromPP[i][j] = from[i][j];
                k.w2s[i][j] = w2s.m[i][j];
                k.s2w[i][j] = inv[i][j];
            }
        return k;
    }();
    return s;
}

double Median(std::vector<double> v)
{
    if (v.empty()) return 0.0;
    const size_t mid = v.size() / 2;
    std::nth_element(v.begin(), v.begin() + mid, v.end());
    return v[mid];
}

/* ---------------------------------------------------------------- the tone curve */

/*
    THE CURVE IS FITTED IN THE ENCODED DOMAIN: g(enc(x)) = enc(y), piecewise linear on
    kKnots knots, g(0) = 0 and g(1) = 1 held. Encoded error is close to perceptual, and
    knots even in the encoded domain put most of them in the shadows, where camera
    curves bend hardest. Only blocks whose camera value is below Winnow's knee (display
    0.60, CameraCurve::kKneeY) inform it: above the knee Winnow's roll-off replaces the
    profile's curve whatever it says, so that part is only a continuation to (1, 1).
    Smoothness: second differences (camjpeg.py fit_curve's term, scaled to the knot
    count); a faint pull toward the identity where no block lands.
*/
constexpr int kKnots = 25;

struct EncCurve {
    double g[kKnots];

    double at(double a) const {
        if (a <= 0.0) return 0.0;
        if (a >= 1.0) return 1.0;
        const double t = a * (kKnots - 1);
        const int i = std::min(int(t), kKnots - 2);
        const double f = t - i;
        return g[i] * (1.0 - f) + g[i + 1] * f;
    }
    double slope(double a) const {
        const double t = std::clamp(a, 0.0, 1.0) * (kKnots - 1);
        const int i = std::min(int(t), kKnots - 2);
        return (g[i + 1] - g[i]) * (kKnots - 1);
    }
};

/* Solve the dense n x n system A x = b in place (Gaussian elimination, partial pivot). */
bool SolveDense(std::vector<double> &A, std::vector<double> &b, int n)
{
    for (int c = 0; c < n; ++c) {
        int piv = c;
        for (int r = c + 1; r < n; ++r)
            if (std::fabs(A[size_t(r) * n + c]) > std::fabs(A[size_t(piv) * n + c])) piv = r;
        if (std::fabs(A[size_t(piv) * n + c]) < 1e-15) return false;
        if (piv != c) {
            for (int k = 0; k < n; ++k) std::swap(A[size_t(c) * n + k], A[size_t(piv) * n + k]);
            std::swap(b[c], b[piv]);
        }
        for (int r = c + 1; r < n; ++r) {
            const double f = A[size_t(r) * n + c] / A[size_t(c) * n + c];
            if (f == 0.0) continue;
            for (int k = c; k < n; ++k) A[size_t(r) * n + k] -= f * A[size_t(c) * n + k];
            b[r] -= f * b[c];
        }
    }
    for (int r = n - 1; r >= 0; --r) {
        double s = b[r];
        for (int k = r + 1; k < n; ++k) s -= A[size_t(r) * n + k] * b[k];
        b[r] = s / A[size_t(r) * n + r];
    }
    return true;
}

EncCurve FitCurve(const std::vector<double> &a, const std::vector<double> &t)
{
    EncCurve out;
    for (int k = 0; k < kKnots; ++k) out.g[k] = double(k) / (kKnots - 1);
    const size_t n = a.size();
    if (n < 20) return out;

    const int K = kKnots;
    std::vector<double> A(size_t(K) * K, 0.0), b(K, 0.0);
    for (size_t s = 0; s < n; ++s) {
        const double u = std::clamp(a[s], 0.0, 1.0) * (K - 1);
        const int i = std::min(int(u), K - 2);
        const double f = u - i;
        const double w0 = 1.0 - f, w1 = f;
        A[size_t(i) * K + i] += w0 * w0;
        A[size_t(i) * K + i + 1] += w0 * w1;
        A[size_t(i + 1) * K + i] += w0 * w1;
        A[size_t(i + 1) * K + i + 1] += w1 * w1;
        b[i] += w0 * t[s];
        b[i + 1] += w1 * t[s];
    }
    const double lam = 0.04 * double(n), rho = 1e-3;
    for (int k = 1; k + 1 < K; ++k) {
        const int idx[3] = {k - 1, k, k + 1};
        const double c[3] = {1.0, -2.0, 1.0};
        for (int p = 0; p < 3; ++p)
            for (int q = 0; q < 3; ++q) A[size_t(idx[p]) * K + idx[q]] += lam * c[p] * c[q];
    }
    for (int k = 0; k < K; ++k) {
        A[size_t(k) * K + k] += rho;
        b[k] += rho * out.g[k];
    }
    /* g(0) = 0 and g(1) = 1 held: move the two ends to the right-hand side and solve for
       the interior. */
    const int m = K - 2;
    std::vector<double> Ai(size_t(m) * m), bi(m);
    for (int r = 0; r < m; ++r) {
        bi[r] = b[r + 1] - A[size_t(r + 1) * K + 0] * 0.0 - A[size_t(r + 1) * K + K - 1] * 1.0;
        for (int c = 0; c < m; ++c) Ai[size_t(r) * m + c] = A[size_t(r + 1) * K + c + 1];
    }
    if (!SolveDense(Ai, bi, m)) return out;
    out.g[0] = 0.0;
    out.g[K - 1] = 1.0;
    for (int k = 0; k < m; ++k) out.g[k + 1] = bi[k];
    /* Monotone, rising, inside 0..1: up from the toe, then down from the top. */
    for (int k = 1; k < K; ++k) out.g[k] = std::max(out.g[k], out.g[k - 1] + 1e-4);
    out.g[K - 1] = 1.0;
    for (int k = K - 2; k >= 0; --k) out.g[k] = std::min(out.g[k], out.g[k + 1] - 1e-4);
    out.g[0] = 0.0;
    return out;
}

/* The encoded curve as ProfileToneCurve pairs (linear, 0..1): dense enough that the
   renderer's linear interpolation between pairs matches the encoded one. */
std::vector<float> CurvePairs(const EncCurve &c)
{
    constexpr int kPairs = 65;
    std::vector<float> xy;
    xy.reserve(kPairs * 2);
    for (int j = 0; j < kPairs; ++j) {
        const double a = double(j) / (kPairs - 1);
        xy.push_back(float(Dec(a)));
        xy.push_back(float(Dec(c.at(a))));
    }
    return xy;
}

/* The curve as the renderer builds it (Winnow's knee and roll-off included), with its
   inverse and slope for taking the camera's blocks back through it. */
struct ToneModel {
    CameraCurve::Curve curve;
    bool ok = false;

    double eval(double v) const { return curve.eval(float(v)); }

    double inverse(double y) const {
        if (!(y > 0.0)) return 0.0;
        const std::vector<float> &l = curve.lut;
        const int K = CameraCurve::kLutSize;
        const double lmin = std::exp2(CameraCurve::kLogMin);
        if (y <= l[0]) return l[0] > 0.0f ? lmin * y / l[0] : 0.0;
        if (y >= l[K]) return std::exp2(CameraCurve::kLogMax);
        int lo = 0, hi = K;
        while (hi - lo > 1) {
            const int mid = (lo + hi) / 2;
            (l[mid] <= y ? lo : hi) = mid;
        }
        const double d = double(l[hi]) - double(l[lo]);
        const double f = d > 1e-12 ? (y - l[lo]) / d : 0.0;
        const double lg = CameraCurve::kLogMin + (CameraCurve::kLogMax - CameraCurve::kLogMin)
                                                     * (lo + f) / K;
        return std::exp2(lg);
    }

    double slope(double x) const {
        x = std::max(x, 1e-4);
        const double k = 1.02;
        return (eval(x * k) - eval(x / k)) / (x * (k - 1.0 / k));
    }

    /* CameraCurve::ApplyRGBTone undone: the largest and smallest channels through the
       inverse, the middle one back at its place between them. */
    void inverseRgbTone(const double in[3], double out[3]) const {
        int hi = 0, lo = 0;
        for (int c = 1; c < 3; ++c) {
            if (in[c] > in[hi]) hi = c;
            if (in[c] < in[lo]) lo = c;
        }
        if (hi == lo) { out[0] = out[1] = out[2] = inverse(in[0]); return; }
        const int mid = 3 - hi - lo;
        const double h = inverse(in[hi]), l = inverse(in[lo]);
        out[hi] = h;
        out[lo] = l;
        const double r = (in[mid] - in[lo]) / (in[hi] - in[lo]);
        out[mid] = l + (h - l) * r;
    }
};

/* ---------------------------------------------------------------- the 3-D table */

/* Where HueSatMap::Apply reads a (hue, sat, value), as eight nodes and weights -- the
   same indexing, so the fit and the renderer agree on what a node means. */
struct Cell {
    int idx[8];
    float w[8];
};

Cell CellOf(double h, double s, double v)
{
    Cell c{};
    const double hf = (h / 360.0) * kHueDivs;
    int h0 = int(std::floor(hf));
    const double hFrac = hf - h0;
    h0 = ((h0 % kHueDivs) + kHueDivs) % kHueDivs;
    const int h1 = (h0 + 1) % kHueDivs;
    const double sf = std::clamp(s, 0.0, 1.0) * (kSatDivs - 1);
    const int s0 = std::min(int(std::floor(sf)), kSatDivs - 2);
    const double sFrac = sf - s0;
    const double vf = std::clamp(v, 0.0, 1.0) * (kValDivs - 1);
    const int v0 = std::min(int(std::floor(vf)), kValDivs - 2);
    const double vFrac = vf - v0;
    int k = 0;
    for (int iv = 0; iv < 2; ++iv)
        for (int ih = 0; ih < 2; ++ih)
            for (int is = 0; is < 2; ++is) {
                const int vi = v0 + iv, hi = ih ? h1 : h0, si = s0 + is;
                c.idx[k] = (vi * kHueDivs + hi) * kSatDivs + si;
                c.w[k] = float((iv ? vFrac : 1.0 - vFrac) * (ih ? hFrac : 1.0 - hFrac) *
                               (is ? sFrac : 1.0 - sFrac));
                ++k;
            }
    return c;
}

struct TableSample {
    Cell cell;
    double target;      // the node value's deviation from identity this block asks for
    double weight;
};

constexpr int kNodes = kHueDivs * kSatDivs * kValDivs;

inline int NodeIndex(int v, int h, int s) { return (v * kHueDivs + h) * kSatDivs + s; }

/*
    One table (hue shift, saturation scale or value scale), as a DEVIATION from identity,
    solved by preconditioned conjugate gradients on the regularized normal equations:

      data      sum of weight * (interpolated deviation - target)^2
      smooth    second differences along every axis (hue wraps), camjpeg.py formfit's
                lambda = 0.02 n, which held out better than the RGB lattice
      ridge     toward identity, 1e-4 n, plus greycard's HOLD where the frames put
                little weight: a node with no support is held at identity as firmly as
                four times an average node's data would pull it
      greys     (value table) the saturation == 0 slice held at identity: the curve owns
                neutral tone, and a table that moved greys would fight it
      flat      (value table) first differences along saturation over the near-grey
                nodes: greycard's "lightness held off chroma" (its section 260), which
                stopped chroma noise in the frames turning into lightness blotches
*/
std::vector<double> SolveTable(const std::vector<TableSample> &samples, bool valueTable)
{
    std::vector<double> x(kNodes, 0.0);
    if (samples.empty()) return x;
    double wsum = 0.0;
    for (const TableSample &s : samples) wsum += s.weight;
    if (!(wsum > 0.0)) return x;
    const double norm = double(samples.size()) / wsum;     // weights to mean 1
    const double n = double(samples.size());

    std::vector<double> support(kNodes, 0.0), rhs(kNodes, 0.0);
    for (const TableSample &s : samples) {
        const double w = s.weight * norm;
        for (int k = 0; k < 8; ++k) {
            support[s.cell.idx[k]] += w * s.cell.w[k];
            rhs[s.cell.idx[k]] += w * s.cell.w[k] * s.target;
        }
    }
    const double lam = 0.02 * n, ridge0 = 1e-4 * n, mbar = n / kNodes;
    const double flat = 0.02 * n;
    std::vector<double> ridge(kNodes, ridge0);
    for (int i = 0; i < kNodes; ++i) {
        const double share = std::max(0.0, 1.0 - support[i] / mbar);
        ridge[i] += 4.0 * mbar * share * share;
    }
    if (valueTable)
        for (int v = 0; v < kValDivs; ++v)
            for (int h = 0; h < kHueDivs; ++h) ridge[NodeIndex(v, h, 0)] += 100.0 * mbar;

    auto apply = [&](const std::vector<double> &in, std::vector<double> &out,
                     std::vector<double> *diag) {
        std::fill(out.begin(), out.end(), 0.0);
        if (diag) std::fill(diag->begin(), diag->end(), 0.0);
        for (const TableSample &s : samples) {
            const double w = s.weight * norm;
            double d = 0.0;
            for (int k = 0; k < 8; ++k) d += s.cell.w[k] * in[s.cell.idx[k]];
            for (int k = 0; k < 8; ++k) {
                out[s.cell.idx[k]] += w * s.cell.w[k] * d;
                if (diag) (*diag)[s.cell.idx[k]] += w * s.cell.w[k] * s.cell.w[k];
            }
        }
        auto second = [&](int p, int c, int q) {
            const double d = in[p] - 2.0 * in[c] + in[q];
            out[p] += lam * d;
            out[c] -= 2.0 * lam * d;
            out[q] += lam * d;
            if (diag) { (*diag)[p] += lam; (*diag)[c] += 4.0 * lam; (*diag)[q] += lam; }
        };
        for (int v = 0; v < kValDivs; ++v)
            for (int h = 0; h < kHueDivs; ++h)
                for (int s = 0; s < kSatDivs; ++s) {
                    const int c = NodeIndex(v, h, s);
                    second(NodeIndex(v, (h + kHueDivs - 1) % kHueDivs, s), c,
                           NodeIndex(v, (h + 1) % kHueDivs, s));
                    if (s > 0 && s + 1 < kSatDivs)
                        second(NodeIndex(v, h, s - 1), c, NodeIndex(v, h, s + 1));
                    if (v > 0 && v + 1 < kValDivs)
                        second(NodeIndex(v - 1, h, s), c, NodeIndex(v + 1, h, s));
                    if (valueTable && s + 1 < kSatDivs && s < 2) {
                        const int q = NodeIndex(v, h, s + 1);
                        const double d = in[q] - in[c];
                        out[q] += flat * d;
                        out[c] -= flat * d;
                        if (diag) { (*diag)[q] += flat; (*diag)[c] += flat; }
                    }
                }
        for (int i = 0; i < kNodes; ++i) {
            out[i] += ridge[i] * in[i];
            if (diag) (*diag)[i] += ridge[i];
        }
    };

    std::vector<double> diag(kNodes), Ap(kNodes), r(rhs), z(kNodes), p(kNodes);
    apply(x, Ap, &diag);                            // x = 0: Ap = 0, fills the diagonal
    for (int i = 0; i < kNodes; ++i) z[i] = r[i] / std::max(diag[i], 1e-12);
    p = z;
    double rz = 0.0, r0 = 0.0;
    for (int i = 0; i < kNodes; ++i) { rz += r[i] * z[i]; r0 += r[i] * r[i]; }
    if (!(r0 > 0.0)) return x;
    for (int it = 0; it < 2000; ++it) {
        apply(p, Ap, nullptr);
        double pAp = 0.0;
        for (int i = 0; i < kNodes; ++i) pAp += p[i] * Ap[i];
        if (!(pAp > 0.0)) break;
        const double alpha = rz / pAp;
        double rr = 0.0;
        for (int i = 0; i < kNodes; ++i) {
            x[i] += alpha * p[i];
            r[i] -= alpha * Ap[i];
            rr += r[i] * r[i];
        }
        if (rr < 1e-14 * r0) break;
        double rzNew = 0.0;
        for (int i = 0; i < kNodes; ++i) {
            z[i] = r[i] / std::max(diag[i], 1e-12);
            rzNew += r[i] * z[i];
        }
        const double beta = rzNew / rz;
        rz = rzNew;
        for (int i = 0; i < kNodes; ++i) p[i] = z[i] + beta * p[i];
    }
    return x;
}

/* ---------------------------------------------------------------- the matrix */

/*
    M in linear ProPhoto, every row summing to 1 (white held: ProPhoto's white is D50,
    which the ForwardMatrix must land a neutral on), a ridge toward identity. Each row
    is e_i + (a, b, -(a + b)): two unknowns a row, solved as a 2x2. The residual is
    weighted to be roughly Oklab: the curve's slope there (pre-curve error becomes
    output error) times the cube-root lightness scale at the camera's output.
*/
void FitMatrix(const std::vector<std::array<double, 3>> &xp,
               const std::vector<std::array<double, 3>> &tp,
               const std::vector<double> &w, double M[3][3])
{
    for (int i = 0; i < 3; ++i)
        for (int j = 0; j < 3; ++j) M[i][j] = i == j ? 1.0 : 0.0;
    const size_t n = xp.size();
    if (n < 20) return;
    const double ridge = 1e-3;
    double wsum = 0.0;
    for (double v : w) wsum += v;
    for (int row = 0; row < 3; ++row) {
        double A00 = 0, A01 = 0, A11 = 0, b0 = 0, b1 = 0;
        for (size_t s = 0; s < n; ++s) {
            const double d0 = xp[s][0] - xp[s][2], d1 = xp[s][1] - xp[s][2];
            const double r = tp[s][row] - xp[s][row];
            A00 += w[s] * d0 * d0;
            A01 += w[s] * d0 * d1;
            A11 += w[s] * d1 * d1;
            b0 += w[s] * d0 * r;
            b1 += w[s] * d1 * r;
        }
        /* |deviation|^2 = a^2 + b^2 + (a + b)^2. */
        A00 += ridge * wsum * 2.0;
        A11 += ridge * wsum * 2.0;
        A01 += ridge * wsum * 1.0;
        const double det = A00 * A11 - A01 * A01;
        if (std::fabs(det) < 1e-18) continue;
        const double a = (A11 * b0 - A01 * b1) / det;
        const double b = (A00 * b1 - A01 * b0) / det;
        M[row][0] += a;
        M[row][1] += b;
        M[row][2] -= a + b;
    }
}

/* ---------------------------------------------------------------- profiles */

Matrix3 FromDcp(const Dcp::Matrix3 &m)
{
    Matrix3 o{};
    for (int i = 0; i < 3; ++i)
        for (int j = 0; j < 3; ++j) o.m[i][j] = m.m[i][j];
    return o;
}

Dcp::Matrix3 ToDcp(const Matrix3 &m)
{
    Dcp::Matrix3 o;
    for (int i = 0; i < 3; ++i)
        for (int j = 0; j < 3; ++j) o.m[i][j] = float(m.m[i][j]);
    return o;
}

bool Inverse(const Matrix3 &m, Matrix3 &out)
{
    double inv[3][3];
    if (!ColorSpaceMath::invert3x3(m.m, inv)) return false;
    for (int i = 0; i < 3; ++i)
        for (int j = 0; j < 3; ++j) out.m[i][j] = inv[i][j];
    return true;
}

/* The camera -> working matrix a profile renders this frame with, white balance
   included, the camera's BaselineExposure not (it cancels between two profiles). */
bool InputMatrix(const Frame &f, const std::shared_ptr<const Dcp::Profile> &p,
                 double out[3][3])
{
    WorkingImage probe;
    probe.cam = f.cam;
    probe.cam.profile = p;
    if (p) CameraProfile::resolveAsShot(*p, probe.cam);
    probe.space = ColorSpaceMath::ColorSpace::CameraNative;
    const EditParams none;
    float m[3][3];
    bool wb = false;
    if (!Develop::InputMatrixUnexposed(probe, &none, m, wb)) return false;
    for (int i = 0; i < 3; ++i)
        for (int j = 0; j < 3; ++j) out[i][j] = m[i][j];
    return true;
}

} // namespace

/* ---------------------------------------------------------------- public */

std::shared_ptr<Dcp::Profile> MakeProfile(const Dcp::Profile &base, const Look &look,
                                          const QString &style)
{
    auto p = std::make_shared<Dcp::Profile>(base);
    p->valid = true;
    p->name = QStringLiteral("Camera Match: ") + style;
    p->calibrationSignature = QLatin1String(kSignature);
    p->copyright = QStringLiteral("Fitted by Winnow from the camera's own JPEGs");
    p->embedPolicy = 0;
    p->lookTable = look.table;
    p->toneCurve = look.curve;
    p->baselineExposureOffset = look.exposureOffset;
    p->hasThirdIlluminant = false;

    /*
        M from ProPhoto into XYZ(D50). ProPhoto's own white (its matrix's row sums) is
        adapted onto the published D50 first, so the composed matrix holds kWhiteD50 --
        the white the no-ForwardMatrix path lands a neutral on -- exactly.
    */
    const Matrix3 pp = CameraProfile::proPhotoToXyz();
    double ppWhite[3];
    for (int i = 0; i < 3; ++i) ppWhite[i] = pp.m[i][0] + pp.m[i][1] + pp.m[i][2];
    const Matrix3 pd = ColorSpaceMath::multiply(
        ColorSpaceMath::adapt(ppWhite, ColorSpaceMath::kWhiteD50), pp);
    Matrix3 pdInv, Mpp{};
    if (!Inverse(pd, pdInv)) return p;
    for (int i = 0; i < 3; ++i)
        for (int j = 0; j < 3; ++j) Mpp.m[i][j] = look.m[i][j];
    const Matrix3 mxyz = ColorSpaceMath::multiply(pd, ColorSpaceMath::multiply(Mpp, pdInv));

    /*
        A FORWARDMATRIX PER ILLUMINANT: the base's own, as the no-ForwardMatrix path
        derives it at that illuminant (CameraProfile::camToWorking): with n the camera
        neutral, ref = inv(AB.CC) n and w = inv(AB.CC.CM) n, that path is
        adapt(w -> D50) . inv(AB.CC.CM), which equals FM . diag(1 / ref) . inv(AB.CC) for
        FM = adapt(w -> D50) . inv(CM) . diag(ref). M goes on the left. Exact at the
        two illuminants; between them the DNG interpolates the FMs rather than the CMs,
        which is the small difference every two-matrix profile has.
    */
    const double ab[3] = {base.analogBalance[0], base.analogBalance[1],
                          base.analogBalance[2]};
    for (int c = 0; c < 2; ++c) {
        Dcp::Calibration &cal = p->cal[c];
        if (!cal.haveColor) continue;
        Dcp::Profile one = base;
        one.cal[0] = base.cal[c];
        one.cal[1] = Dcp::Calibration();
        float k = Dcp::illuminantKelvin(cal.illuminant);
        if (!(k > 0.0f)) k = 5003.0f;
        double n[3];
        if (!CameraProfile::neutralCam(one, k, 0.0f, n)) continue;
        Matrix3 abcc = ColorSpaceMath::kIdentity3;
        for (int i = 0; i < 3; ++i)
            for (int j = 0; j < 3; ++j)
                abcc.m[i][j] = ab[i] * (cal.haveCalibration ? cal.calibration.m[i][j]
                                                            : (i == j ? 1.0 : 0.0));
        Matrix3 invAbcc, invCm, invFull;
        const Matrix3 cm = FromDcp(cal.color);
        if (!Inverse(abcc, invAbcc) || !Inverse(cm, invCm) ||
            !Inverse(ColorSpaceMath::multiply(abcc, cm), invFull))
            continue;
        double ref[3], w[3];
        Mul(invAbcc.m, n, ref);
        Mul(invFull.m, n, w);
        Matrix3 dref = ColorSpaceMath::kIdentity3;
        for (int i = 0; i < 3; ++i) dref.m[i][i] = ref[i];
        const Matrix3 fm = ColorSpaceMath::multiply(
            ColorSpaceMath::adapt(w, ColorSpaceMath::kWhiteD50),
            ColorSpaceMath::multiply(invCm, dref));
        cal.forward = ToDcp(ColorSpaceMath::multiply(mxyz, fm));
        cal.haveForward = true;
    }
    return p;
}

Look LookFromProfile(const Dcp::Profile &p, const double m[3][3])
{
    Look l;
    for (int i = 0; i < 3; ++i)
        for (int j = 0; j < 3; ++j) l.m[i][j] = m[i][j];
    l.curve = p.toneCurve;
    l.table = p.lookTable;
    l.exposureOffset = p.baselineExposureOffset;
    l.mono = !p.lookTable.isEmpty();
    for (size_t i = 1; i < p.lookTable.v.size() && l.mono; i += 3)
        if (p.lookTable.v[i] != 0.0f) l.mono = false;
    return l;
}

namespace {

/*
    One frame's blocks set up for the real render under one profile: the input-matrix
    change and the look are built once, so the exposure search that renders the same
    blocks two dozen times pays for them once.
*/
class BlockRender
{
public:
    bool Prepare(const Frame &f, const std::shared_ptr<const Dcp::Profile> &profile)
    {
        frame = &f;
        n = int(f.blocks.size());
        if (n == 0) return false;
        /* The profile's input matrix against the base's: the blocks were developed
           under the base, and both act on the same camera-native pixels (with the same
           lens vignetting and BaselineExposure in front: scalars, which commute). */
        for (int i = 0; i < 3; ++i)
            for (int j = 0; j < 3; ++j) R[i][j] = i == j ? 1.0 : 0.0;
        if (profile) {
            double mb[3][3], mn[3][3];
            if (!InputMatrix(f, f.base, mb) || !InputMatrix(f, profile, mn)) return false;
            Matrix3 b{}, bi;
            for (int i = 0; i < 3; ++i)
                for (int j = 0; j < 3; ++j) b.m[i][j] = mb[i][j];
            if (!Inverse(b, bi)) return false;
            for (int i = 0; i < 3; ++i)
                for (int j = 0; j < 3; ++j) {
                    R[i][j] = 0.0;
                    for (int k = 0; k < 3; ++k) R[i][j] += mn[i][k] * bi.m[k][j];
                }
        }
        img = WorkingImage();
        img.width = std::min(n, kW);
        img.height = (n + kW - 1) / kW;
        img.rgb.assign(size_t(img.width) * img.height * 3, 0.0f);
        img.space = ColorSpaceMath::kWorking;
        img.sceneReferred = true;
        img.cam = f.cam;
        img.cam.profile = profile;
        if (profile) {
            CameraProfile::resolveAsShot(*profile, img.cam);
            /* Attaches the look (LookTable, offset, curve); the pixels are untouched
               when the profile has no HueSatMap, which a Camera Match profile has not. */
            Develop::ApplyProfileTables(img, EditParams());
        }
        vt = profile ? OutputTransform::ViewTransform::ProfileCurve
                     : OutputTransform::ViewTransform::Filmic;
        return true;
    }

    bool Render(float ev, std::vector<float> &out)
    {
        out.assign(size_t(n) * 3, 0.0f);
        if (!frame || n == 0) return false;
        const double gain = std::exp2(double(ev));
        std::fill(img.rgb.begin(), img.rgb.end(), 0.0f);
        for (int b = 0; b < n; ++b) {
            const Block &bk = frame->blocks[size_t(b)];
            const double x[3] = {bk.x[0] * gain, bk.x[1] * gain, bk.x[2] * gain};
            double y[3];
            Mul(R, x, y);
            for (int c = 0; c < 3; ++c) img.rgb[size_t(b) * 3 + c] = float(y[c]);
        }
        QImage q;
        OutputTransform ot;
        if (!ot.ToImage16(img, q, OutputTransform::Space::sRGB, vt)) return false;
        if (q.format() != QImage::Format_RGBX64 && q.format() != QImage::Format_RGBA64)
            q = q.convertToFormat(QImage::Format_RGBX64);
        for (int b = 0; b < n; ++b) {
            const quint16 *px =
                reinterpret_cast<const quint16 *>(q.constScanLine(b / kW)) +
                size_t(b % kW) * 4;
            for (int c = 0; c < 3; ++c)
                out[size_t(b) * 3 + c] = float(Dec(px[c] / 65535.0));
        }
        return true;
    }

private:
    static constexpr int kW = 256;
    const Frame *frame = nullptr;
    int n = 0;
    double R[3][3] = {{1, 0, 0}, {0, 1, 0}, {0, 0, 1}};
    WorkingImage img;
    OutputTransform::ViewTransform vt = OutputTransform::ViewTransform::Filmic;
};

double MedianL(const std::vector<float> &lin)
{
    std::vector<double> L(lin.size() / 3);
    for (size_t b = 0; b < L.size(); ++b) {
        const double c[3] = {lin[b * 3], lin[b * 3 + 1], lin[b * 3 + 2]};
        double lab[3];
        Oklab(c, lab);
        L[b] = lab[0];
    }
    return Median(L);
}

float SolveExposureWith(const Frame &f, BlockRender &br)
{
    std::vector<float> cam(f.blocks.size() * 3), out;
    for (size_t b = 0; b < f.blocks.size(); ++b)
        for (int c = 0; c < 3; ++c) cam[b * 3 + c] = f.blocks[b].y[c];
    const double target = MedianL(cam);
    auto medianAt = [&](double ev) {
        return br.Render(float(ev), out) ? MedianL(out) : target;
    };
    double lo = -4.0, hi = 4.0;
    if (medianAt(lo) >= target) return float(lo);
    if (medianAt(hi) <= target) return float(hi);
    for (int it = 0; it < 22; ++it) {
        const double mid = 0.5 * (lo + hi);
        (medianAt(mid) < target ? lo : hi) = mid;
    }
    return float(0.5 * (lo + hi));
}

} // namespace

bool RenderBlocks(const Frame &f, const std::shared_ptr<const Dcp::Profile> &profile,
                  float ev, std::vector<float> &out)
{
    BlockRender br;
    if (!br.Prepare(f, profile)) { out.assign(f.blocks.size() * 3, 0.0f); return false; }
    return br.Render(ev, out);
}

float SolveExposure(const Frame &f, const std::shared_ptr<const Dcp::Profile> &profile)
{
    BlockRender br;
    if (!br.Prepare(f, profile)) return 0.0f;
    return SolveExposureWith(f, br);
}

std::vector<FrameScore> Score(const std::vector<Frame> &frames,
                              const std::shared_ptr<const Dcp::Profile> &profile)
{
    /* One score per frame, in order, so callers can index by frame; a frame that cannot
       be rendered scores NaN and the means skip it. */
    std::vector<FrameScore> out;
    std::vector<float> r;
    for (const Frame &f : frames) {
        FrameScore s;
        s.path = f.path;
        s.dE = s.dC = s.dL = std::nan("");
        BlockRender br;
        if (br.Prepare(f, profile)) {
            s.ev = SolveExposureWith(f, br);
            if (br.Render(s.ev, r)) {
                double sE = 0.0, sC = 0.0, sL = 0.0;
                for (size_t b = 0; b < f.blocks.size(); ++b) {
                    const double y[3] = {f.blocks[b].y[0], f.blocks[b].y[1],
                                         f.blocks[b].y[2]};
                    const double w[3] = {r[b * 3], r[b * 3 + 1], r[b * 3 + 2]};
                    double ly[3], lw[3];
                    Oklab(y, ly);
                    Oklab(w, lw);
                    const double d0 = lw[0] - ly[0], d1 = lw[1] - ly[1], d2 = lw[2] - ly[2];
                    sE += std::sqrt(d0 * d0 + d1 * d1 + d2 * d2);
                    sC += std::hypot(d1, d2);
                    sL += d0;
                }
                const double nb = double(f.blocks.size());
                s.dE = sE / nb;
                s.dC = sC / nb;
                s.dL = sL / nb;
            }
        }
        out.push_back(s);
    }
    return out;
}

double MeanDE(const std::vector<FrameScore> &s)
{
    double t = 0.0;
    int k = 0;
    for (const FrameScore &f : s)
        if (std::isfinite(f.dE)) { t += f.dE; ++k; }
    return k ? t / k : 0.0;
}

double MeanDC(const std::vector<FrameScore> &s)
{
    double t = 0.0;
    int k = 0;
    for (const FrameScore &f : s)
        if (std::isfinite(f.dC)) { t += f.dC; ++k; }
    return k ? t / k : 0.0;
}

bool DetectMono(const std::vector<Frame> &frames)
{
    /* greycard_match::mono's test: the camera's blocks grey at the 99th percentile of
       chroma while Winnow's (each block at a common lightness) clearly carry color. */
    const Spaces &sp = spaces();
    std::vector<double> cc, wc;
    for (const Frame &f : frames)
        for (const Block &b : f.blocks) {
            const double y[3] = {b.y[0], b.y[1], b.y[2]};
            double lab[3];
            Oklab(y, lab);
            cc.push_back(Chroma(lab));
            const double xw[3] = {b.x[0], b.x[1], b.x[2]};
            double xs[3];
            Mul(sp.w2s, xw, xs);
            const double lum = LumSrgb(xs);
            if (!(lum > 1e-6)) continue;
            for (double &v : xs) v *= 0.18 / lum;
            Oklab(xs, lab);
            wc.push_back(Chroma(lab));
        }
    if (cc.size() < 100 || wc.size() < 100) return false;
    std::sort(cc.begin(), cc.end());
    std::sort(wc.begin(), wc.end());
    const double c99 = cc[size_t(double(cc.size() - 1) * 0.99)];
    const double w90 = wc[size_t(double(wc.size() - 1) * 0.90)];
    return c99 < 0.012 && w90 > 0.03;
}

Look FitLook(const std::vector<Frame> &frames, const std::vector<float> &ev, bool mono)
{
    const Spaces &sp = spaces();
    Look look;
    look.mono = mono;

    /* 1. THE CURVE, on the neutrals: Winnow's mean channel against the camera's. */
    std::vector<double> ca, ct;
    for (size_t fi = 0; fi < frames.size(); ++fi) {
        const double g = std::exp2(double(fi < ev.size() ? ev[fi] : 0.0f));
        for (const Block &b : frames[fi].blocks) {
            const double y[3] = {b.y[0], b.y[1], b.y[2]};
            double ly[3];
            Oklab(y, ly);
            if (Chroma(ly) > 0.025) continue;
            double xw[3] = {b.x[0] * g, b.x[1] * g, b.x[2] * g}, xs[3];
            Mul(sp.w2s, xw, xs);
            const double lum = LumSrgb(xs);
            if (!(lum > 1e-5)) continue;
            double xn[3] = {xs[0] * 0.18 / lum, xs[1] * 0.18 / lum, xs[2] * 0.18 / lum};
            double lx[3];
            Oklab(xn, lx);
            if (!mono && Chroma(lx) > 0.035) continue;
            const double u = (xw[0] + xw[1] + xw[2]) / 3.0;
            double yw[3];
            Mul(sp.s2w, y, yw);
            const double t = mono ? LumSrgb(y) : (yw[0] + yw[1] + yw[2]) / 3.0;
            if (!(u > 1e-4) || u >= 1.0 || !(t > 1e-4)) continue;
            if (t >= CameraCurve::kKneeY * 0.98) continue;     // above the knee: roll-off
            ca.push_back(Enc(u));
            ct.push_back(Enc(t));
        }
    }
    const EncCurve enc = FitCurve(ca, ct);
    look.curve = CurvePairs(enc);
    ToneModel tone;
    tone.ok = CameraCurve::BuildFromPairs(look.curve, 1.0f, tone.curve);

    /* 2. The camera's blocks back through the curve: what the matrix and table must
       produce BEFORE it. */
    std::vector<std::array<double, 3>> xp, tp;
    std::vector<double> wm;
    for (size_t fi = 0; fi < frames.size(); ++fi) {
        const double g = std::exp2(double(fi < ev.size() ? ev[fi] : 0.0f));
        for (const Block &b : frames[fi].blocks) {
            const double xw[3] = {b.x[0] * g, b.x[1] * g, b.x[2] * g};
            const double y[3] = {b.y[0], b.y[1], b.y[2]};
            double yw[3], tw[3], a[3], t[3];
            Mul(sp.s2w, y, yw);
            if (tone.ok) tone.inverseRgbTone(yw, tw);
            else for (int c = 0; c < 3; ++c) tw[c] = yw[c];
            Mul(sp.toPP, xw, a);
            Mul(sp.toPP, tw, t);
            if (!(a[0] + a[1] + a[2] > 1e-5)) continue;
            const double pre = (tw[0] + tw[1] + tw[2]) / 3.0;
            const double Y = std::max(LumSrgb(y), 0.005);
            const double s = (tone.ok ? tone.slope(pre) : 1.0) / (3.0 * std::cbrt(Y * Y));
            xp.push_back({a[0], a[1], a[2]});
            tp.push_back({t[0], t[1], t[2]});
            wm.push_back(s * s);
        }
    }

    /* 3. THE MATRIX (identity for a grey set: there is no color to fit it to). */
    if (!mono) FitMatrix(xp, tp, wm, look.m);

    /* 4. THE TABLE, on what the matrix leaves, in the table's own sRGB-encoded HSV. */
    std::vector<TableSample> hueS, satS, valS;
    hueS.reserve(xp.size());
    satS.reserve(xp.size());
    valS.reserve(xp.size());
    for (size_t s = 0; s < xp.size(); ++s) {
        double z[3];
        const double a[3] = {xp[s][0], xp[s][1], xp[s][2]};
        Mul(look.m, a, z);
        float zh, zs, zv, th, ts, tv;
        HueSatMap::ToHsv(HueSatMap::SrgbEncodeExact(float(z[0])),
                         HueSatMap::SrgbEncodeExact(float(z[1])),
                         HueSatMap::SrgbEncodeExact(float(z[2])), zh, zs, zv);
        HueSatMap::ToHsv(HueSatMap::SrgbEncodeExact(float(tp[s][0])),
                         HueSatMap::SrgbEncodeExact(float(tp[s][1])),
                         HueSatMap::SrgbEncodeExact(float(tp[s][2])), th, ts, tv);
        if (!(zv > 1e-3) || !(tv > 1e-3)) continue;
        const Cell cell = CellOf(zh, zs, zv);
        const double gs = std::max(0.05, enc.slope(std::min(double(zv), 1.0)));
        if (mono) {
            /* Grey out: value from the camera's grey (its mean encoded channel). */
            const double grey = (HueSatMap::SrgbEncodeExact(float(tp[s][0])) +
                                 HueSatMap::SrgbEncodeExact(float(tp[s][1])) +
                                 HueSatMap::SrgbEncodeExact(float(tp[s][2]))) / 3.0;
            valS.push_back({cell, grey / zv - 1.0, double(zv) * zv * gs * gs});
            continue;
        }
        valS.push_back({cell, double(tv) / zv - 1.0, double(zv) * zv * gs * gs});
        if (zs > 0.02f) {
            const double c = double(zs) * zv * gs;
            satS.push_back({cell, double(ts) / zs - 1.0, c * c});
            if (ts > 0.02f) {
                double dh = double(th) - zh;
                dh -= 360.0 * std::floor((dh + 180.0) / 360.0);
                const double ch = c * kPi / 180.0;
                hueS.push_back({cell, dh, ch * ch});
            }
        }
    }
    const std::vector<double> dh = mono ? std::vector<double>(kNodes, 0.0)
                                        : SolveTable(hueS, false);
    const std::vector<double> ds = mono ? std::vector<double>(kNodes, -1.0)
                                        : SolveTable(satS, false);
    const std::vector<double> dv = SolveTable(valS, true);

    Dcp::Table3D &t = look.table;
    t.hueDivs = kHueDivs;
    t.satDivs = kSatDivs;
    t.valDivs = kValDivs;
    t.encoding = HueSatMap::kEncodingSrgb;
    t.v.resize(size_t(kNodes) * 3);
    for (int i = 0; i < kNodes; ++i) {
        t.v[size_t(i) * 3 + 0] = float(std::clamp(dh[i], -60.0, 60.0));
        t.v[size_t(i) * 3 + 1] = float(std::clamp(1.0 + ds[i], 0.0, 4.0));
        t.v[size_t(i) * 3 + 2] = float(std::clamp(1.0 + dv[i], 0.25, 4.0));
    }
    /* The saturation == 0 slice exactly identity, as in every real table: a grey cannot
       be given a hue, and its tone is the curve's. A grey set keeps its zero scale. */
    for (int v = 0; v < kValDivs; ++v)
        for (int h = 0; h < kHueDivs; ++h) {
            float *e = &t.v[size_t(NodeIndex(v, h, 0)) * 3];
            e[0] = 0.0f;
            if (!mono) e[1] = 1.0f;
            e[2] = 1.0f;
        }
    return look;
}

namespace {

struct Fitted {
    Look look;
    std::shared_ptr<Dcp::Profile> profile;
};

/*
    Exposure and look together, on one set of frames: the per-frame EV under the base
    (supplied), the group's median as the look's offset, a fit; the EVs again under the
    fitted look (offset + slider) and a refit; then the final fit.
*/
Fitted FitFrames(const std::vector<Frame> &frames, std::vector<float> ev,
                 const QString &style, bool mono, const std::function<bool()> &aborted)
{
    Fitted out;
    auto median = [](const std::vector<float> &v) {
        std::vector<double> d(v.begin(), v.end());
        return float(Median(d));
    };
    float E = median(ev);
    for (int pass = 0; pass < 3; ++pass) {
        out.look = FitLook(frames, ev, mono);
        out.look.exposureOffset = E;
        out.profile = MakeProfile(*frames.front().base, out.look, style);
        if (pass == 2 || (aborted && aborted())) break;
        for (size_t i = 0; i < frames.size(); ++i)
            ev[i] = E + SolveExposure(frames[i], out.profile);
        E = median(ev);
    }
    return out;
}

} // namespace

GroupResult FitGroup(const std::vector<Frame> &frames, const QString &style,
                     const std::function<bool()> &aborted,
                     const std::function<void(const QString &)> &stage)
{
    GroupResult res;
    res.frames = int(frames.size());
    if (frames.size() < 2) {
        res.message = QStringLiteral("Too few usable frames to fit.");
        return res;
    }
    for (const Frame &f : frames) {
        res.blocks += int(f.blocks.size());
        if (!f.base) {
            res.message = QStringLiteral("A frame has no Winnow Standard matrix.");
            return res;
        }
    }
    auto stop = [&] { return aborted && aborted(); };
    auto say = [&](const QString &s) { if (stage) stage(s); };

    const bool mono = DetectMono(frames);
    say(QStringLiteral("Scoring Winnow Standard"));
    const std::vector<FrameScore> base = Score(frames, nullptr);
    res.dEWinnow = MeanDE(base);
    res.dCWinnow = MeanDC(base);
    std::vector<float> ev0(frames.size(), 0.0f);
    for (size_t i = 0; i < frames.size() && i < base.size(); ++i) ev0[i] = base[i].ev;
    if (stop()) { res.message = QStringLiteral("Stopped."); return res; }

    /* HELD OUT: frame j is tested in fold j % folds, never fitted on there. */
    const int folds = std::min<int>(5, int(frames.size()));
    res.folds = folds;
    std::vector<FrameScore> held;
    for (int f = 0; f < folds; ++f) {
        say(QString("Held-out fold %1 of %2").arg(f + 1).arg(folds));
        std::vector<Frame> train, test;
        std::vector<float> ev;
        for (size_t j = 0; j < frames.size(); ++j) {
            if (int(j % size_t(folds)) == f) test.push_back(frames[j]);
            else { train.push_back(frames[j]); ev.push_back(ev0[j]); }
        }
        if (train.empty() || test.empty()) continue;
        const Fitted fit = FitFrames(train, ev, style, mono, aborted);
        const std::vector<FrameScore> s = Score(test, fit.profile);
        held.insert(held.end(), s.begin(), s.end());
        if (stop()) { res.message = QStringLiteral("Stopped."); return res; }
    }
    res.dEHeld = MeanDE(held);
    res.dCHeld = MeanDC(held);

    say(QStringLiteral("Fitting on every frame"));
    const Fitted fit = FitFrames(frames, ev0, style, mono, aborted);
    if (stop()) { res.message = QStringLiteral("Stopped."); return res; }
    res.look = fit.look;
    res.profile = fit.profile;
    res.perFrame = Score(frames, fit.profile);
    res.dEFit = MeanDE(res.perFrame);
    res.dCFit = MeanDC(res.perFrame);

    /* THE RADIAL TERM, measured and never fitted (plan 4.1.1 step 6): the Oklab L the
       look leaves, regressed on radius squared; reported at the corner (r^2 = 0.5).
       Vignetting the camera corrected differently from the lens profile shows here. */
    double s1 = 0, sx = 0, sy = 0, sxx = 0, sxy = 0;
    std::vector<float> r;
    for (size_t i = 0; i < frames.size() && i < res.perFrame.size(); ++i) {
        if (!RenderBlocks(frames[i], fit.profile, res.perFrame[i].ev, r)) continue;
        for (size_t b = 0; b < frames[i].blocks.size(); ++b) {
            const Block &bk = frames[i].blocks[b];
            const double y[3] = {bk.y[0], bk.y[1], bk.y[2]};
            const double w[3] = {r[b * 3], r[b * 3 + 1], r[b * 3 + 2]};
            double ly[3], lw[3];
            Oklab(y, ly);
            Oklab(w, lw);
            const double x = double(bk.rad) * bk.rad, d = lw[0] - ly[0];
            s1 += 1; sx += x; sy += d; sxx += x * x; sxy += x * d;
        }
    }
    const double den = s1 * sxx - sx * sx;
    if (std::fabs(den) > 1e-12) res.radialDL = 0.5 * (s1 * sxy - sx * sy) / den;

    res.ok = res.profile != nullptr;
    return res;
}

} // namespace CameraMatch
