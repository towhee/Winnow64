#ifndef PANOFILL_H
#define PANOFILL_H

#include <QString>

#include <cstdint>
#include <functional>

/*
    THE PANORAMA'S EDGES (Tools > Merge > Panorama): what goes in the canvas where no
    frame reached. The canvas is half floats (w x h x 3, linear camera RGB) and its mask
    (w x h, 255 = picture).

    Smooth: without Fill Edges the outside is not picture -- the DNG's transparency mask
    says so, and the crop usually hides it -- but its pixels are still stored, and still
    show in a reader that ignores the mask. Lightroom stretches the edge pixels out;
    Winnow fills with a smooth push-pull extension of the picture, which is calmer to
    look at and compresses to almost nothing.

    FillEdges (Lightroom's "Fill Edges", which uses Content-Aware Fill): LaMa paints the
    outside at a scale where the deepest gap is at most kDepth px (LaMa's own net is 512,
    and it holds structure across a gap about half its size), on the picture as the eye
    sees it (white balanced, gamma 2.2). Only the texture is taken from the model -- its
    ratio to the 8-bit rendering of the smooth fill -- over the smooth fill in floats, so
    the 8-bit round trip adds no banding and no tone drift. It is enlarged to full size,
    sensor grain measured on the picture beside the gap is added, and the mask becomes
    all picture.
*/
namespace PanoFill {

constexpr int kDepth = 192;         // the deepest gap the model is asked to paint, px
constexpr int kMaxSide = 6144;      // ... and the most it works on

void Smooth(uint16_t *half, const uint8_t *mask, int w, int h);

/* wb: the as-shot white balance multipliers (camera RGB -> neutral), for the model's
   view only. False (why) when the model is unavailable or fails, or on abort; the
   canvas is then untouched. */
bool FillEdges(uint16_t *half, uint8_t *mask, int w, int h, const float wb[3],
               const std::function<bool()> &aborted,
               const std::function<void(int, int)> &progress, QString *why);

} // namespace PanoFill

#endif // PANOFILL_H
