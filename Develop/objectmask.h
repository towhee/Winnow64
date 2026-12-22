#ifndef OBJECTMASK_H
#define OBJECTMASK_H

/*
    Shared reference + coverage for the AI "Object Mask" develop tool, used by BOTH the ImageView
    live overlay (preview) and the develop render (mainwindow buildMaskBuffer) so the two are pixel-
    identical. Mirrors SubjectMask::SubjectRef (Develop/subjectmask.h): a small map registered by
    image path and sampled by both sides through the same output-normalized coords. Header-only (all
    inline, no Q_OBJECT), so no build-system entry is needed.

    The coverage is a FIXED alpha produced by the SAM 2 decoder (Utilities/objectmaskpredictor) from
    the user's brush stroke, edge-refined against the photo (shared SegRefine) and stored at the guide
    (~1024) resolution. Unlike the range masks it is NOT re-thresholded on slider ticks; unlike the
    Subject mask it is re-produced whenever the user edits the brush (a new decoder pass, ~40ms), and
    the ObjectRef is re-registered. coverage() bilinearly samples it; Feather is a spatial blur
    (feathered(), Develop/maskfeather.h) and invert is applied at eval time.

    onx/ony are OUTPUT-normalized (0..1 of the oriented image) -- the same space the geometric and
    range tools and buildMaskBuffer's degrees mapping already use, so an object component drops into
    the same per-pixel loop.
*/

#include <vector>
#include <cstdint>
#include <cmath>
#include <algorithm>
#include <memory>
#include "Develop/maskfeather.h"
#include <QHash>
#include <QString>
#include <QJsonArray>
#include <QJsonObject>
#include <QJsonValue>
#include <QMutex>

namespace ObjectMask {

/*
    ---- Perimeter-paint closure + fill ----
    The Object Mask is painted as a PERIMETER: the user traces the object boundary with a
    solid brush (multiple strokes; Alt erases). The strokes accumulate into a perimeter
    coverage raster; this pair of helpers decides whether that boundary encloses a region
    and, if so, returns the filled silhouette (perimeter + interior) handed to SAM 2 as a
    dense prompt. Header-only and shared so the ImageView live overlay (preview) and the
    develop render (parseObjectBrush) compute the SAME closure/fill.

    bridgePx: the cap on the gap-bridging dilation, 0.8% of the FRAME's long edge,
    given in the pixels of whatever raster the closure runs on (`longEdgePx` = the
    frame's long edge in that raster's pixels, which is NOT the raster's own size when it
    covers only the trace -- see Develop/objecttrace.h).
*/
inline int bridgePx(double longEdgePx)
{
    return std::max(1, int(std::round(0.008 * longEdgePx)));
}

/*
    closureParams: the bridge and the minimum enclosed area, scaled to the BRUSH rather
    than to the frame. Frame-scaled values rejected small objects: a hole ~20 px across in
    the 1280 px preview buffer (a lens hood traced while zoomed in) was swallowed whole by
    a 10 px bridge on each side, and was under the 0.08%-of-frame minimum area anyway, so a
    plainly closed ring stayed amber. The gaps the bridge exists for (between separate
    strokes, scallops at dab spacing) scale with the brush, and so does the speck a
    near-closed loop leaves, so both are tied to the radius of the FINEST add stroke:
      bridge  = a quarter of that radius, never more than the frame-relative cap;
      minArea = a disc of half that radius (and at least a few pixels).
    `longEdgePx` is the frame's long edge in raster pixels (brush sizes are a percentage
    of it). `extraSize` (>0) is a stroke not yet in `strokes` (the live one in ImageView).
*/
inline void closureParams(const QJsonArray &strokes, double longEdgePx, double extraSize,
                          int &bridge, double &minAreaPx)
{
    double size = extraSize > 0.0 ? extraSize : 1e9;
    for (const QJsonValue &sv : strokes) {
        const QJsonObject so = sv.toObject();
        if (so.value("erase").toBool(false)) continue;
        const double s = so.value("size").toDouble(20);
        if (s > 0.0) size = std::min(size, s);
    }
    if (size >= 1e9) size = 8.0;                    // no add stroke: the default brush
    const double r = (std::clamp(size, 0.0, 100.0) / 200.0) * longEdgePx;
    bridge = std::clamp(int(std::round(0.25 * r)), 1, bridgePx(longEdgePx));
    minAreaPx = std::max(4.0, 3.14159265 * 0.25 * r * r);
}

/*
    fillEnclosed: `perim` is the accumulated perimeter coverage (row-major w*h, 0..1,
    output-oriented). Morphological close + border flood-fill (robust to a thick wall):
      1. Threshold at 0.5 -> a binary wall.
      2. Thicken the wall by `bridge` px (separable square dilation) so small gaps between
         separate strokes still count as closed.
      3. Flood-fill the BACKGROUND inward from every border pixel (4-neighbour BFS over
         non-wall pixels). Any non-wall pixel the flood never reaches is ENCLOSED.
      4. fill = wall OR enclosed. closed = enclosed area exceeds minAreaPx (ignores the
         speck a not-quite-closed loop leaves). Not closed -> fill = wall.
    Callers take `bridge` and `minAreaPx` from closureParams, so both scale with the brush.
    Returns closed; fill is always written.

    bandOut (optional): the THICKENED wall from step 2 -- the strip the user actually painted
    over, widened by the bridge. This is the UNCERTAINTY band: the trace straddles the true
    boundary, so roughly half of it is background. SAM must be told "no opinion" there rather
    than "definitely foreground", or the brush dabs themselves get baked into the mask (that
    was the visible defect: soft dab-shaped blobs spilling onto the background). See
    ObjectMaskPredictor::refine, which turns fill + band into a three-level dense prompt.
*/
inline bool fillEnclosed(const std::vector<float>& perim, int w, int h, int bridge,
                         std::vector<float>& fill, double minAreaPx,
                         std::vector<float>* bandOut = nullptr)
{
    if (bandOut) bandOut->clear();
    fill.assign(size_t(w) * size_t(h), 0.0f);
    if (w <= 0 || h <= 0 || perim.size() != size_t(w) * size_t(h)) return false;

    /* 1) binary wall */
    std::vector<uint8_t> wall(size_t(w) * h, 0);
    for (size_t i = 0; i < wall.size(); ++i) wall[i] = perim[i] >= 0.5f ? 1 : 0;

    /* 2) thicken the wall by `bridge` px (separable dilation) to bridge small gaps */
    if (bridge > 0) {
        std::vector<uint8_t> tmp(wall.size(), 0);
        for (int y = 0; y < h; ++y) {                 // horizontal pass: wall -> tmp
            const uint8_t *s = wall.data() + size_t(y) * w;
            uint8_t *d = tmp.data() + size_t(y) * w;
            for (int x = 0; x < w; ++x) {
                uint8_t v = 0;
                const int k0 = std::max(0, x - bridge), k1 = std::min(w - 1, x + bridge);
                for (int k = k0; k <= k1; ++k) if (s[k]) { v = 1; break; }
                d[x] = v;
            }
        }
        for (int x = 0; x < w; ++x) {                 // vertical pass: tmp -> wall
            for (int y = 0; y < h; ++y) {
                uint8_t v = 0;
                const int k0 = std::max(0, y - bridge), k1 = std::min(h - 1, y + bridge);
                for (int k = k0; k <= k1; ++k) if (tmp[size_t(k) * w + x]) { v = 1; break; }
                wall[size_t(y) * w + x] = v;
            }
        }
    }

    /* 3) BFS the background inward from the border (non-wall pixels only) */
    std::vector<uint8_t> reached(size_t(w) * h, 0);
    std::vector<int> stack;
    stack.reserve(size_t(w) * h / 4 + 16);
    auto push = [&](int x, int y) {
        const size_t i = size_t(y) * w + x;
        if (!wall[i] && !reached[i]) { reached[i] = 1; stack.push_back(int(i)); }
    };
    for (int x = 0; x < w; ++x) { push(x, 0); push(x, h - 1); }
    for (int y = 0; y < h; ++y) { push(0, y); push(w - 1, y); }
    while (!stack.empty()) {
        const int i = stack.back(); stack.pop_back();
        const int x = i % w, y = i / w;
        if (x > 0)     push(x - 1, y);
        if (x < w - 1) push(x + 1, y);
        if (y > 0)     push(x, y - 1);
        if (y < h - 1) push(x, y + 1);
    }

    /* 4) enclosed = neither wall nor reached; fill = wall + enclosed */
    size_t enclosed = 0;
    for (size_t i = 0; i < fill.size(); ++i) {
        const bool inside = !wall[i] && !reached[i];
        if (inside) ++enclosed;
        fill[i] = (wall[i] || inside) ? 1.0f : 0.0f;
    }
    const bool closed = double(enclosed) > minAreaPx;
    if (!closed)
        for (size_t i = 0; i < fill.size(); ++i) fill[i] = wall[i] ? 1.0f : 0.0f;

    if (bandOut) {
        bandOut->assign(size_t(w) * size_t(h), 0.0f);
        for (size_t i = 0; i < wall.size(); ++i) (*bandOut)[i] = wall[i] ? 1.0f : 0.0f;
    }
    return closed;
}

/*
    The decoded coverage, stored for a SUB-RECT of the frame rather than the whole frame.

    The object is encoded from a crop around the user's trace (MW::ensureObjectEncoder), so the
    coverage only ever has something to say inside that crop -- and storing it crop-local is what
    lets it be kept at a MUCH higher effective resolution than a whole-frame map of the same byte
    count. On a rug occupying a third of the frame that is ~3x the linear detail for the same 4 MB,
    which is the difference between resolving a fur fringe and not.

    (x0,y0)-(x1,y1) is the crop's OUTPUT-NORMALIZED extent. Outside it the coverage is 0 -- the
    object is fully contained in the traced region by construction, so there is nothing to lose.
*/
struct ObjectRef {
    std::vector<float> cov;     // single channel 0..1, row-major, crop-local, output-oriented
    int w = 0, h = 0;
    double x0 = 0.0, y0 = 0.0, x1 = 1.0, y1 = 1.0;   // crop extent in output-normalized coords
    /* The mask is everything BUT cov: Background (detailed), whose cov is the subject's
       crop, so that outside the crop is all background rather than nothing. */
    bool complement = false;
    bool valid() const {
        return w > 0 && h > 0 && cov.size() == size_t(w) * size_t(h)
               && x1 > x0 && y1 > y0;
    }
};

/* Path-registered store (mirrors SubjectMask::refStore): the GUI thread builds/registers the ref;
   the render worker reads it. */
inline QMutex &refMutex() { static QMutex m; return m; }
inline QHash<QString, std::shared_ptr<const ObjectRef>> &refStore()
{ static QHash<QString, std::shared_ptr<const ObjectRef>> s; return s; }

inline void putRef(const QString &path, std::shared_ptr<const ObjectRef> r)
{
    QMutexLocker lk(&refMutex());
    if (refStore().size() > 8) refStore().clear();
    refStore().insert(path, std::move(r));
}

inline std::shared_ptr<const ObjectRef> getRef(const QString &path)
{
    QMutexLocker lk(&refMutex());
    auto it = refStore().find(path);
    return it != refStore().end() ? it.value() : nullptr;
}


/* Bilinear sample of the coverage at output-normalized (onx,ony). Outside the ref's crop the
   object is absent, so the coverage is 0 (invert is applied by coverage(), not here). */
inline float sampleCov(const ObjectRef &ref, double onx, double ony)
{
    if (onx < ref.x0 || onx > ref.x1 || ony < ref.y0 || ony > ref.y1) return 0.0f;
    /* Map the frame-normalized coord into the crop's own 0..1 space. */
    const double u = (onx - ref.x0) / (ref.x1 - ref.x0);
    const double v = (ony - ref.y0) / (ref.y1 - ref.y0);
    const double fx = std::clamp(u, 0.0, 1.0) * (ref.w - 1);
    const double fy = std::clamp(v, 0.0, 1.0) * (ref.h - 1);
    const int ix0 = int(fx), iy0 = int(fy);          // ix/iy: pixel indices, not the crop extent
    const int ix1 = std::min(ix0 + 1, ref.w - 1), iy1 = std::min(iy0 + 1, ref.h - 1);
    const double tx = fx - ix0, ty = fy - iy0;
    const float *c = ref.cov.data();
    const float c00 = c[size_t(iy0) * ref.w + ix0], c10 = c[size_t(iy0) * ref.w + ix1];
    const float c01 = c[size_t(iy1) * ref.w + ix0], c11 = c[size_t(iy1) * ref.w + ix1];
    const float top = float(c00 + (c10 - c00) * tx);
    const float bot = float(c01 + (c11 - c01) * tx);
    return float(top + (bot - top) * ty);
}

/*
    The Feather-blurred matte (Develop/maskfeather.h), or null at feather 0.

    Feather 0 passes the stored alpha through UNCHANGED. Unlike the Subject ref -- a
    saliency map that has to be thresholded to mean anything -- the object coverage is a
    genuine matte (SegRefine::AlphaLogits keeps the partial alpha instead of stretching it
    to near-binary), so a hard 0.5 threshold here would throw away exactly the soft fringe
    the matting produced. That binarization was the second half of the fur defect.

    The ref is a CROP of the frame; build() pads it so the feather spreads past the crop.
*/
inline std::shared_ptr<const MaskFeather::Map>
feathered(const std::shared_ptr<const ObjectRef> &ref, float featherPct)
{
    if (!ref || !ref->valid() || featherPct < MaskFeather::kMinFeather) return nullptr;
    return MaskFeather::cached(ref, featherPct, [&] {
        cv::Mat1f base(ref->h, ref->w);
        for (int y = 0; y < ref->h; ++y)
            std::copy(ref->cov.data() + size_t(y) * ref->w,
                      ref->cov.data() + size_t(y + 1) * ref->w, base.ptr<float>(y));
        return MaskFeather::build(base, ref->x0, ref->y0, ref->x1, ref->y1, featherPct);
    });
}

/* Coverage for the object at (onx,ony). inverted flips the selection (everything but
   the object), as does a complement ref. */
inline float coverage(const ObjectRef &ref, const MaskFeather::Map *fm,
                      double onx, double ony, bool inverted)
{
    const float c = fm ? fm->sample(onx, ony) : std::clamp(sampleCov(ref, onx, ony), 0.0f, 1.0f);
    return inverted != ref.complement ? 1.0f - c : c;
}

} // namespace ObjectMask

#endif // OBJECTMASK_H
