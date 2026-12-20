#include <QtTest>

#include "Utilities/inference/modelfillcache.h"

/*
    The Inpaint cache (Utilities/inference/modelfillcache.h). Pins what makes reusing a
    LaMa fill across develop renders safe: an unchanged input reuses the fill untouched;
    a tone change (exposure, white balance, a curve) maps the cached fill the way the
    context moved; a change that is not a tone change (the content moved) is REFUSED so
    the model runs again; grain-level differences (sharpening, noise reduction) do not
    refuse; and the store stays inside its byte budget, most recent kept.
*/

namespace {

constexpr int N = 512;

/* A textured scene: smooth gradients plus mid-size structure, 8-bit RGB. */
cv::Mat scene()
{
    cv::Mat m(N, N, CV_8UC3);
    for (int y = 0; y < N; ++y) {
        cv::Vec3b *p = m.ptr<cv::Vec3b>(y);
        for (int x = 0; x < N; ++x) {
            const double s = 0.5 + 0.25 * std::sin(x / 9.0) * std::cos(y / 13.0);
            p[x][0] = cv::saturate_cast<uchar>(40 + 150 * s + 0.08 * x);
            p[x][1] = cv::saturate_cast<uchar>(30 + 170 * s + 0.05 * y);
            p[x][2] = cv::saturate_cast<uchar>(60 + 120 * s);
        }
    }
    return m;
}

/* A round hole in the middle, 1 = inpaint. */
cv::Mat hole()
{
    cv::Mat h = cv::Mat::zeros(N, N, CV_32F);
    cv::circle(h, {N / 2, N / 2}, 90, cv::Scalar(1.0), cv::FILLED);
    return h;
}

/* What the model "returned": the input over the kept region, its own content inside. */
cv::Mat fakeModel(const cv::Mat &in, const cv::Mat &h)
{
    cv::Mat m;
    in.convertTo(m, CV_32FC3);
    for (int y = 0; y < N; ++y) {
        cv::Vec3f *p = m.ptr<cv::Vec3f>(y);
        const float *hp = h.ptr<float>(y);
        for (int x = 0; x < N; ++x)
            if (hp[x] > 0.5f) p[x] = cv::Vec3f(70.0f + 0.2f * x, 110.0f, 150.0f - 0.1f * y);
    }
    return m;
}

/* A per-channel tone change: gain then a gamma, like +exposure with a curve. */
float tone(int c, float v)
{
    const float gain[3] = {1.25f, 1.15f, 0.9f};
    return std::clamp(255.0f * std::pow(std::clamp(v * gain[c] / 255.0f, 0.0f, 1.0f),
                                        0.85f), 0.0f, 255.0f);
}

cv::Mat toned(const cv::Mat &in8)
{
    cv::Mat out(in8.size(), CV_8UC3);
    for (int y = 0; y < in8.rows; ++y) {
        const cv::Vec3b *s = in8.ptr<cv::Vec3b>(y);
        cv::Vec3b *d = out.ptr<cv::Vec3b>(y);
        for (int x = 0; x < in8.cols; ++x)
            for (int c = 0; c < 3; ++c)
                d[x][c] = cv::saturate_cast<uchar>(tone(c, s[x][c]));
    }
    return out;
}

} // namespace

class TestModelFillCache : public QObject
{
    Q_OBJECT

private slots:
    void unchangedInputReusesFillUntouched()
    {
        const cv::Mat ref = scene(), h = hole();
        const cv::Mat cached = fakeModel(ref, h);
        cv::Mat m = cached.clone();
        double residual = -1;
        QVERIFY(ModelFillCache::retarget(ref, ref.clone(), h, m, &residual));
        QCOMPARE(residual, 0.0);
        QCOMPARE(cv::norm(m, cached, cv::NORM_INF), 0.0);
    }

    void toneChangeMapsTheFill()
    {
        const cv::Mat ref = scene(), h = hole();
        const cv::Mat cur = toned(ref);
        cv::Mat m = fakeModel(ref, h);
        const cv::Mat before = m.clone();
        double residual = -1;
        QVERIFY(ModelFillCache::retarget(ref, cur, h, m, &residual));
        QVERIFY2(residual < 1.0, qPrintable(QString::number(residual)));

        double worstHole = 0;
        double worstKeep = 0;
        for (int y = 0; y < N; ++y) {
            const cv::Vec3f *mp = m.ptr<cv::Vec3f>(y);
            const cv::Vec3f *bp = before.ptr<cv::Vec3f>(y);
            const cv::Vec3b *cp = cur.ptr<cv::Vec3b>(y);
            const float *hp = h.ptr<float>(y);
            for (int x = 0; x < N; ++x)
                for (int c = 0; c < 3; ++c) {
                    if (hp[x] > 0.5f)
                        worstHole = std::max(worstHole,
                                             double(std::abs(mp[x][c] - tone(c, bp[x][c]))));
                    else
                        worstKeep = std::max(worstKeep, double(std::abs(mp[x][c] - cp[x][c])));
                }
        }
        // the fill moves the way the context did (within rounding of the 8-bit input)
        QVERIFY2(worstHole < 3.0, qPrintable(QString::number(worstHole)));
        // the kept region is the current input, as the model itself composites it
        QCOMPARE(worstKeep, 0.0);
    }

    void movedContentIsRefused()
    {
        const cv::Mat ref = scene(), h = hole();
        cv::Mat cur;
        const double a[6] = {1.0, 0.0, 7.0, 0.0, 1.0, 5.0};       // 7 px right, 5 down
        const cv::Mat shift(2, 3, CV_64F, const_cast<double *>(a));
        cv::warpAffine(ref, cur, shift, ref.size(), cv::INTER_LINEAR, cv::BORDER_REFLECT);
        cv::Mat m = fakeModel(ref, h);
        double residual = -1;
        QVERIFY(!ModelFillCache::retarget(ref, cur, h, m, &residual));
        QVERIFY(residual > ModelFillCache::kMaxResidual);
    }

    void grainChangeIsAccepted()
    {
        const cv::Mat ref = scene(), h = hole();
        cv::Mat noise(ref.size(), CV_32FC3);
        cv::RNG rng(7);
        rng.fill(noise, cv::RNG::NORMAL, 0.0, 3.0);
        cv::Mat refF, curF, cur;
        ref.convertTo(refF, CV_32FC3);
        curF = refF + noise;
        curF.convertTo(cur, CV_8UC3);
        cv::Mat m = fakeModel(ref, h);
        double residual = -1;
        QVERIFY2(ModelFillCache::retarget(ref, cur, h, m, &residual),
                 qPrintable(QString::number(residual)));
    }

    void mismatchedShapesAreRefused()
    {
        const cv::Mat ref = scene(), h = hole();
        cv::Mat halfRef;   // not `small`: <windows.h> #defines it
        cv::resize(ref, halfRef, {N / 2, N / 2});
        cv::Mat m = fakeModel(ref, h);
        QVERIFY(!ModelFillCache::retarget(ref, halfRef, h, m));
    }

    void storeKeepsBudgetMostRecentFirst()
    {
        ModelFillCache::Store store;
        auto make = []() {
            auto e = std::make_shared<ModelFillCache::Entry>();
            e->inN = cv::Mat(N, N, CV_8UC3, cv::Scalar(1, 2, 3));
            e->model = cv::Mat(N, N, CV_32FC3, cv::Scalar(1, 2, 3));
            return e;
        };
        const size_t one = make()->bytes();
        const int fits = int(ModelFillCache::kBudgetBytes / one);
        QVERIFY(fits >= 8);
        for (int i = 0; i < fits + 5; ++i) {
            store.put(QString("k%1").arg(i), make());
            if (i == fits - 1) QVERIFY(store.get("k0"));   // full: touch k0, most recent
        }
        QCOMPARE(int(store.size()), fits);
        QVERIFY(store.get("k0"));                           // kept: recently used
        QVERIFY(!store.get("k1"));                          // evicted: oldest
        QVERIFY(store.get(QString("k%1").arg(fits + 4)));
        store.put("k0", make());                            // replace, not duplicate
        QCOMPARE(int(store.size()), fits);
        store.clear();
        QCOMPARE(int(store.size()), 0);
    }
};

QTEST_GUILESS_MAIN(TestModelFillCache)
#include "tst_modelfillcache.moc"
