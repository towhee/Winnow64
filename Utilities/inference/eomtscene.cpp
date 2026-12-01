#include "Utilities/inference/eomtscene.h"
#include "Utilities/inference/inferencesession.h"
#include "Utilities/inference/maskmodelutil.h"
#include "Main/global.h"

#include <algorithm>
#include <cmath>
#include <thread>

/*
    Scene (EoMT), ported from greycard. See the header; the rules are greycard's sky.rs
    (letterbox, queries, label_at, gate) and landscape.rs (Group, measure, gate).
*/

namespace {

/* A group's classes among the model's (landscape.rs Group::classes; People is
   Winnow's). */
const std::vector<uint8_t> &classesOf(EomtScene::Group g)
{
    static const std::vector<uint8_t> water{99, 103, 113};     // river, sea, water-other
    static const std::vector<uint8_t> foliage{116};               // tree-merged
    static const std::vector<uint8_t> mountain{124};              // mountain-merged
    // building-other-merged, house, roof
    static const std::vector<uint8_t> building{129, 91, 101};
    static const std::vector<uint8_t> people{0};                  // person
    switch (g) {
    case EomtScene::Water:    return water;
    case EomtScene::Foliage:  return foliage;
    case EomtScene::Mountain: return mountain;
    case EomtScene::Building: return building;
    default:                  return people;
    }
}

bool inGroup(EomtScene::Group g, uint8_t label)
{
    const auto &c = classesOf(g);
    return std::find(c.begin(), c.end(), label) != c.end();
}

/* The gate's bar on a group's mean class probability (landscape.rs Group::bar). */
float barOf(EomtScene::Group g)
{
    switch (g) {
    case EomtScene::Water:    return 0.85f;
    case EomtScene::Foliage:  return 0.93f;
    case EomtScene::Mountain: return 0.93f;
    case EomtScene::Building: return 0.90f;
    default:                  return 0.90f;        // People: Winnow's, untuned
    }
}

/* A binary erosion by a square of radius r (sky.rs erode, by summed-area table). */
std::vector<uint8_t> erode(const std::vector<uint8_t> &m, int w, int h, int r)
{
    std::vector<uint32_t> s(size_t(w + 1) * (h + 1), 0);
    for (int y = 0; y < h; ++y) {
        uint32_t row = 0;
        for (int x = 0; x < w; ++x) {
            row += m[size_t(y) * w + x];
            s[size_t(y + 1) * (w + 1) + x + 1] = s[size_t(y) * (w + 1) + x + 1] + row;
        }
    }
    std::vector<uint8_t> out(size_t(w) * h, 0);
    for (int y = 0; y < h; ++y) {
        const int y0 = std::max(0, y - r), y1 = std::min(h - 1, y + r);
        for (int x = 0; x < w; ++x) {
            const int x0 = std::max(0, x - r), x1 = std::min(w - 1, x + r);
            const uint32_t n = uint32_t((x1 - x0 + 1) * (y1 - y0 + 1));
            const uint32_t set = s[size_t(y1 + 1) * (w + 1) + x1 + 1]
                               - s[size_t(y0) * (w + 1) + x1 + 1]
                               - s[size_t(y1 + 1) * (w + 1) + x0]
                               + s[size_t(y0) * (w + 1) + x0];
            out[size_t(y) * w + x] = set == n ? 1 : 0;
        }
    }
    return out;
}

/* The share of the frame a confident mask's erosion covers (the gates' core). */
float coreShare(const std::vector<uint8_t> &confident, int w, int h)
{
    const int r = std::max(1, int(std::lround(EomtScene::kCoreErosion * std::max(w, h))));
    const std::vector<uint8_t> e = erode(confident, w, h, r);
    size_t n = 0;
    for (uint8_t v : e) n += v;
    return float(n) / float(std::max<size_t>(1, e.size()));
}

struct Query {
    float sky = 0, any = 0, best = 0;
    uint8_t label = 0;
    bool kept = false, sureSky = false;
    int group = -1;                 // its landscape group, when kept and in one
    float groupP = 0;               // p(group), the group's classes summed
};

std::vector<Query> queries(const std::vector<float> &cls)
{
    using E = EomtScene;
    std::vector<Query> qs(E::kQueries);
    for (int q = 0; q < E::kQueries; ++q) {
        const float *l = cls.data() + size_t(q) * E::kClasses;
        float mx = l[0];
        for (int c = 1; c < E::kClasses; ++c) mx = std::max(mx, l[c]);
        double total = 0.0;
        std::vector<float> p(E::kClasses);
        for (int c = 0; c < E::kClasses; ++c) { p[c] = std::exp(l[c] - mx); total += p[c]; }
        for (int c = 0; c < E::kClasses; ++c) p[c] = float(p[c] / total);
        Query &Q = qs[q];
        int label = 0;
        float best = -1.0f, any = 0.0f;
        for (int c = 0; c < E::kClasses - 1; ++c) {        // "no object" left out
            any += p[c];
            if (p[c] > best) { best = p[c]; label = c; }
        }
        Q.sky = p[E::kSkyClass];
        Q.any = any;
        Q.best = best;
        Q.kept = best >= E::kKeep;
        Q.sureSky = Q.kept && label == E::kSkyClass && best >= E::kSure;
        Q.label = (label == E::kSkyClass && !Q.sureSky) ? E::kDoubt : uint8_t(label);
        if (Q.kept)
            for (int g = 0; g < E::GroupCount; ++g)
                if (inGroup(E::Group(g), uint8_t(label))) {
                    Q.group = g;
                    for (uint8_t c : classesOf(E::Group(g))) Q.groupP += p[c];
                    break;
                }
    }
    return qs;
}

} // namespace

EomtScene::EomtScene(const QString &onnxPath)
{
    if (G::isLogger) G::log("EomtScene::EomtScene", onnxPath);
    session = std::make_unique<InferenceSession>(onnxPath, InferenceDevice::CPU);
}

EomtScene::~EomtScene() = default;

bool EomtScene::isLoaded() const { return session && session->IsLoaded(); }

bool EomtScene::run(const QImage &image, Labels &out)
{
    if (G::isLogger) G::log("EomtScene::run");
    if (!isLoaded() || image.isNull()) return false;

    /* 1. Letterbox. */
    const cv::Mat rgb = MaskModelUtil::rgb8(image);
    const int W = rgb.cols, H = rgb.rows, L = std::max(1, std::max(W, H));
    const double s = double(kSize) / L;
    const int cw = std::clamp(int(std::lround(W * s)), 1, kSize);
    const int ch = std::clamp(int(std::lround(H * s)), 1, kSize);
    cv::Mat small;
    cv::resize(rgb, small, cv::Size(cw, ch), 0, 0, cv::INTER_AREA);
    Tensor in;
    in.shape = {1, 3, kSize, kSize};
    in.data.assign(size_t(3) * kSize * kSize, 0.0f);
    const size_t n = size_t(kSize) * kSize;
    for (int c = 0; c < 3; ++c) {
        const float pad = -MaskModelUtil::kImagenetMean[c] / MaskModelUtil::kImagenetStd[c];
        std::fill(in.data.begin() + c * n, in.data.begin() + (c + 1) * n, pad);
    }
    for (int y = 0; y < ch; ++y) {
        const uchar *p = small.ptr<uchar>(y);
        for (int x = 0; x < cw; ++x)
            for (int c = 0; c < 3; ++c)
                in.data[c * n + size_t(y) * kSize + x] =
                    (p[x * 3 + c] / 255.0f - MaskModelUtil::kImagenetMean[c])
                    / MaskModelUtil::kImagenetStd[c];
    }

    /* 2. The model. */
    std::vector<Tensor> o;
    if (!session->Run({"pixel_values"}, {in},
                      {"class_queries_logits", "masks_queries_logits"}, o) || o.size() != 2)
        return false;
    if (o[0].data.size() != size_t(kQueries) * kClasses
        || o[1].data.size() != size_t(kQueries) * kMaskSide * kMaskSide) {
        G::issueDedup("Warning", "EoMT answered the wrong shapes", "EomtScene::run");
        return false;
    }
    for (const Tensor &t : o)
        for (float v : t.data)
            if (!std::isfinite(v)) {
                G::issueDedup("Warning", "EoMT answered values that are not finite",
                              "EomtScene::run");
                return false;
            }

    /* 3-4. Label at kWork on the long side. */
    const double ws = std::min(1.0, double(kWork) / L);
    const int ww = std::max(1, int(std::lround(W * ws)));
    const int wh = std::max(1, int(std::lround(H * ws)));
    label(o[0].data, o[1].data, cw, ch, ww, wh, out);
    return out.valid();
}

void EomtScene::label(const std::vector<float> &cls, const std::vector<float> &masks,
                      int contentW, int contentH, int w, int h, Labels &out)
{
    const std::vector<Query> qs = queries(cls);
    out = Labels();
    out.w = w;
    out.h = h;
    for (const Query &q : qs)
        if (q.kept && (q.label == kSkyClass || q.label == kDoubt))
            out.sure = std::max(out.sure, q.best);

    const float side = float(kMaskSide) / float(kSize);
    const int mw = std::clamp(int(std::lround(contentW * side)), 1, kMaskSide);
    const int mh = std::clamp(int(std::lround(contentH * side)), 1, kMaskSide);
    struct Tap { int a, b; float t; };
    auto axis = [](int from, int to) {
        std::vector<Tap> v(to);
        const float s = float(from) / float(to);
        for (int o = 0; o < to; ++o) {
            const float f = std::max(0.0f, (o + 0.5f) * s - 0.5f);
            const int a = std::min(int(f), from - 1);
            v[o] = {a, std::min(a + 1, from - 1), f - a};
        }
        return v;
    };
    const std::vector<Tap> xs = axis(mw, w), ys = axis(mh, h);

    const size_t N = size_t(w) * h;
    out.labels.assign(N, kUnlabeled);
    out.win.assign(N, 0.0f);
    out.sky.assign(N, 0.0f);
    out.skyKept.assign(N, 0.0f);
    for (auto &g : out.groups) g.assign(N, 0.0f);

    /* Rows are independent: each is the sum over the 200 queries at that row. */
    const int nThreads = std::max(1, std::min(16, int(std::thread::hardware_concurrency())));
    auto rowsFrom = [&](int y0, int y1) {
        std::vector<float> num(w), den(w), denKept(w), best(w), winM(w);
        std::vector<int> winQ(w);
        std::vector<std::vector<float>> gnum(GroupCount, std::vector<float>(w));
        for (int y = y0; y < y1; ++y) {
            std::fill(num.begin(), num.end(), 0.0f);
            std::fill(den.begin(), den.end(), 0.0f);
            std::fill(denKept.begin(), denKept.end(), 0.0f);
            std::fill(best.begin(), best.end(), -1e30f);
            std::fill(winM.begin(), winM.end(), 0.0f);
            std::fill(winQ.begin(), winQ.end(), -1);
            for (auto &g : gnum) std::fill(g.begin(), g.end(), 0.0f);
            const Tap ty = ys[y];
            for (int q = 0; q < kQueries; ++q) {
                const Query &Q = qs[q];
                const float *plane = masks.data() + size_t(q) * kMaskSide * kMaskSide;
                const float *r0 = plane + size_t(ty.a) * kMaskSide;
                const float *r1 = plane + size_t(ty.b) * kMaskSide;
                for (int x = 0; x < w; ++x) {
                    const Tap tx = xs[x];
                    const float top = r0[tx.a] + (r0[tx.b] - r0[tx.a]) * tx.t;
                    const float bot = r1[tx.a] + (r1[tx.b] - r1[tx.a]) * tx.t;
                    const float m = MaskModelUtil::sigmoid(top + (bot - top) * ty.t);
                    if (Q.sureSky) num[x] += Q.sky * m;
                    den[x] += Q.any * m;
                    if (Q.kept) {
                        denKept[x] += Q.any * m;
                        if (Q.group >= 0) gnum[Q.group][x] += Q.groupP * m;
                        const float p = Q.best * m;
                        if (p > best[x]) { best[x] = p; winM[x] = m; winQ[x] = q; }
                    }
                }
            }
            for (int x = 0; x < w; ++x) {
                const size_t i = size_t(y) * w + x;
                out.sky[i]     = std::clamp(num[x] / std::max(den[x], 1e-6f), 0.0f, 1.0f);
                out.skyKept[i] = std::clamp(num[x] / std::max(denKept[x], 1e-6f), 0.0f, 1.0f);
                for (int g = 0; g < GroupCount; ++g)
                    out.groups[g][i] =
                        std::clamp(gnum[g][x] / std::max(denKept[x], 1e-6f), 0.0f, 1.0f);
                if (winQ[x] >= 0 && winM[x] >= 0.5f) {
                    out.labels[i] = qs[winQ[x]].label;
                    out.win[i] = qs[winQ[x]].best;
                }
            }
        }
    };
    std::vector<std::thread> pool;
    const int band = (h + nThreads - 1) / nThreads;
    for (int t = 0; t < nThreads; ++t) {
        const int y0 = t * band, y1 = std::min(h, y0 + band);
        if (y0 < y1) pool.emplace_back(rowsFrom, y0, y1);
    }
    for (std::thread &t : pool) t.join();
}

EomtScene::Gate EomtScene::skyGate(const Labels &l)
{
    Gate g;
    if (!l.valid()) { g.why = "no labels"; return g; }
    const int w = l.w, h = l.h;
    const int r = std::max(1, int(std::lround(kCoreErosion * std::max(w, h))));
    size_t area = 0;
    std::vector<uint8_t> confident(l.labels.size());
    for (size_t i = 0; i < l.labels.size(); ++i) {
        const bool sky = l.labels[i] == kSkyClass;
        area += sky;
        confident[i] = (sky && l.skyKept[i] > kConfident) ? 1 : 0;
    }
    g.area = float(area) / float(l.labels.size());
    g.mean = l.sure;
    g.core = coreShare(confident, w, h);
    if (l.sure < kSure) {
        g.why = l.sure <= 0.0f ? QString("the model calls nothing sky")
                               : QString("the model is only %1% sure of its sky")
                                     .arg(double(l.sure) * 100.0, 0, 'f', 1);
        return g;
    }
    if (g.core < kMinCore) {
        g.why = QString("too little the model is sure is sky (%1% of the frame)")
                    .arg(double(g.core) * 100.0, 0, 'f', 2);
        return g;
    }
    if (g.area < kMinArea) {
        g.why = QString("only %1% labeled sky").arg(double(g.area) * 100.0, 0, 'f', 2);
        return g;
    }
    bool touches = false;
    for (int y = 0; y < h && !touches; ++y)
        for (int x = 0; x < w; ++x)
            if (l.labels[size_t(y) * w + x] == kSkyClass && (y < r || x < r || x + r >= w)) {
                touches = true;
                break;
            }
    if (!touches) { g.why = "the sky touches no edge of the frame"; return g; }
    g.ok = true;
    return g;
}

EomtScene::Gate EomtScene::groupGate(const Labels &l, Group grp)
{
    Gate g;
    if (!l.valid()) { g.why = "no labels"; return g; }
    const char *name = groupName(grp);
    size_t count = 0;
    double sum = 0.0;
    std::vector<uint8_t> confident(l.labels.size(), 0);
    for (size_t i = 0; i < l.labels.size(); ++i) {
        if (!inGroup(grp, l.labels[i])) continue;
        ++count;
        sum += l.win[i];
        confident[i] = l.groups[grp][i] > kConfident ? 1 : 0;
    }
    if (count == 0) { g.why = QString("the model calls nothing %1").arg(name); return g; }
    g.area = float(count) / float(l.labels.size());
    g.mean = float(sum / double(count));
    g.core = coreShare(confident, l.w, l.h);
    if (g.mean < barOf(grp)) {
        g.why = QString("the model is only %1% sure of its %2")
                    .arg(double(g.mean) * 100.0, 0, 'f', 1).arg(name);
        return g;
    }
    if (g.core < kMinCore) {
        g.why = QString("too little the model is sure is %1 (%2% of the frame)")
                    .arg(name).arg(double(g.core) * 100.0, 0, 'f', 2);
        return g;
    }
    g.ok = true;
    return g;
}

std::vector<float> EomtScene::skyOutline(const Labels &l)
{
    std::vector<float> m(l.labels.size());
    for (size_t i = 0; i < m.size(); ++i) m[i] = l.labels[i] == kSkyClass ? 1.0f : 0.0f;
    return m;
}

std::vector<float> EomtScene::groupOutline(const Labels &l, Group g)
{
    std::vector<float> m(l.labels.size());
    for (size_t i = 0; i < m.size(); ++i) m[i] = inGroup(g, l.labels[i]) ? 1.0f : 0.0f;
    return m;
}

const char *EomtScene::groupName(Group g)
{
    switch (g) {
    case Water:    return "water";
    case Foliage:  return "foliage";
    case Mountain: return "mountain";
    case Building: return "building";
    case People:   return "people";
    default:       return "";
    }
}

bool EomtScene::groupOfName(const QString &name, Group &g)
{
    for (int i = 0; i < GroupCount; ++i)
        if (name == QLatin1String(groupName(Group(i)))) { g = Group(i); return true; }
    return false;
}
