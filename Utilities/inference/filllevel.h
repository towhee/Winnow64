#ifndef FILLLEVEL_H
#define FILLLEVEL_H

#include <opencv2/core.hpp>
#include <opencv2/imgproc.hpp>
#include <algorithm>
#include <vector>

/*
    THE LEVEL OF A MODEL FILL (Inpaint), matched to what surrounds it. Header-only, OpenCV
    core + imgproc, so tst_filllevel can pin it. "Luminance match" under Replace Tools in
    notes/Documentation.md.
*/
namespace FillLevel {

/*
    Multiscale "push-pull" (Gortler et al.): smoothly extrapolate `img` (3ch 32F) into the
    region where weight `w` (1ch 32F) is ~0, using a Gaussian pyramid so even a LARGE hole
    is filled by a smooth harmonic-like membrane (a single Gaussian can't reach a big
    hole's centre). Returns a dense 3ch field == orig where w==1, smooth in the hole.
*/
inline cv::Mat pushPull(const cv::Mat &img, const cv::Mat &w)
{
    std::vector<cv::Mat> S, W;
    {
        std::vector<cv::Mat> ch; cv::split(img, ch);
        for (auto &c : ch) c = c.mul(w);                 // premultiply by weight
        cv::Mat s0; cv::merge(ch, s0);
        S.push_back(s0);
        W.push_back(w.clone());
    }
    while (S.back().rows > 2 && S.back().cols > 2) {      // pull: build the pyramid
        cv::Mat sd, wd;
        cv::pyrDown(S.back(), sd);
        cv::pyrDown(W.back(), wd);
        S.push_back(sd);
        W.push_back(wd);
    }
    cv::Mat up;                                          // push: coarse -> fine
    for (int i = int(S.size()) - 1; i >= 0; --i) {
        std::vector<cv::Mat> sc; cv::split(S[i], sc);
        cv::Mat denom = W[i] + 1e-6f;
        for (auto &c : sc) cv::divide(c, denom, c);       // normalized value this level
        cv::Mat norm; cv::merge(sc, norm);
        cv::Mat conf; cv::min(W[i], 1.0, conf);           // 0..1 confidence
        if (up.empty()) { up = norm; continue; }
        cv::Mat up2; cv::resize(up, up2, norm.size());
        cv::Mat inv = 1.0f - conf;
        std::vector<cv::Mat> nc, uc, oc(3);
        cv::split(norm, nc); cv::split(up2, uc);
        for (int k = 0; k < 3; ++k)            // norm if confident, else coarse
            oc[k] = nc[k].mul(conf) + uc[k].mul(inv);
        cv::merge(oc, up);
    }
    return up;
}

/*
    The level match for a hole that runs off the frame, where cv::seamlessClone cannot be
    used: it needs known pixels all the way round.

    The model's error is measured where the truth is known: on the RIM, the outer
    kRim pixels of the hole. The hole was dilated by as much for the model, so the photo
    there is not what was painted out. That error, spread smoothly across the hole, is
    added to the fill. A side of the hole that is the frame's own edge has no rim, and the
    sides that have one decide. A hole with no rim at all comes back as it was.

    model, orig: CV_32FC3, 0..255. hard: CV_32F, 1 in the (dilated) hole.
*/
constexpr int kRim = 3;

inline cv::Mat matchRim(const cv::Mat &model, const cv::Mat &orig, const cv::Mat &hard)
{
    cv::Mat hole, core;
    cv::compare(hard, 0.5, hole, cv::CMP_GT);
    /* erode's default border never erodes from the frame's edge. */
    cv::erode(hole, core, cv::getStructuringElement(cv::MORPH_ELLIPSE,
                                                    {2 * kRim + 1, 2 * kRim + 1}));
    cv::Mat rim = hole & ~core;
    if (cv::countNonZero(rim) < 8) return model;
    cv::Mat w;
    rim.convertTo(w, CV_32F, 1.0 / 255.0);
    /* Grain is no part of the level: smoothed along the rim, or it would be drawn into
       the fill as streaks. */
    cv::Mat diff = orig - model, wBlur;
    std::vector<cv::Mat> ch;
    cv::split(diff, ch);
    cv::GaussianBlur(w, wBlur, cv::Size(), 4.0);
    for (cv::Mat &c : ch) {
        c = c.mul(w);
        cv::GaussianBlur(c, c, cv::Size(), 4.0);
        cv::divide(c, wBlur + 1e-6f, c);
    }
    cv::merge(ch, diff);
    return model + pushPull(diff, w);
}

} // namespace FillLevel

#endif // FILLLEVEL_H
