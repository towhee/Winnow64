#include <QtTest>
#include <algorithm>
#include <cmath>
#include <vector>

#include "Develop/colorspace.h"
#include "Develop/gamutop.h"
#include "Develop/greycard.h"
#include "Develop/outputtransform.h"
#include "Develop/workingimage.h"
#include "Main/global.h"

/*
    GREYCARD TRIAL C3, the Oklab gamut op (Develop/gamutop.h). The properties greycard's
    own tests hold its op to (greycard-render/src/gamut/tests.rs), with greycard's bounds,
    run on the port -- so a slip in the port shows as greycard's own test failing -- plus
    the integration: the op is absent unless the trial is active, and with it on a color
    inside the output and under the knees renders exactly as before.

    Working space Rec.2020 (ColorSpaceMath::kWorking, greycard's too); outputs sRGB, P3
    and Adobe RGB, as greycard tests them.
*/
using ColorSpaceMath::ColorSpace;
using GamutOp::M3;
using GamutOp::Op;
using GamutOp::Params;

namespace {

const ColorSpace kOutputs[3] = {ColorSpace::LinearSRGB, ColorSpace::LinearP3,
                                ColorSpace::LinearAdobeRGB};

M3 ToOut(ColorSpace s)
{
    M3 m{};
    ColorSpaceMath::matrixF(ColorSpace::LinearRec2020, s, m.m);
    return m;
}

M3 FromOut(ColorSpace s)
{
    M3 m{};
    ColorSpaceMath::matrixF(s, ColorSpace::LinearRec2020, m.m);
    return m;
}

void Mul(const M3 &m, const float c[3], float o[3])
{
    for (int r = 0; r < 3; ++r) o[r] = m.m[r][0] * c[0] + m.m[r][1] * c[1] + m.m[r][2] * c[2];
}

/* greycard's fixed xorshift sequence, so the samples are the ones its tests saw. */
std::vector<std::array<float, 3>> Colors(int n, float scale, float offset)
{
    uint32_t s = 0x9e3779b9u;
    auto next = [&]() {
        s ^= s << 13;
        s ^= s >> 17;
        s ^= s << 5;
        return float(s >> 8) / float(1u << 24);
    };
    std::vector<std::array<float, 3>> v(static_cast<size_t>(n));
    for (auto &c : v)
        for (int k = 0; k < 3; ++k) c[k] = next() * scale - offset;
    return v;
}

/* Oklab with a sign-keeping cube root, and L, C, h (degrees), as greycard's tests take
   them. */
void LabSigned(const Op &op, const float c[3], float lab[3])
{
    op.Lab(c, lab);         // the op's own holds cones at 0; the tests' colors are inside
}

void Lch(const float lab[3], float o[3])
{
    o[0] = lab[0];
    o[1] = std::hypot(lab[1], lab[2]);
    float h = std::atan2(lab[2], lab[1]) * 180.0f / float(M_PI);
    o[2] = h < 0.0f ? h + 360.0f : h;
}

float Wrap(float d)
{
    float x = std::fmod(d + 180.0f, 360.0f);
    if (x < 0.0f) x += 360.0f;
    return x - 180.0f;
}

Op MakeOp(ColorSpace s, const Params &p = Params::Scene())
{
    Op op;
    const bool ok = op.Init(ToOut(s), ColorSpace::LinearRec2020, p);
    Q_ASSERT(ok);
    Q_UNUSED(ok)
    return op;
}

} // namespace

class TstGamutOp : public QObject
{
    Q_OBJECT
private slots:
    void init();
    void cleanup();
    void rollAndBoundCurves();
    void railPutsEveryOutputUnderWhite();
    void railLeavesAColorUnderItsKnee();
    void underTheKneesComesBackToTheBit();
    void finalClampMovesLittle();
    void rollHoldsLightnessAndHue();
    void thresholdsOfOneMoveNothingInside();
    void thresholdsOfOneBringAColorToTheEdgeAtItsHue();
    void largestMoveInsideSrgb();
    void absentUnlessTheTrialIsActive();
    void outputStageOnInRangeUnchanged();
private:
    bool savedRory = false;
    G::Greycard savedGreycard;
};

void TstGamutOp::init()
{
    savedRory = G::isRory;
    savedGreycard = G::greycard;
}

void TstGamutOp::cleanup()
{
    G::isRory = savedRory;
    G::greycard = savedGreycard;
    G::Greycard::holdA.store(false);
}

void TstGamutOp::rollAndBoundCurves()
{
    // The identity to the knee, one at the limit, monotone and under one between.
    QCOMPARE(GamutOp::RollAt(0.5f, 0.85f, 1.6f), 0.5f);
    QCOMPARE(GamutOp::RollAt(1.6f, 0.85f, 1.6f), 1.0f);
    QCOMPARE(GamutOp::RollAt(3.0f, 0.85f, 1.6f), 1.0f);
    float prev = 0.85f;
    for (float r = 0.86f; r < 1.6f; r += 0.01f) {
        const float v = GamutOp::RollAt(r, 0.85f, 1.6f);
        QVERIFY(v >= prev && v <= 1.0f);
        prev = v;
    }
    QCOMPARE(GamutOp::RollAt(1.3f, 1.0f, 1.0f), 1.0f);      // a knee at one = min(r, 1)
    QCOMPARE(GamutOp::BoundAt(1.0f, 1.1f, 1.2f), 1.0f);
    QVERIFY(GamutOp::BoundAt(50.0f, 1.1f, 1.2f) < 1.2f);
}

void TstGamutOp::railPutsEveryOutputUnderWhite()
{
    /* sRGB's matrix into each output has no negative entry, so the rail, which puts every
       channel under one in sRGB, puts every output's under one too -- to within the
       output's own white: Winnow's Adobe RGB matrix (Develop/colorspace.h) takes D65
       white to B = 1.00023, not 1, where greycard's exact matrices take it to 1. */
    const M3 toSrgb = ToOut(ColorSpace::LinearSRGB);
    for (ColorSpace s : kOutputs) {
        const Op op = MakeOp(s);
        const M3 to = ToOut(s);
        float whiteErr = 0.0f;
        {
            M3 sToOut{};
            ColorSpaceMath::matrixF(ColorSpace::LinearSRGB, s, sToOut.m);
            for (const auto &r : sToOut.m)
                whiteErr = std::max(whiteErr, std::fabs(r[0] + r[1] + r[2] - 1.0f));
        }
        for (const auto &c0 : Colors(20000, 8.0f, 1.0f)) {
            float c[3] = {c0[0], c0[1], c0[2]}, o[3], sr[3];
            op.Rail(c);
            Mul(toSrgb, c, sr);
            Mul(to, c, o);
            for (int k = 0; k < 3; ++k) {
                QVERIFY2(sr[k] <= 1.0f + 1e-4f, "sRGB over white");
                QVERIFY2(o[k] <= 1.0f + 1e-4f + whiteErr, "output over white");
            }
        }
    }
}

void TstGamutOp::railLeavesAColorUnderItsKnee()
{
    const Op op = MakeOp(ColorSpace::LinearSRGB);
    const M3 from = FromOut(ColorSpace::LinearSRGB);
    const ColorSpaceMath::Luma lw = ColorSpaceMath::lumaWeights(ColorSpace::LinearRec2020);
    int seen = 0;
    for (const auto &s : Colors(20000, 1.0f, 0.0f)) {
        float c[3];
        Mul(from, s.data(), c);
        const float y = lw.r * c[0] + lw.g * c[1] + lw.b * c[2];
        bool under = true;
        for (int k = 0; k < 3; ++k) under &= (s[k] - y) / (1.0f - y) < 0.89f;
        if (!under) continue;
        ++seen;
        float r[3] = {c[0], c[1], c[2]};
        QVERIFY(!op.Rail(r));
        QCOMPARE(r[0], c[0]);
        QCOMPARE(r[1], c[1]);
        QCOMPARE(r[2], c[2]);
    }
    QVERIFY(seen > 1000);
}

void TstGamutOp::underTheKneesComesBackToTheBit()
{
    /* The early out is the output matrix and nothing else, and the op with it is the op
       without it, to the bit, under a scene's thresholds and thresholds of one. And the
       early out's share is safe: a color under the roll's knee keeps < 0.12. */
    for (ColorSpace s : kOutputs) {
        const M3 from = FromOut(s), to = ToOut(s);
        for (const Params &p : {Params::Scene(), Params::Edge()}) {
            const Op op = MakeOp(s, p);
            float most = 0.0f;
            auto cs = Colors(40000, 1.0f, 0.0f);
            const auto more = Colors(40000, 2.0f, 0.5f);
            cs.insert(cs.end(), more.begin(), more.end());
            for (const auto &o : cs) {
                float c[3];
                Mul(from, o.data(), c);
                const float lo = std::min({o[0], o[1], o[2]});
                const float hi = std::max({o[0], o[1], o[2]});
                if (op.Reach(c) >= Params::Scene().rollKnee && hi <= 1.0f)
                    most = std::max(most, lo / hi);
                float a[3], b[3];
                op.Unclamped(c, a, true);
                op.Unclamped(c, b, false);
                for (int k = 0; k < 3; ++k)
                    QVERIFY2(std::memcmp(&a[k], &b[k], sizeof(float)) == 0, "early out");
                float r[3] = {c[0], c[1], c[2]};
                if (!op.Rail(r) && lo >= GamutOp::kEarly * hi && hi <= 1.0f) {
                    float m[3];
                    Mul(to, c, m);
                    for (int k = 0; k < 3; ++k) QCOMPARE(a[k], m[k]);
                }
            }
            QVERIFY2(most < 0.12f, qPrintable(QString::number(most)));
        }
    }
}

void TstGamutOp::finalClampMovesLittle()
{
    for (ColorSpace s : kOutputs)
        for (const Params &p : {Params::Scene(), Params::Edge()}) {
            const Op op = MakeOp(s, p);
            for (const auto &c0 : Colors(20000, 2.5f, 0.5f)) {
                float lab[3];
                op.Lab(c0.data(), lab);
                if (lab[0] <= 0.0f) continue;
                float u[3];
                op.Unclamped(c0.data(), u);
                for (int k = 0; k < 3; ++k) {
                    QVERIFY2(-u[k] <= 1e-6f, "under zero after the op");
                    QVERIFY2(u[k] - 1.0f < 0.02f, "over white after the op");
                }
            }
        }
}

void TstGamutOp::rollHoldsLightnessAndHue()
{
    float dl = 0.0f, dh = 0.0f;
    for (ColorSpace s : kOutputs) {
        Params p = Params::Scene();
        p.rail = false;
        p.bound = false;
        const Op op = MakeOp(s, p);
        const M3 from = FromOut(s);
        for (const auto &c : Colors(4000, 1.2f, 0.1f)) {
            const float r = op.Reach(c.data());
            if (!(r >= 0.9f && r < 1.5f) || c[0] > 1.0f || c[1] > 1.0f || c[2] > 1.0f)
                continue;
            float u[3], back[3], la[3], lb[3], a[3], b[3];
            op.Unclamped(c.data(), u);
            Mul(from, u, back);
            LabSigned(op, c.data(), la);
            LabSigned(op, back, lb);
            Lch(la, a);
            Lch(lb, b);
            QVERIFY(b[1] < a[1]);
            dl = std::max(dl, std::fabs(a[0] - b[0]));
            dh = std::max(dh, std::fabs(Wrap(a[2] - b[2])));
        }
    }
    QVERIFY2(dl < 2e-4f && dh < 1.1f, qPrintable(QString("%1 %2").arg(dl).arg(dh)));
}

void TstGamutOp::thresholdsOfOneMoveNothingInside()
{
    /* Same-width output: past the rail it takes thresholds of one. */
    Op same;
    M3 id{};
    for (int i = 0; i < 3; ++i) id.m[i][i] = 1.0f;
    QVERIFY(same.Init(id, ColorSpace::LinearRec2020, Params::Scene()));
    QCOMPARE(same.params().rollKnee, 1.0f);
    QVERIFY(!same.params().bound);
    for (ColorSpace s : kOutputs) {
        const Op edge = MakeOp(s, Params::Edge());
        const M3 from = FromOut(s), to = ToOut(s);
        for (const auto &o : Colors(20000, 1.0f, 0.0f)) {
            float c[3], a[3], m[3];
            Mul(from, o.data(), c);
            edge.Apply(c, a);
            Mul(to, c, m);
            for (int k = 0; k < 3; ++k) QCOMPARE(a[k], std::clamp(m[k], 0.0f, 1.0f));
        }
    }
}

void TstGamutOp::thresholdsOfOneBringAColorToTheEdgeAtItsHue()
{
    float dl = 0.0f, dh = 0.0f, off = 0.0f;
    const ColorSpace s = ColorSpace::LinearSRGB;
    const Op edge = MakeOp(s, Params::Edge());
    const M3 from = FromOut(s), to = ToOut(s);
    for (const auto &c : Colors(4000, 1.0f, 0.0f)) {
        float o[3];
        Mul(to, c.data(), o);
        if ((o[0] >= 0.0f && o[1] >= 0.0f && o[2] >= 0.0f) ||
            o[0] > 0.95f || o[1] > 0.95f || o[2] > 0.95f)
            continue;
        float out[3], back[3], la[3], lb[3], a[3], b[3];
        edge.Apply(c.data(), out);
        off = std::max(off, std::min({out[0], out[1], out[2]}));
        Mul(from, out, back);
        LabSigned(edge, c.data(), la);
        LabSigned(edge, back, lb);
        Lch(la, a);
        Lch(lb, b);
        dl = std::max(dl, std::fabs(a[0] - b[0]));
        if (b[1] > 0.02f) dh = std::max(dh, std::fabs(Wrap(a[2] - b[2])));
    }
    QVERIFY2(dl < 5e-4f && dh < 2.2f && off < 2.5e-3f,
             qPrintable(QString("%1 %2 %3").arg(dl).arg(dh).arg(off)));
}

void TstGamutOp::largestMoveInsideSrgb()
{
    /* Under a scene's thresholds the rail and the roll's knee act inside sRGB by design;
       greycard measured at most 2.32 (Oklab dE x100) and holds it under 2.4. */
    const ColorSpace s = ColorSpace::LinearSRGB;
    const Op op = MakeOp(s);
    const M3 from = FromOut(s);
    float worst = 0.0f;
    for (const auto &o : Colors(400000, 1.0f, 0.0f)) {
        float c[3], out[3], back[3], a[3], b[3];
        Mul(from, o.data(), c);
        op.Apply(c, out);
        Mul(from, out, back);
        op.Lab(c, a);
        op.Lab(back, b);
        const float d = 100.0f * std::sqrt((a[0] - b[0]) * (a[0] - b[0]) +
                                           (a[1] - b[1]) * (a[1] - b[1]) +
                                           (a[2] - b[2]) * (a[2] - b[2]));
        worst = std::max(worst, d);
    }
    QVERIFY2(worst < 2.4f, qPrintable(QString::number(worst)));
}

void TstGamutOp::absentUnlessTheTrialIsActive()
{
    G::greycard.enabled = true;
    G::greycard.gamutOp = true;
    G::isRory = false;
    QVERIFY(!G::greycard.gamutOpActive());
    G::isRory = true;
    QVERIFY(G::greycard.gamutOpActive());
    QVERIFY(G::greycard.key().contains(":gm1"));
    G::greycard.gamutOp = false;
    QVERIFY(!G::greycard.gamutOpActive());
    QVERIFY(!G::greycard.key().contains(":gm1"));
    G::greycard.gamutOp = true;
    G::Greycard::holdA.store(true);
    QVERIFY(!G::greycard.gamutOpActive());
    QVERIFY(G::greycard.key().isEmpty());
    G::Greycard::holdA.store(false);

    QString err;
    bool input = true;
    G::Greycard g;
    QCOMPARE(G::parseToolArg(g, "gc.gamut", "0", err, input), 1);
    QVERIFY(!g.gamutOp);
    QVERIFY(!input);                    // output stage: developrender takes it
    QCOMPARE(G::parseToolArg(g, "gc.gamut", "yes", err, input), -1);
}

void TstGamutOp::outputStageOnInRangeUnchanged()
{
    /* A scene image of muted colors well inside sRGB and under the knees renders the same
       bytes with the trial on as off; a saturated Rec.2020 green does not, and keeps
       more of its hue than the per-channel clamp. */
    WorkingImage img;
    img.width = 64;
    img.height = 2;
    img.white = 1.0f;
    img.sceneReferred = true;
    img.space = ColorSpace::LinearRec2020;
    img.rgb.resize(size_t(img.width) * img.height * 3);
    const M3 from = FromOut(ColorSpace::LinearSRGB);
    for (int x = 0; x < img.width; ++x) {
        const float t = float(x) / img.width;
        const float srgb[3] = {0.10f + 0.10f * t, 0.12f, 0.11f - 0.05f * t};
        float c[3];
        Mul(from, srgb, c);
        for (int k = 0; k < 3; ++k) img.rgb[size_t(x) * 3 + k] = c[k];
        const size_t o = (size_t(img.width) + size_t(x)) * 3;
        img.rgb[o + 0] = 0.02f;
        img.rgb[o + 1] = 0.30f + 0.2f * t;     // Rec.2020 green: far outside sRGB
        img.rgb[o + 2] = 0.02f;
    }
    QImage off, on;
    OutputTransform t;
    G::isRory = true;
    G::greycard.enabled = false;
    QVERIFY(t.ToImage(img, off, OutputTransform::Space::sRGB,
                      OutputTransform::ViewTransform::Filmic));
    G::greycard.enabled = true;
    G::greycard.gamutOp = true;
    QVERIFY(t.ToImage(img, on, OutputTransform::Space::sRGB,
                      OutputTransform::ViewTransform::Filmic));
    for (int x = 0; x < img.width; ++x)
        QCOMPARE(on.pixel(x, 0), off.pixel(x, 0));
    int differ = 0;
    for (int x = 0; x < img.width; ++x) differ += on.pixel(x, 1) != off.pixel(x, 1);
    QVERIFY(differ > img.width / 2);
}

QTEST_GUILESS_MAIN(TstGamutOp)
#include "tst_gamutop.moc"
