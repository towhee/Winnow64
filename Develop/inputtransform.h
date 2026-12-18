#ifndef INPUTTRANSFORM_H
#define INPUTTRANSFORM_H

#include <QImage>
#include "Develop/workingimage.h"

/*
    Non-raw decode -> WorkingImage: the "un-gamma to linear" input step. Takes a decoded
    display-referred QImage (8 bits a channel, or 16 for a deep file) and produces a scene-linear float WorkingImage that
    the Develop stage can operate on. The symmetric counterpart of OutputTransform; together
    they bracket Develop so every image type is edited in the same linear working space.

    THE PIXELS MUST BE THE FILE'S OWN: decoded, oriented, never display-converted. An
    image-cache image has been through ImageDecoder::colorManage (file profile -> DISPLAY
    profile) when color management is on, and is NOT a valid input -- read as sRGB, its
    numbers were then converted for the display a second time on the way out. Only
    ImageDecoder builds a display-referred WorkingImage, before colorManage(); see
    ImageDecoder::applyDevelop and "15.2 Display Color Management of Rendered Frames" in
    notes/Documentation.md.

    icc is the file's embedded profile (the one colorManage would use). Empty = sRGB, the
    fast path. Otherwise lcms converts it to the linear working space directly, so a
    wide-gamut file (Adobe RGB, Display P3) keeps its gamut instead of being read as
    sRGB. A profile that is not RGB, or that lcms cannot open, falls back to sRGB. Alpha
    is dropped.
*/
class InputTransform
{
public:
    bool FromImage(const QImage &in, WorkingImage &out, const QByteArray &icc = QByteArray());

    /*
        SCENE-LINEAR input (a floating-point JPEG XL, Jxl::IsSceneLinear): rgb is already
        linear on `space`'s primaries, its values above 1 real. Taken over (moved), taken
        to the working space when it is not already there, and described as the ICC
        branch above describes a file: a synthetic camera that IS the working space
        (asShotMul 1, camToWorking identity), so the absolute white balance reads its
        as-shot white as D65. sceneReferred, so it renders like a raw: the default view
        transform tone-maps it, and nothing is clipped before Develop.
    */
    bool FromLinear(std::vector<float> &&rgb, int width, int height,
                    ColorSpaceMath::ColorSpace space, WorkingImage &out);

    /* The synthetic camera of pixels already in the working space: XYZ -> working,
       asShotMul 1, an identity camToWorking, its as-shot white resolved (D65). */
    static CameraColor WorkingSpaceCamera();
};

#endif // INPUTTRANSFORM_H
