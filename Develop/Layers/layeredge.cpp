#include "Develop/Layers/layeredge.h"
#include "Develop/lenscorrect.h"            // forRows
#include <algorithm>
#include <cmath>
#include <vector>

/* See layeredge.h. */

namespace {

/* Fainter than this a pixel's color is too coarse to go by. It is all background. */
constexpr quint16 kFaintest = 4 * 257;

/* What a pixel that is neither clearly subject nor clearly background counts for in the
   two colors: next to nothing beside one that is, but something where there are none (a
   twig thinner than the reach, a cutout with a hard edge). */
constexpr float kLittle = 1e-4f;

float Smooth(float x, float from, float to)
{
    const float t = std::clamp((x - from) / (to - from), 0.0f, 1.0f);
    return t * t * (3.0f - 2.0f * t);
}

float Luminance(const cv::Vec3f &c)         // Rec.2020, as the layer's pixels are
{
    return 0.2627f * c[0] + 0.6780f * c[1] + 0.0593f * c[2];
}

/* 16-bit value -> linear light. */
const std::vector<float> &Linear()
{
    static const std::vector<float> table = [] {
        std::vector<float> t(65536);
        for (int i = 0; i < 65536; ++i) t[size_t(i)] = PixelLayer::decode(i / 65535.0f);
        return t;
    }();
    return table;
}

/* A pixel's own color in linear light. a > 0. */
cv::Vec3f ColorOf(const quint16 *p, const std::vector<float> &linear)
{
    cv::Vec3f c;
    for (int k = 0; k < 3; ++k)
        c[k] = linear[size_t(qMin<quint32>(65535u, (quint32(p[k]) * 65535u + p[3] / 2u) /
                                                       p[3]))];
    return c;
}

/* Something all over the picture that changes slowly: a value for each cell of a few
   pixels, read in between. */
template <int N> class Field
{
public:
    using V = cv::Vec<float, N>;
    Field() = default;
    Field(cv::Mat cells, int cell) : cells(std::move(cells)), cell(cell) {}

    V at(float x, float y) const                        // in the picture's pixels
    {
        const float fx = std::max(0.0f, (x + 0.5f) / cell - 0.5f);
        const float fy = std::max(0.0f, (y + 0.5f) / cell - 0.5f);
        const int x0 = std::min(int(fx), cells.cols - 1), x1 = std::min(x0 + 1, cells.cols - 1);
        const int y0 = std::min(int(fy), cells.rows - 1), y1 = std::min(y0 + 1, cells.rows - 1);
        const float u = std::min(fx - x0, 1.0f), v = std::min(fy - y0, 1.0f);
        const V *a = cells.ptr<V>(y0), *b = cells.ptr<V>(y1);
        return (a[x0] * (1 - u) + a[x1] * u) * (1 - v) + (b[x0] * (1 - u) + b[x1] * u) * v;
    }

    cv::Mat cells;
    int cell = 1;
};

/* A weighted mean around each place: a color, times how sure it is, and how sure it is.
   0 there was nothing to take the mean of, next to 0 only pixels that count for little,
   1 enough that count in full. So in between two places the surer counts for more. */
using Around = Field<4>;

cv::Vec4f Weighed(const cv::Vec3f &c, float w)
{
    return cv::Vec4f(c[0] * w, c[1] * w, c[2] * w, w);
}

Around MeanOf(const cv::Mat &sums, int cell, double sigma)      // color * weight, weight
{
    cv::Mat mean;
    cv::GaussianBlur(sums, mean, cv::Size(0, 0), sigma / cell, sigma / cell,
                     cv::BORDER_CONSTANT);
    const float enough = 8.0f * kLittle * cell * cell;
    LensCorrect::forRows(mean.rows, [&mean, enough](int y) {
        cv::Vec4f *m = mean.ptr<cv::Vec4f>(y);
        for (int x = 0; x < mean.cols; ++x) {
            const float w = m[x][3];
            const float sure = std::clamp(w / enough, 0.01f, 1.0f);
            m[x] = w > 1e-20f ? Weighed(cv::Vec3f(m[x][0], m[x][1], m[x][2]) * (1.0f / w),
                                        sure)
                              : cv::Vec4f(0, 0, 0, 0);
        }
    });
    return Around(mean, cell);
}

/* The two colors at a place. known: how sure they are, 0..1. */
struct Pair {
    cv::Vec3f subject, background;
    float known = 0.0f;
};

/* Where a pixel's color is between the two. */
struct Mix {
    float along;            // 0 the background, 1 the subject; past either end too
    float pure;             // 1 it is a mix of the two, 0 it is another color
};

Mix MixOf(const cv::Vec3f &c, const Pair &p)
{
    const cv::Vec3f D = p.subject - p.background, from = c - p.background;
    const float dd = std::max(D.dot(D), 1e-6f), along = from.dot(D) / dd;
    const cv::Vec3f aside = from - D * along;
    /* Judged by what there is of the subject in it: with little, any color is near the
       background's. */
    const float off = std::sqrt(aside.dot(aside) / dd) / std::clamp(along, 0.2f, 1.0f);
    return {along, 1.0f - Smooth(off, 0.2f, 0.45f)};
}

float Apart(const Pair &p)
{
    const cv::Vec3f D = p.subject - p.background;
    return std::sqrt(D.dot(D));
}

/* The reaches tried, in the full picture's pixels: each twice the one before. */
constexpr int   kReaches = 6;
constexpr float kLeast = 1.5f;
/* In those pixels too: how much of the outline is judged together, how gradually the
   reach changes along it, and how far it goes for the gaps between hairs. */
constexpr float kTogether = 16.0f, kGradual = 8.0f, kHairs = 10.0f;
/* The subject's own lightness: judged this near, and as light as this many times its usual
   variation is still its own. No more than kVaries of the way to the background. */
constexpr float kNear = 8.0f, kOwn = 1.5f, kVaries = 0.12f;
constexpr float kShows = 0.10f;         // this share of background in a band is a rim
constexpr float kGaps = 0.02f;          // this share of a band's pixels, all but sky
/* A hard edge, in the same pixels: how far along the outline the background's color is
   looked for, and how far in the subject is its own. */
constexpr float kAlong = 100.0f;
constexpr int   kOwnReach = 2;          // the reach of 6 pixels
/* A lens's color fringe there: this far in all of it, and none from twice as far. */
constexpr float kFringe = 5.0f;

class Cleaner
{
public:
    Cleaner(const PixelLayer::Bitmap &b, float amount, float scale)
        : b(b), w(b.w), h(b.h), amount(amount), scale(scale), linear(Linear()) {}

    PixelLayer::Bitmap run()
    {
        /* On a halved copy the smallest reaches are less than a pixel. */
        while (first < kReaches - 2 && full(first) * scale < 1.0f) ++first;
        findDepth();
        for (int j = first; j < kReaches; ++j) findColors(j);
        hard = LayerEdge::HardEdged(b);
        if (hard) {
            findFarColor();
            findRim();
        }
        for (int j = first; j < kReaches; ++j) findVariety(j);
        findReach();
        return cleaned();
    }

    /*
        THE LENS'S COLOR FRINGE. A lens puts blue, and some red, a little
        beside green, so the background's blue reaches further into the subject than its
        green: a violet line, which is no mix of the two colors and is left by the cleaning.
        Each channel has its own share of background here, and blue keeps no more than
        green; red neither, where there is too much blue. On the far side of the subject
        the fringe is yellow, and red taken out of that would leave it green.
        Measured from the subject beside it, so a subject that is blue stays so.
        Blue is only ever taken out: a yellow leg under a white belly has less than its
        share, and keeps its color.
    */
    PixelLayer::Bitmap withoutFringe()
    {
        while (first < kReaches - 2 && full(first) * scale < 1.0f) ++first;
        findDepth();
        const int from = std::max(first, kOwnReach);
        findColors(from);
        if (LayerEdge::HardEdged(b)) findFarColor();
        findRim();
        PixelLayer::Bitmap out = b;
        const float in = kFringe * scale;
        LensCorrect::forRows(h, [&](int y) {
            quint16 *o = out.px.data() + size_t(y) * size_t(w) * 4;
            const float *d = depth.ptr<float>(y);
            for (int x = 0; x < w; ++x, o += 4) {
                if (d[x] >= in * 2.0f || o[3] < kFaintest) continue;
                const Pair two = colors(x, y, from);
                if (two.known < 1e-3f) continue;
                const float k = amount * rim.at(x, y)[0] *
                                (1.0f - Smooth(d[x], in, in * 2.0f));
                const cv::Vec3f L = ColorOf(o, linear), D = two.background - two.subject;
                if (k <= 0.0f || std::abs(D[1]) < 0.1f) continue;
                const float green = (L[1] - two.subject[1]) / D[1];
                float fringed = k;
                for (int c : {2, 0}) {
                    if (std::abs(D[c]) < 0.1f) break;
                    /* As much as goes with its green. A pixel with no background in it is
                       a lighter or darker one of the subject's own. */
                    const float with = green > 0.0f
                        ? two.subject[c] + D[c] * green
                        : two.subject[c] * L[1] / std::max(two.subject[1], 1e-4f);
                    fringed *= Smooth((L[c] - with) / std::abs(D[c]), 0.005f, 0.02f);
                    if (fringed <= 0.0f) break;
                    const float to = L[c] + (with - L[c]) * fringed;
                    o[c] = quint16(std::min(PixelLayer::encode(std::clamp(to, 0.0f, 1.0f)) *
                                                o[3] + 0.5f, float(o[3])));
                }
            }
        });
        return out;
    }

private:
    static float full(int j) { return kLeast * float(1 << j); }
    float px(int j) const { return std::max(1.0f, full(j) * scale); }
    const quint16 *row(int y) const { return b.px.data() + size_t(y) * size_t(w) * 4; }

    /* A sum for each cell. add(sum of the cell, pixel, its depth) for every pixel. */
    template <class F> cv::Mat sums(int cell, F add) const
    {
        cv::Mat s((h + cell - 1) / cell, (w + cell - 1) / cell, CV_32FC4);
        LensCorrect::forRows(s.rows, [&](int cy) {
            cv::Vec4f *to = s.ptr<cv::Vec4f>(cy);
            std::fill(to, to + s.cols, cv::Vec4f(0, 0, 0, 0));
            for (int y = cy * cell; y < std::min(h, (cy + 1) * cell); ++y) {
                const quint16 *p = row(y);
                const float *d = depth.ptr<float>(y);
                for (int x = 0; x < w; ++x, p += 4) add(to[x / cell], p, d[x], x, y);
            }
        });
        return s;
    }

    /* How far inside the outline each pixel is. */
    void findDepth()
    {
        cv::Mat inside(h, w, CV_8U);
        LensCorrect::forRows(h, [&](int y) {
            const quint16 *s = row(y);
            uchar *d = inside.ptr<uchar>(y);
            for (int x = 0; x < w; ++x) d[x] = s[size_t(x) * 4 + 3] >= 32768 ? 255 : 0;
        });
        cv::distanceTransform(inside, depth, cv::DIST_L2, cv::DIST_MASK_5);
    }

    /* What the subject and the background look like if the reach is j. */
    void findColors(int j)
    {
        const float r = px(j);
        const int cell = std::max(2, int(r));
        /* Too far in for any pixel that is changed (two reaches) to see it. */
        const float deep = r * 6.0f;
        subject[j] = MeanOf(sums(cell, [&](cv::Vec4f &to, const quint16 *p, float d, int,
                                           int) {
            if (p[3] < kFaintest || d >= deep) return;
            const float a = p[3] / 65535.0f;
            to += Weighed(ColorOf(p, linear),
                          kLittle * a * a * a * a +
                          (a > 0.98f ? Smooth(d, r * 0.6f, r * 1.4f) : 0.0f));
        }), cell, r);
        background[j] = MeanOf(sums(cell, [&](cv::Vec4f &to, const quint16 *p, float d, int,
                                              int) {
            if (p[3] < kFaintest || d >= deep) return;
            const float out = 1.0f - p[3] / 65535.0f;
            to += Weighed(ColorOf(p, linear),
                          kLittle * out * out + Smooth(out, 0.8f, 0.97f));
        }), cell, r);
    }

    /*
        A HARD EDGE has no pixel that is all but background, so what the background looks
        like is read from the rim: of the pixels on the outline, those least like the
        subject further in are nearly pure background. They are looked for a long way
        along it, since in many places none is as pure.
    */
    void findFarColor()
    {
        const int from = std::max(first, kOwnReach);
        const float line = std::max(1.5f, 1.5f * scale);
        const int cell = std::max(2, int(kAlong * scale / 6.0f));
        cv::Mat far = sums(cell, [&](cv::Vec4f &to, const quint16 *p, float d, int x, int y) {
            if (d <= 0.0f || d > line) return;
            const cv::Vec4f s = subject[from].at(x, y);
            if (s[3] < 1e-3f) return;
            const cv::Vec3f c = ColorOf(p, linear);
            const cv::Vec3f off = c - cv::Vec3f(s[0], s[1], s[2]) * (1.0f / s[3]);
            to += Weighed(c, std::pow(off.dot(off), 4.0f));
        });
        cv::GaussianBlur(far, far, cv::Size(0, 0), kAlong * scale / cell,
                         kAlong * scale / cell, cv::BORDER_CONSTANT);
        for (int y = 0; y < far.rows; ++y) {
            cv::Vec4f *m = far.ptr<cv::Vec4f>(y);
            for (int x = 0; x < far.cols; ++x)
                m[x] = m[x][3] > 1e-20f ? m[x] * (1.0f / m[x][3]) : cv::Vec4f(0, 0, 0, 0);
        }
        for (int j = first; j < kReaches; ++j) background[j] = Around(far, cell);
    }

    /* A cutout with no rim has such pixels too, and they are the subject's own. So how
       much of a rim there is at each place counts as well: how much more of the
       background's color there is on the outline than further in. */
    void findRim()
    {
        const int from = std::max(first, kOwnReach);
        const float line = std::max(1.5f, 1.5f * scale);
        const int fine = std::max(2, int(4 * scale));
        auto shareWhere = [&](float d0, float d1) {
            return MeanOf(sums(fine, [&](cv::Vec4f &to, const quint16 *p, float d, int x,
                                         int y) {
                if (d <= d0 || d > d1) return;
                const Pair two = colors(x, y, from);
                if (two.known < 1e-3f) return;
                to += Weighed(cv::Vec3f(1.0f - MixOf(ColorOf(p, linear), two).along, 0, 0),
                              1.0f);
            }), fine, kTogether * scale);
        };
        const float deep = full(from) * scale;
        const Around on = shareWhere(0.0f, line), in = shareWhere(deep, deep * 2.0f);
        cv::Mat much(on.cells.size(), CV_32F);
        for (int y = 0; y < much.rows; ++y)
            for (int x = 0; x < much.cols; ++x) {
                const cv::Vec4f &o = on.cells.at<cv::Vec4f>(y, x);
                const cv::Vec4f &i = in.cells.at<cv::Vec4f>(y, x);
                const float more = o[3] > 0.0f ? o[0] / o[3] - (i[3] > 0.0f ? i[0] / i[3]
                                                                            : 0.0f)
                                               : 0.0f;
                much.at<float>(y, x) = Smooth(more, 0.04f, 0.10f);
            }
        rim = Field<1>(much, fine);
    }

    /* How much the subject's own lightness varies past the reach j. */
    void findVariety(int j)
    {
        const float r = px(j), wide = std::max(r, kNear * scale);
        const int cell = std::max(2, int(wide / 2.0f));
        variety[j] = MeanOf(sums(cell, [&](cv::Vec4f &to, const quint16 *p, float d, int,
                                           int) {
            if (p[3] < 64225 || d < r || d >= r + wide * 2.0f) return;
            const float y = Luminance(ColorOf(p, linear));
            to += Weighed(cv::Vec3f(y, y * y, 0.0f), 1.0f);
        }), cell, wide);
    }

    float varietyAt(float x, float y, int j, float part) const
    {
        const cv::Vec4f v = variety[j].at(x, y) * (1 - part) +
                            variety[j + 1].at(x, y) * part;
        if (v[3] < 1e-3f) return 0.0f;
        const float mean = v[0] / v[3];
        return std::sqrt(std::max(0.0f, v[1] / v[3] - mean * mean));
    }

    /* The colors for a reach between two of those tried: j + part. */
    Pair colors(float x, float y, int j, float part = 0.0f) const
    {
        cv::Vec4f s = subject[j].at(x, y), g = background[j].at(x, y);
        if (part > 0.0f) {
            s = s * (1 - part) + subject[j + 1].at(x, y) * part;
            g = g * (1 - part) + background[j + 1].at(x, y) * part;
        }
        Pair p;
        p.known = std::min(s[3], g[3]);
        if (p.known < 1e-3f) return p;
        p.subject = cv::Vec3f(s[0], s[1], s[2]) * (1.0f / s[3]);
        p.background = cv::Vec3f(g[0], g[1], g[2]) * (1.0f / g[3]);
        return p;
    }

    /* The reach at each place, as the reaches tried are counted: first + 1.5 is half way
       (in octaves) from the second to the third. */
    void findReach()
    {
        const int cell = std::max(2, int(4 * scale));
        const cv::Size size((w + cell - 1) / cell, (h + cell - 1) / cell);
        cv::Mat reaches(size, CV_32F, cv::Scalar(float(first)));
        cv::Mat holds(size, CV_32F, cv::Scalar(1));
        Around before;                                  // the band before's color
        /* A hard edge cuts across feathers and the gaps between them, and the color of
           the background is known all along it: shorter stretches are judged. */
        const float near = hard ? 0.3f : 1.0f;
        const float hairs = std::max(float(first), std::log2(kHairs / kLeast));

        for (int j = first; j + 1 < kReaches; ++j) {
            const float r = px(j);
            const double together = std::max((hard ? 1.0 : 2.0) * r,
                                             double(kTogether * near * scale));
            const Around band = MeanOf(sums(cell, [&](cv::Vec4f &to, const quint16 *p,
                                                      float d, int, int) {
                if (d >= r && d < r * 2.0f) to += Weighed(ColorOf(p, linear), 1.0f);
            }), cell, together);
            const bool gaps = full(j) * 2.0f <= kHairs;
            Around sky;
            if (gaps)
                sky = MeanOf(sums(cell, [&](cv::Vec4f &to, const quint16 *p, float d, int x,
                                            int y) {
                    if (d < r || d >= r * 2.0f) return;
                    const Pair two = colors(x, y, j + 1);
                    if (two.known < 1e-3f) return;
                    /* 0 the subject, 1 the background: from the other end. */
                    const Pair turned{two.background, two.subject, two.known};
                    const Mix m = MixOf(ColorOf(p, linear), turned);
                    to += Weighed(cv::Vec3f(Smooth(m.along, 0.4f, 0.7f) * m.pure, 0, 0),
                                  1.0f);
                }), cell, std::max(double(r), double(kTogether * near * scale)));

            LensCorrect::forRows(size.height, [&](int cy) {
                float *to = reaches.ptr<float>(cy), *hold = holds.ptr<float>(cy);
                const cv::Vec4f *in = band.cells.ptr<cv::Vec4f>(cy);
                const cv::Vec4f *last = j > first ? before.cells.ptr<cv::Vec4f>(cy)
                                                  : nullptr;
                const cv::Vec4f *gap = gaps ? sky.cells.ptr<cv::Vec4f>(cy) : nullptr;
                for (int cx = 0; cx < size.width; ++cx) {
                    const Pair p = colors((cx + 0.5f) * cell - 0.5f,
                                          (cy + 0.5f) * cell - 0.5f, j + 1);
                    const bool usable = p.known > 0.5f && Apart(p) > 0.08f;
                    auto shareIn = [&](const cv::Vec4f &c) {
                        return usable && c[3] > 0.0f
                            ? 1.0f - MixOf(cv::Vec3f(c[0], c[1], c[2]) * (1.0f / c[3]), p).along
                            : 0.0f;
                    };
                    const float share = shareIn(in[cx]);
                    /* Fading? Both bands against the same two colors: each band against
                       its own would hide it on an edge far out of focus. */
                    if (!usable) continue;              // it says nothing either way
                    if (last)
                        hold[cx] *= 1.0f - Smooth(share / std::max(shareIn(last[cx]), 1e-3f),
                                                  0.75f, 1.1f);
                    hold[cx] = std::min(hold[cx], Smooth(share, kShows * 0.6f,
                                                         kShows * 1.4f));
                    to[cx] = std::max(to[cx], first + (j + 1 - first) * hold[cx]);
                    if (!gap) continue;
                    const float open = gap[cx][0] / std::max(gap[cx][3], 1e-3f);
                    to[cx] = std::max(to[cx], first + (hairs - first) *
                                      Smooth(open, kGaps * 0.5f, kGaps * 1.5f));
                }
            });
            before = band;
        }
        fromTheOutline(reaches, cell);
        const double s = std::max(1.0, double(kGradual * near * scale) / cell);
        cv::GaussianBlur(reaches, reaches, cv::Size(0, 0), s, s, cv::BORDER_REPLICATE);
        reach = Field<1>(reaches, cell);
    }

    /* Away from the outline one of the two colors is only guessed at. Each cell takes the
       reach of the outline's nearest. */
    void fromTheOutline(cv::Mat &reaches, int cell) const
    {
        cv::Mat off(reaches.size(), CV_8U, cv::Scalar(255));    // 0 = the outline is in it
        LensCorrect::forRows(off.rows, [&](int cy) {
            uchar *to = off.ptr<uchar>(cy);
            for (int y = cy * cell; y < std::min(h, (cy + 1) * cell); ++y) {
                const float *d = depth.ptr<float>(y);
                for (int x = 0; x < w; ++x)
                    if (d[x] > 0.0f && d[x] < 2.0f) to[x / cell] = 0;
            }
        });
        if (cv::countNonZero(off) == int(off.total())) return;
        cv::Mat dist, label;
        cv::distanceTransform(off, dist, label, cv::DIST_L2, cv::DIST_MASK_5,
                              cv::DIST_LABEL_PIXEL);
        std::vector<float> at(off.total() + 1, 0.0f);
        for (int y = 0; y < off.rows; ++y)
            for (int x = 0; x < off.cols; ++x)
                if (!off.at<uchar>(y, x)) at[label.at<int>(y, x)] = reaches.at<float>(y, x);
        for (int y = 0; y < off.rows; ++y)
            for (int x = 0; x < off.cols; ++x)
                reaches.at<float>(y, x) = at[label.at<int>(y, x)];
    }

    PixelLayer::Bitmap cleaned() const
    {
        PixelLayer::Bitmap out = b;
        const float deepest = px(kReaches - 1) * 2.0f;
        LensCorrect::forRows(h, [&](int y) {
            quint16 *o = out.px.data() + size_t(y) * size_t(w) * 4;
            const float *d = depth.ptr<float>(y);
            for (int x = 0; x < w; ++x, o += 4) {
                if (o[3] == 0 || d[x] >= deepest) continue;
                const float at = std::clamp(reach.at(x, y)[0], float(first),
                                            float(kReaches - 1));
                const float r = std::max(1.0f, kLeast * std::exp2(at) * scale);
                if (d[x] >= r * 2.0f) continue;
                const int j = std::min(int(at), kReaches - 2);
                const Pair two = colors(x, y, j, at - j);
                if (two.known < 1e-3f) continue;
                float k = amount * Smooth(Apart(two), 0.08f, 0.25f) *
                          (1.0f - Smooth(d[x], r, r * 2.0f));
                if (hard) k *= rim.at(x, y)[0];
                if (k <= 0.0f) continue;
                /* How far toward the background the subject's own lightness goes. At the
                   outline itself nothing says a light pixel is the subject's. */
                const float own = kOwn * Smooth(d[x], 0.0f, 3.0f * scale) *
                    std::min(kVaries, std::sqrt(3.0f) * varietyAt(x, y, j, at - j) /
                                      Apart(two));
                clean(o, two, k, own, x, y);
            }
        });
        return out;
    }

    /* The mean color of a pixel and those near it, from the picture as it came. */
    cv::Vec3f colorAround(int x, int y, const cv::Vec3f &own) const
    {
        const int R = std::max(1, int(3.0f * scale + 0.5f));
        cv::Vec4f sum(0, 0, 0, 0);
        for (int yy = std::max(0, y - R); yy <= std::min(h - 1, y + R); ++yy)
            for (int xx = std::max(0, x - R); xx <= std::min(w - 1, x + R); ++xx) {
                const quint16 *p = row(yy) + size_t(xx) * 4;
                if (p[3] >= kFaintest) sum += Weighed(ColorOf(p, linear), p[3] / 65535.0f);
            }
        return sum[3] > 0.0f ? cv::Vec3f(sum[0], sum[1], sum[2]) * (1.0f / sum[3]) : own;
    }

    void clean(quint16 *o, const Pair &two, float k, float own, int x, int y) const
    {
        const float a = o[3] / 65535.0f;
        const cv::Vec3f &S = two.subject, &B = two.background;
        const cv::Vec3f L = o[3] < kFaintest ? B : ColorOf(o, linear);
        const Mix mix = MixOf(L, two);
        /* A stray pixel off the line, among others on it, is noise or a color fringe. */
        const Mix around = MixOf(colorAround(x, y, L), two);
        k *= std::max(mix.pure, around.pure);
        if (k <= 0.0f) return;
        float t = std::clamp(mix.along, 0.0f, 1.0f);

        /* A light pixel is not all background: feathers have light streaks of their own.
           What is taken out is the rim, which is what the pixels around have in common.
           How a pixel differs from them is kept, as far as the subject varies elsewhere.
           One that differs by far more is a gap between hairs, and gets none of this. */
        cv::Vec3f base = S;
        if (own > 0.0f) {
            auto kept = [own](float share, float most) {
                return most * std::tanh(share / most) *
                       (1.0f - Smooth(std::abs(share) / own, 1.0f, 3.0f));
            };
            const float s = 1.0f - t, rim = 1.0f - std::clamp(around.along, 0.0f, 1.0f);
            const float v = std::max(0.0f, kept(rim, own * 0.67f) + kept(s - rim, own));
            base = S + (B - S) * v;
            t = std::min(1.0f, 1.0f - (s - v) / (1.0f - v));
        }

        /* The background taken out. The less of the subject there is in a pixel, the
           more any error in its color grows: then only its lightness is kept, and under a
           third not even that. */
        cv::Vec3f bare = (L - B * (1.0f - t)) * (1.0f / std::max(t, 0.15f));
        for (int c = 0; c < 3; ++c) bare[c] = std::clamp(bare[c], 0.0f, 1.0f);
        const float light = std::clamp(Luminance(bare) / std::max(Luminance(base), 1e-4f),
                                       0.4f, 1.6f);
        const cv::Vec3f hued = base * (1.0f + (light - 1.0f) * Smooth(t, 0.3f, 0.8f));
        const cv::Vec3f clean = hued + (bare - hued) * Smooth(t, 0.85f, 1.0f);

        const cv::Vec3f color = L + (clean - L) * k;
        const float cover = a + (std::min(a, t) - a) * k;
        const quint16 alpha = quint16(std::min(cover * 65535.0f + 0.5f, float(o[3])));
        for (int c = 0; c < 3; ++c) {
            const float v = PixelLayer::encode(std::clamp(color[c], 0.0f, 1.0f));
            o[c] = quint16(std::min(v * alpha + 0.5f, float(alpha)));
        }
        o[3] = alpha;
    }

    const PixelLayer::Bitmap &b;
    const int w, h;
    const float amount, scale;
    const std::vector<float> &linear;
    int first = 0;                      // the smallest reach there is any use in
    cv::Mat depth;
    Around subject[kReaches], background[kReaches], variety[kReaches];
    Field<1> reach;
    bool hard = false;
    Field<1> rim;                       // is there one? 0..1
};

} // namespace

bool LayerEdge::HardEdged(const PixelLayer::Bitmap &b)
{
    if (!b.isValid() || b.opaque) return false;
    /* A soft edge has pixels that are nearly clear all along it. */
    std::vector<size_t> faint(size_t(b.h), 0), line(size_t(b.h), 0);
    LensCorrect::forRows(b.h, [&](int y) {
        const quint16 *p = b.px.data() + size_t(y) * size_t(b.w) * 4 + 3;
        for (int x = 0; x < b.w; ++x, p += 4) {
            if (*p >= kFaintest && *p < 13107) ++faint[size_t(y)];          // a fifth
            if (x && (*p >= 32768) != (p[-4] >= 32768)) ++line[size_t(y)];
        }
    });
    size_t soft = 0, crossed = 0;
    for (size_t y = 0; y < faint.size(); ++y) { soft += faint[y]; crossed += line[y]; }
    return soft * 20 < crossed;
}

PixelLayer::Bitmap LayerEdge::Cleaned(const PixelLayer::Bitmap &b, float amount,
                                      float scale)
{
    if (!b.isValid() || b.opaque || amount <= 0.0f) return b;
    amount = std::min(amount, 1.0f);
    const PixelLayer::Bitmap plain = Cleaner(b, amount, scale).withoutFringe();
    return Cleaner(plain, amount, scale).run();
}
