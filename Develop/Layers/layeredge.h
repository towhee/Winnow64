#ifndef LAYEREDGE_H
#define LAYEREDGE_H

#include "Develop/Layers/pixellayer.h"

/*
    THE OLD BACKGROUND ON A CUTOUT'S EDGE (Clean edge in an image layer's panel).

    A subject cut out of a bright sky keeps a white rim on a dark photo, however good the
    mask is. Along the outline each pixel of the photo is part subject and part sky (hair,
    feathers, blur), and a mask gives only its share, not its color: a pixel that is half
    sky is laid down half covered, but still in the half white color.

    So the mixing is undone. In LINEAR LIGHT, as the lens mixed it:

        pixel = t * subject + (1 - t) * background

    subject     the color inside the outline, beside this pixel, past the reach
    background  the color where the cutout has all but faded out, beside this pixel
    t           how far the pixel is from the one to the other

    The background's part comes out of the color, and coverage comes DOWN to t where the
    mask said more: the sky between two hairs goes. Coverage never goes up, so nothing
    that was not shown before can appear.

    THE REACH is how far inside the outline the background still shows. Too small, and
    some of the rim is taken for the subject; too large, and a crisp edge loses its
    texture. On one hawk it is under 2 pixels at the wing and 10 at the head, so it is
    found for each place on the outline, from 1.5 to 48 pixels. In bands of 1.5 to 3
    pixels in, 3 to 6, 6 to 12 and so on, how much background is there, against what is
    further in?

      FADING    A blurred edge has less of it in each band than in the one before. The
                reach goes in as long as that holds. Light that does not begin at the
                outline, or grows again further in, is the subject's own (shading, a white
                feather).
      GAPS      Single pixels of the background's color a few pixels in are what shows
                between hairs. They take the reach to 10 pixels, no further.

    It is judged on the outline, where both colors are known, and every other place takes
    the reach of the nearest point there.

    THE SUBJECT'S OWN LIGHT AND DARK STAYS. Lighter than the subject's mean is not the same
    as part background: feathers have light streaks. The rim is what a pixel has in common
    with those around it, and that is taken out. How it differs from them is kept, as far as
    the subject varies further in. One that differs by far more is a gap between hairs.

    A HARD EDGE (Subject (fast), a Lasso without feather) never fades out, so the
    background is not seen there on its own. Its color is then read from the rim: the
    pixels on the outline least like the subject further in. A place where the outline has
    no more of that color than further in has no rim, and is left alone.

    WHERE THERE IS NOTHING TO GO BY, NOTHING IS DONE: where subject and background are
    alike, where a pixel is no mix of the two (a yellow leg under a white belly), and
    further inside than twice the reach.
*/
namespace LayerEdge {

/* One bitmap cleaned. amount 0..1; scale: this bitmap's size over the full picture's.
   Any thread. */
PixelLayer::Bitmap Cleaned(const PixelLayer::Bitmap &b, float amount, float scale);

/* Has it next to no pixels that are nearly clear (Subject (fast), a Lasso without
   feather)? Asked of the full picture only: halving gives any edge some. */
bool HardEdged(const PixelLayer::Bitmap &b);

} // namespace LayerEdge

#endif // LAYEREDGE_H
