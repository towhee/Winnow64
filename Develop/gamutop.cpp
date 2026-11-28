#include "Develop/gamutop.h"

#include <algorithm>
#include <cmath>
#include <limits>

/*
    GREYCARD TRIAL C3. Ported from greycard-render/src/gamut.rs (GPL-3.0-or-later,
    Copyright Jess Olmstead); see the header for what the op does and why. Function
    names follow greycard's so the two can be read side by side: roll_at = RollAt,
    reach_along = ReachAlong, and so on.
*/
namespace GamutOp {

namespace {

/* Ottosson's Oklab (2020): linear sRGB to cone space, and the cube-rooted cones to Lab
   and back. Published constants, as greycard-core/src/color.rs holds them. */
constexpr float kSrgbToLms[3][3] = {
    {0.41222147f, 0.53633254f, 0.05144599f},
    {0.2119035f,  0.6806995f,  0.10739696f},
    {0.08830246f, 0.28171884f, 0.6299787f},
};
constexpr float kLmsToLab[3][3] = {
    {0.21045426f,  0.7936178f,  -0.004072047f},
    {1.9779985f,  -2.4285922f,   0.4505937f},
    {0.025904037f, 0.78277177f, -0.80867577f},
};
constexpr float kLabToLms[3][3] = {
    {1.0f,  0.39633778f,  0.21580376f},
    {1.0f, -0.105561346f, -0.06385417f},
    {1.0f, -0.08948418f, -1.2914855f},
};

inline void Apply3(const float m[3][3], const float c[3], float o[3])
{
    const float a = c[0], b = c[1], d = c[2];
    o[0] = m[0][0] * a + m[0][1] * b + m[0][2] * d;
    o[1] = m[1][0] * a + m[1][1] * b + m[1][2] * d;
    o[2] = m[2][0] * a + m[2][1] * b + m[2][2] * d;
}

M3 Mul(const M3 &a, const M3 &b)
{
    M3 o{};
    for (int r = 0; r < 3; ++r)
        for (int c = 0; c < 3; ++c) {
            double s = 0.0;
            for (int k = 0; k < 3; ++k) s += double(a.m[r][k]) * b.m[k][c];
            o.m[r][c] = float(s);
        }
    return o;
}

bool Invert(const M3 &a, M3 &o)
{
    double d[3][3], inv[3][3];
    for (int r = 0; r < 3; ++r)
        for (int c = 0; c < 3; ++c) d[r][c] = a.m[r][c];
    if (!ColorSpaceMath::invert3x3(d, inv)) return false;
    for (int r = 0; r < 3; ++r)
        for (int c = 0; c < 3; ++c) o.m[r][c] = float(inv[r][c]);
    return true;
}

/* roll_at's scale on the power curve for its knee and limit; zero where none. */
float RollScale(float knee, float limit)
{
    if (knee >= 1.0f || limit <= 1.0f + 1e-6f) return 0.0f;
    const float xl = (limit - knee) / (1.0f - knee);
    return xl / std::pow(std::pow(xl, kPower) - 1.0f, 1.0f / kPower);
}

float RollBy(float r, float knee, float limit, float s)
{
    if (r <= knee) return r;
    if (knee >= 1.0f || limit <= 1.0f + 1e-6f) return std::min(r, 1.0f);
    if (r >= limit) return 1.0f;
    const float x = (r - knee) / (1.0f - knee);
    return std::min(1.0f, knee + (1.0f - knee) * x /
                              std::pow(1.0f + std::pow(x / s, kPower), 1.0f / kPower));
}

/* max(v, 0) rounded over w either side of zero, its slope continuous. */
inline float SoftMax0(float v, float w)
{
    if (v <= -w) return 0.0f;
    if (v >= w) return v;
    return (v + w) * (v + w) / (4.0f * w);
}

using Cubic = float[4];

inline float Eval(const Cubic &h, float u)
{
    return ((h[3] * u + h[2]) * u + h[1]) * u + h[0];
}

/* 0, where a cubic turns in (0, len), and len, ascending; returns how many. */
int Turns(const Cubic &h, float len, float cuts[4])
{
    cuts[0] = 0.0f; cuts[1] = cuts[2] = cuts[3] = len;
    int n = 1;
    auto turn = [&](float u) {
        if (u > 0.0f && u < len) cuts[n++] = u;
    };
    const float qa = 3.0f * h[3], qb = 2.0f * h[2], qc = h[1];
    if (qa != 0.0f) {
        const float disc = qb * qb - 4.0f * qa * qc;
        if (disc > 0.0f) {
            const float sg = std::signbit(qb) ? -1.0f : 1.0f;    // Rust's signum
            const float q = -0.5f * (qb + sg * std::sqrt(disc));
            const float r0 = q / qa, r1 = q != 0.0f ? qc / q : 0.0f;
            turn(std::min(r0, r1));
            turn(std::max(r0, r1));
        }
    } else if (qb != 0.0f) {
        turn(-qc / qb);
    }
    cuts[n] = len;
    return n + 1;
}

/* How far the ray is out of the cube at e, counted from t0: past t0 the deepest any
   channel has been under zero between them; short of it the least any one channel has
   been under zero all the way between. Each channel's extremes over a stretch are at
   its ends or where it turns. */
float Depth(const Cubic ch[3], const float cuts[3][4], const int m[3], float t0, float e)
{
    const float a = e >= t0 ? t0 : e, b = e >= t0 ? e : t0;
    float d = -std::numeric_limits<float>::infinity();
    for (int k = 0; k < 3; ++k) {
        float lo = Eval(ch[k], a), hi = Eval(ch[k], b);
        if (lo > hi) std::swap(lo, hi);
        for (int i = 1; i < m[k] - 1; ++i) {
            const float u = cuts[k][i];
            if (u > a && u < b) {
                const float v = Eval(ch[k], u);
                lo = std::min(lo, v);
                hi = std::max(hi, v);
            }
        }
        d = std::max(d, e >= t0 ? -lo : -hi);
    }
    return d;
}

} // namespace

float Params::Onset() const
{
    const float b = bound ? boundOnset : std::numeric_limits<float>::infinity();
    return std::min(std::min(b, rollKnee), 1.0f);
}

float RollAt(float r, float knee, float limit)
{
    if (r <= knee || r >= limit) return RollBy(r, knee, limit, 0.0f);
    return RollBy(r, knee, limit, RollScale(knee, limit));
}

float BoundAt(float r, float a, float b)
{
    if (r <= a) return r;
    const float x = (r - a) / (b - a);
    return a + (b - a) * x / std::pow(1.0f + std::pow(x, kPower), 1.0f / kPower);
}

bool Op::Init(const M3 &out, ColorSpaceMath::ColorSpace working, const Params &params)
{
    using CS = ColorSpaceMath::ColorSpace;
    if (working == CS::CameraNative) return false;
    bool same = true;
    for (int r = 0; r < 3; ++r)
        for (int c = 0; c < 3; ++c)
            if (std::fabs(out.m[r][c] - (r == c ? 1.0f : 0.0f)) >= 1e-5f) same = false;
    p = params;
    if (same) {
        p.bound = false;
        p.rollKnee = p.rollLimit = 1.0f;
    }
    M3 workToSrgb{};
    ColorSpaceMath::matrixF(working, CS::LinearSRGB, workToSrgb.m);
    toSrgb = p.ownTop ? out : workToSrgb;
    if (!Invert(toSrgb, fromSrgb)) return false;
    toOut = out;
    if (!Invert(toOut, fromOut)) return false;
    M3 srgbToLms{};
    for (int r = 0; r < 3; ++r)
        for (int c = 0; c < 3; ++c) srgbToLms.m[r][c] = kSrgbToLms[r][c];
    toLms = Mul(srgbToLms, workToSrgb);
    M3 fromLms{};
    if (!Invert(toLms, fromLms)) return false;
    lmsToOut = Mul(toOut, fromLms);
    const ColorSpaceMath::Luma lw = ColorSpaceMath::lumaWeights(working);
    luma[0] = lw.r; luma[1] = lw.g; luma[2] = lw.b;
    railScale = p.rail ? RollScale(p.railKnee, p.railLimit) : 0.0f;
    rollScale = RollScale(p.rollKnee, p.rollLimit);
    return true;
}

void Op::Apply(const float c[3], float o[3]) const
{
    Unclamped(c, o, true);
    for (int k = 0; k < 3; ++k) o[k] = std::clamp(o[k], 0.0f, 1.0f);
}

float Op::EarlyShare() const
{
    return p.Onset() >= 1.0f ? 0.0f : kEarly;
}

void Op::Ray::At(float t, float o[3]) const
{
    for (int k = 0; k < 3; ++k)
        o[k] = ((p[3][k] * t + p[2][k]) * t + p[1][k]) * t + p[0][k];
}

void Op::MakeRay(const float lab[3], Ray &r) const
{
    float u[3], v[3];
    for (int j = 0; j < 3; ++j) {
        u[j] = kLabToLms[j][0] * lab[0];
        v[j] = kLabToLms[j][1] * lab[1] + kLabToLms[j][2] * lab[2];
    }
    float terms[4][3];
    for (int j = 0; j < 3; ++j) {
        terms[0][j] = u[j] * u[j] * u[j];
        terms[1][j] = 3.0f * u[j] * u[j] * v[j];
        terms[2][j] = 3.0f * u[j] * v[j] * v[j];
        terms[3][j] = v[j] * v[j] * v[j];
    }
    for (int n = 0; n < 4; ++n) Apply3(lmsToOut.m, terms[n], r.p[n]);
}

void Op::Lab(const float c[3], float lab[3]) const
{
    float lms[3];
    Apply3(toLms.m, c, lms);
    for (float &x : lms) x = std::cbrt(std::max(x, 0.0f));
    Apply3(kLmsToLab, lms, lab);
}

float Op::Reach(const float c[3]) const
{
    float lab[3];
    Lab(c, lab);
    Ray ray;
    MakeRay(lab, ray);
    return ReachAlong(ray, lab);
}

/* The reach: the color's chroma over the edge's along its ray, the lower faces alone,
   read out to the onset. The edge is where the ray's depth past the faces, held rising,
   meets a spring to the chord -- where the straight line from grey through the color
   leaves the lower faces -- so no two neighboring colors find it far apart where the ray
   grazes a face (greycard's reach_of has the full argument). */
float Op::ReachAlong(const Ray &ray, const float lab[3]) const
{
    if (!(lab[0] > 0.0f && std::hypot(lab[1], lab[2]) > 1e-7f)) return 0.0f;
    const float span = 1.0f / p.Onset();
    const float grey = ray.p[0][0];
    if (std::isnan(grey) || grey <= 0.0f) return 0.0f;
    float at1[3];
    ray.At(1.0f, at1);
    float chord = std::numeric_limits<float>::infinity();
    for (float v : at1)
        if (v < grey) chord = std::min(chord, grey / (grey - v));
    chord = std::min(chord, span);
    const float t0 = std::min(chord, 1.0f);
    float at[3];
    ray.At(t0, at);
    const float n = std::max(std::max(at[0], at[1]), std::max(at[2], grey));
    Cubic ch[3];
    float cuts[3][4];
    int m[3];
    for (int k = 0; k < 3; ++k) {
        for (int i = 0; i < 4; ++i) ch[k][i] = ray.p[i][k];
        m[k] = Turns(ch[k], span, cuts[k]);
    }
    auto rise = [&](float e) {
        return Depth(ch, cuts, m, t0, e) / n + kSpring * (e - chord);
    };
    if (rise(span) <= 0.0f) return 0.0f;
    float lo = 0.0f, hi = span;
    for (int i = 0; i < kBisect; ++i) {
        const float mid = 0.5f * (lo + hi);
        if (rise(mid) > 0.0f) hi = mid;
        else lo = mid;
    }
    const float edge = 0.5f * (lo + hi);
    return edge >= span ? 0.0f : 1.0f / edge;
}

bool Op::Rail(float c[3]) const
{
    if (!p.rail) return false;
    /* The luminance held a hair under white: a color past the working cube can be that
       bright with a channel far under it. */
    const float y = std::clamp(luma[0] * c[0] + luma[1] * c[1] + luma[2] * c[2],
                               0.0f, 1.0f - 1e-4f);
    const float head = 1.0f - y;
    float r[3];
    Apply3(toSrgb.m, c, r);
    bool moved = false;
    float q = 1.0f;
    float out[3] = {r[0], r[1], r[2]};
    for (int k = 0; k < 3; ++k) {
        const float e = (r[k] - y) / head;
        if (e > p.railKnee) {
            out[k] = y + head * RollBy(e, p.railKnee, p.railLimit, railScale);
            if (r[k] > 0.0f) q = std::min(q, out[k] / r[k]);
            moved = true;
        }
    }
    if (!moved) return false;
    for (float &v : out)
        if (v < 0.0f) v *= q;
    Apply3(fromSrgb.m, out, c);
    return true;
}

void Op::Unclamped(const float in[3], float o[3], bool early) const
{
    /* A color past every number is left to the final clamp. */
    if (!std::isfinite(in[0]) || !std::isfinite(in[1]) || !std::isfinite(in[2])) {
        Apply3(toOut.m, in, o);
        return;
    }
    float c[3] = {in[0], in[1], in[2]};
    const bool railed = Rail(c);
    float oc[3];
    Apply3(toOut.m, c, oc);
    const float lo = std::min(oc[0], std::min(oc[1], oc[2]));
    const float hi = std::max(oc[0], std::max(oc[1], oc[2]));
    /* Most pixels end here: well inside, and under the rail's knee. */
    if (early && !railed && lo >= EarlyShare() * hi && hi <= 1.0f) {
        o[0] = oc[0]; o[1] = oc[1]; o[2] = oc[2];
        return;
    }
    float lab[3];
    Lab(c, lab);
    Ray ray;
    MakeRay(lab, ray);
    float rho = ReachAlong(ray, lab);
    if (p.bound && rho > p.boundOnset) {
        const float q = (BoundAt(rho, p.boundOnset, p.boundLimit) - 1.0f) / (rho - 1.0f);
        const float w = p.soft * std::max(std::max(oc[0], oc[1]), std::max(oc[2], 1e-6f));
        for (float &v : oc)
            v = p.soft > 0.0f ? q * v + (1.0f - q) * SoftMax0(v, w)
                              : (v < 0.0f ? v * q : v);
        Apply3(fromOut.m, oc, c);
        Lab(c, lab);
        MakeRay(lab, ray);
        rho = ReachAlong(ray, lab);
    }
    if (rho > p.rollKnee) {
        float pt[3];
        ray.At(RollBy(rho, p.rollKnee, p.rollLimit, rollScale) / rho, pt);
        /* What the spring leaves past a face goes in to it along the straight line to
           grey: a move as smooth as the color's, not the final clamp's turn of hue. */
        const float grey = ray.p[0][0];
        float back = 1.0f;
        for (float v : pt)
            if (v < 0.0f) back = std::min(back, grey / (grey - v));
        for (int k = 0; k < 3; ++k)
            o[k] = back < 1.0f ? grey + back * (pt[k] - grey) : pt[k];
        return;
    }
    Apply3(toOut.m, c, o);
}

} // namespace GamutOp
