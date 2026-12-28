#ifndef LAYERFRINGE_H
#define LAYERFRINGE_H

#include "Develop/Layers/pixellayer.h"

/*
    PURPLE AND GREEN FRINGE ON AN IMAGE LAYER (Lens > Fringe with the layer selected).
    LensCorrect::defringe, as Base has it, on the layer's own pixels before they are placed:
    the eraser, the paint and the layer's adjustments all come after it.

    It runs on the halved copy a render samples (PixelLayer::Source::level), not on the
    full picture, so a drag costs what the proxy costs. Base does the same on its proxy.

    TRANSPARENCY. The color under a transparent pixel is undefined, and read as black it
    would make a strong edge of every cutout's outline. So those pixels take the color of
    the nearest one that shows, while the edges are looked for. None of that is kept: only
    colors change, never coverage.
*/
namespace LayerFringe {

/* The layer's pixels with the amounts (0..1) taken to them; the source itself when both
   are 0. Remembered, the few most recent. Any thread. */
std::shared_ptr<const PixelLayer::Source>
Corrected(const std::shared_ptr<const PixelLayer::Source> &source, float purple,
          float green);

/* One bitmap corrected. scale: its size over the full picture's. For the tests too. */
PixelLayer::Bitmap Defringed(const PixelLayer::Bitmap &b, float purple, float green,
                             float scale);

/* Let go of what is remembered (with LayerAssets::Trim and ClearCache). */
void ClearCache();

} // namespace LayerFringe

#endif // LAYERFRINGE_H
