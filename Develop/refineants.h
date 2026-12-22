#ifndef REFINEANTS_H
#define REFINEANTS_H

/*
    The marching ants shown while the mask's Refine Edge slider is worked: the outline of
    the band the refine will re-solve, so its width can be judged against the hair or fur
    before the seconds-long solve runs. Header-only, no Q_OBJECT.

    The band is MaskRefine::regionFrom, the refine's own, at the trimap's own cut-off
    (anything above 0 is unknown to the model), so what is outlined is what is re-solved.
*/

#include <QPainterPath>
#include <vector>
#include "opencv2/core.hpp"
#include "opencv2/imgproc.hpp"

namespace RefineAnts {

inline constexpr double kStraighten = 0.75;     // px: takes the staircase off the outline
inline constexpr int    kMinPoints  = 12;       // shorter outlines are specks

/* The outline of a region (w*h, 0..1) in 0..1 coordinates of the frame. Where the region
   runs off the frame the outline is left open: a line along the photo's border would read
   as an edge of the mask. */
inline QPainterPath outline(const std::vector<float> &region, int w, int h)
{
    QPainterPath path;
    if (w < 3 || h < 3 || region.size() != size_t(w) * size_t(h)) return path;
    const cv::Mat in = cv::Mat(h, w, CV_32F, const_cast<float *>(region.data())) > 0.0f;
    std::vector<std::vector<cv::Point>> contours;
    cv::findContours(in, contours, cv::RETR_LIST, cv::CHAIN_APPROX_NONE);

    std::vector<cv::Point> line, run;
    auto add = [&](const std::vector<cv::Point> &pts, bool closed) {
        if (pts.size() < 2) return;
        cv::approxPolyDP(pts, line, kStraighten, closed);
        if (line.size() < 2) return;
        auto at = [&](const cv::Point &p) { return QPointF((p.x + 0.5) / w, (p.y + 0.5) / h); };
        path.moveTo(at(line[0]));
        for (size_t i = 1; i < line.size(); ++i) path.lineTo(at(line[i]));
        if (closed) path.closeSubpath();
    };
    auto onBorder = [&](const cv::Point &p) {
        return p.x == 0 || p.y == 0 || p.x == w - 1 || p.y == h - 1;
    };
    for (const std::vector<cv::Point> &c : contours) {
        const size_t n = c.size();
        if (n < size_t(kMinPoints)) continue;
        size_t first = 0;
        while (first < n && !onBorder(c[first])) ++first;
        if (first == n) { add(c, true); continue; }
        /* From one border point round to it again, so no run is cut in two. */
        run.clear();
        for (size_t k = 1; k <= n; ++k) {
            const cv::Point &p = c[(first + k) % n];
            if (!onBorder(p)) { run.push_back(p); continue; }
            add(run, false);
            run.clear();
        }
    }
    return path;
}

}   // namespace RefineAnts

#endif // REFINEANTS_H
