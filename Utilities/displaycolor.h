#ifndef DISPLAYCOLOR_H
#define DISPLAYCOLOR_H

#include <QImage>

/*
    The sRGB -> display conversion for pixels Winnow renders ITSELF and puts on screen
    (the Develop loupe, the Develop placeholder, the Detail 1:1 patch).

    Every rendered image is sRGB (OutputTransform), and on a wide-gamut display sRGB
    numbers shown unconverted come out oversaturated -- reds most visibly. The Develop
    loupe was shown that way while Browse converted (ImageDecoder::colorManage), so the
    same picture changed color on the first slider tick, and a face measured ~25% redder
    than Lightroom's with the same profile (see "15.2 Display Color Management of
    Rendered Frames" in notes/Documentation.md).

    WHY AT THE DISPLAY BOUNDARY and not by rendering into the display's space: the
    rendered frame is also the developed preview (sRGB JPEG), the scopes' input and the
    sharpening preview's source. Those stay sRGB; only the copy handed to the screen is
    converted.

    Same lcms engine and intent as ICC::transform, so Browse and Develop agree. The
    transforms are built ONCE per display (Rebuild) rather than per image, and applied
    in parallel strips: ~3-5 ms for a 6 MP proxy on 16 threads (measured 2026-10-26).

    Inactive -- ToDisplay returns its input untouched, no copy -- when no display profile
    is known (Linux has none) or the display is effectively sRGB. Color management is
    always on (2026-10-26); there is no toggle.
*/
namespace DisplayColor
{
    /* GUI thread: re-read the display profile. Call after ICC::setOutProfile. */
    void Rebuild();

    /* Thread-safe. srgb converted for the current display, or srgb itself. */
    QImage ToDisplay(const QImage &srgb);

    /* The other way, for one color read off the screen (the color sampler): the display's
       own values, 0 to 1, to sRGB. Below 0 or above 1 for a color sRGB cannot show, which
       is kept rather than clipped. Unchanged when inactive. Thread-safe. */
    void FromDisplay(float rgb[3]);

    bool IsActive();
}

#endif // DISPLAYCOLOR_H
