#ifndef OUTPUTTRANSFORM_H
#define OUTPUTTRANSFORM_H

#include <QImage>
#include <QColorSpace>
#include <memory>
#include "Develop/workingimage.h"

/*
    Final stage: converts a scene-linear WorkingImage to a display QImage by applying the
    output primaries and transfer function. This is the gamma/ICC step that RawColor bakes
    in today; once the Develop pipeline is wired, RawColor stops at linear and this stage
    owns the conversion for BOTH raw and non-raw paths.

    Full ICC output via the existing Lcms2 module (arbitrary destination profiles) is a
    later phase; the three spaces below are done with a fixed 3x3 and a known curve, which
    covers what export offers.

    COLOR SPACE. The pipeline works in scene-linear with sRGB (Rec.709) primaries, D65.
    Space picks what comes out:

      sRGB        primaries unchanged, sRGB piecewise transfer -- the display/loupe path
                  and the default everywhere.
      DisplayP3   3x3 to P3 primaries in LINEAR, then the SAME sRGB piecewise transfer
                  (which is what the Display P3 spec uses).
      AdobeRGB    3x3 to Adobe RGB (1998) primaries in linear, then its gamma 563/256
                  (~2.2) curve.
      Rec2020     Rec.2020 primaries (the working space's own, so no matrix), then the
                  sRGB piecewise transfer. Not an export space: the loupe renders into
                  it while soft-proofing against a printer profile (Develop/softproof.h),
                  so the proof starts from every color the develop holds.

    Both matrices are non-negative with rows summing to 1, so white stays white and an
    in-gamut sRGB input cannot leave 0..1: the wider spaces simply do not use their extra
    gamut when fed sRGB-primaries data. That is the expected result of a WIDER
    container -- the point is that the file is correctly tagged and loses nothing when
    the working space itself widens later.

    Whatever writes the QImage must tag it to MATCH: use ColorSpaceOf(space), or the file
    says one thing and the pixels another.

    BIT DEPTH. ToImage packs to 8-bit RGB888 -- the loupe hot path, and what every
    interactive render uses. ToImage16 is its 16-bit twin (Format_RGBX64) for EXPORT: the
    develop pipeline is float throughout, so 8-bit packing is the only place precision is
    lost, and a 16-bit TIFF/PNG export is worth having for images that will be edited
    onward. The maths is identical in both; only the final quantisation differs.
*/
class OutputTransform
{
public:
    /* Output color space. Deliberately NOT Export/exportsettings.h's OutputSpace: that
       one is a published preset key owned by the export layer, and Develop must not
       depend on Export. ImageExporter maps between them. */
    /* Layer is Rec2020 for a copy that goes back on the photo (PixelContent::fromPhoto),
       not for a file: the gamut op is left off, but for what Rec.2020 itself cannot hold.
       It rolls off from inside the gamut, so a copy that had been through it once would
       come out changed by the second. ToImage16 only.
       LayerBeforeLook leaves off the profile's LookTable too: for a baked picture, which
       takes that with the layers over it, in the output (PixelContent::beforeLook). */
    enum class Space { sRGB, DisplayP3, AdobeRGB, Rec2020, Layer, LayerBeforeLook };

    /*
        THE VIEW TRANSFORM -- how scene-linear data is mapped to a displayable range.

        This used to be a hardcoded constant (a fixed exposure lift plus an ACES shoulder)
        welded into the transfer stage, which made the app's whole look one number nobody
        could choose. It is now a value, and the output stage is three composable steps:

            view transform  ->  output primaries  ->  transfer function

        Only the first is a creative decision; the other two are color management.

        SCENE-REFERRED ONLY. A view transform tone-maps; a display-referred file (a JPEG)
        already carries its camera's tone curve, so applying one would tone-map twice.
        The transform is therefore forced to None when img.sceneReferred is false, and
        callers do not have to special-case it.
    */
    /*
        THE NUMBERING IS A PUBLISHED FORMAT. These values are what EditParams stores and
        what lands in the sidecar, so they may be ADDED TO but never renumbered. None is
        0 deliberately: it is the IDENTITY, and the identity has to be zero, because zero
        is what a sidecar field means when it is absent or unreadable.

        THE IDENTITY IS NOT THE DEFAULT. An untouched raw opens on Filmic -- scene-linear
        data with no view transform renders dark and flat, which is a broken starting
        point rather than a neutral one. See EditParams::kDefaultViewTransform, which
        carries the measurements and is the ONE place the default is stated; a reset or an
        isIdentity() test that compares against a literal 0 instead of that constant is a
        bug, not a shortcut.
    */
    enum class ViewTransform {
        None   = 0, // the identity: no tone mapping -- scene-linear to the transfer fn
        Filmic = 1, // "Standard roll-off": +0.25 EV then an ACES/Narkowicz shoulder
        AgX    = 2, // "Soft roll-off": log2 window + inset/outset gamut compression
        /* "Camera contrast": the image's MAKER's average camera curve below a knee,
           Winnow's roll-off above it (Develop/cameracurve.h). */
        CameraContrast = 3,
        /* "Profile curve": the selected profile's own ProfileToneCurve, with the same
           roll-off above its knee. Renders as Filmic when the profile carries none. */
        ProfileCurve   = 4,
        /* "Standard roll-off (hue-preserving)": Filmic's curve, applied the way the DNG
           SDK applies a tone curve (CameraCurve::ApplyRGBTone) rather than per channel,
           so a bright saturated color keeps its hue -- Lightroom's behaviour. Appended:
           the values are a published sidecar format. */
        FilmicHue      = 5,
        /* "Auto": THE IMAGE'S OWN DEFAULT, resolved against the image (Resolve):
           Profile curve on a file whose gain table map already tone-maps it (iPhone
           ProRAW -- None if its profile has no curve), Standard roll-off everywhere else.
           The default since 2026-11-09 (EditParams::kDefaultViewTransform); a stored
           value never means Auto by accident, so an explicit choice stays explicit. */
        Auto           = 6
    };

    /* What a stored transform means FOR THIS IMAGE: Auto resolved, the display-referred
       and decoder-tone-mapped overrides applied, and Profile curve without a curve
       falling back. The one rule every caller that has the image goes through. */
    static ViewTransform Resolve(ViewTransform vt, const WorkingImage &img);

    /* EditParams::viewTransform (an int, so it rides the existing int machinery) -> the
       enum. An unrecognised value resolves to the IDENTITY rather than asserting: a
       sidecar written by a later build that added a transform must still open here and
       render rather than refuse.

       NOT to EditParams::kDefaultViewTransform, and the difference is deliberate twice
       over. Color management does not get to invent a look, so when this stage cannot
       tell what was asked for it does nothing; and reaching for that constant would make
       the output stage depend on EditParams, which is the dependency backwards. The
       repair that DOES restore the default happens a layer up, at load, where the
       document is owned: EditStack::sanitizeParams clamps an out-of-range value to
       def.viewTransform, so in practice nothing unrecognised ever arrives here. */
    static ViewTransform ViewFromInt(int v)
    {
        switch (v) {
        case int(ViewTransform::AgX):            return ViewTransform::AgX;
        case int(ViewTransform::Filmic):         return ViewTransform::Filmic;
        case int(ViewTransform::CameraContrast): return ViewTransform::CameraContrast;
        case int(ViewTransform::ProfileCurve):   return ViewTransform::ProfileCurve;
        case int(ViewTransform::FilmicHue):      return ViewTransform::FilmicHue;
        case int(ViewTransform::Auto):           return ViewTransform::Auto;
        default: break;
        }
        return ViewTransform::None;
    }

    /* The QColorSpace to TAG output produced for space with. */
    static QColorSpace ColorSpaceOf(Space space);

    /*
        THE SOFT PROOF'S PART OF THE OUTPUT STEP (Develop/softproof.h), for ToImage.

        gamutAlarm (matrix targets): paint kGamutAlarmLevel grey wherever the color,
        after the view transform and in space's linear primaries, falls outside what
        space can hold -- the colors the output step is about to compress or clip. Tested
        HERE because this is the last place the color is known: the 8-bit result is in
        gamut by construction. Over-range brightness (luminance at or past white) is
        clipping, not gamut, and is left to the clipping overlay.

        rows (a printer proof, "16-bit proof rows"): each row is encoded at 16 bits in
        space and handed to rows->Row, which writes the 8-bit row of the output itself
        -- Little CMS's proof to the printer and on to the display. So the frame comes
        back ALREADY FOR THE DISPLAY, and the proof reads 16-bit input instead of an
        8-bit frame in a wide space, whose levels the conversion stretches (up to ~9
        output levels in the small channel of a saturated color near the edge). The
        16-bit row lives only for the row: no frame-sized buffer, nothing downstream
        sees anything but RGB888. An interface so OutputTransform needs no lcms.

        Neither set (or no Proof): no cost, the fast paths are unchanged.
    */
    struct ProofStep {
        virtual ~ProofStep() = default;
        /* w pixels of 16-bit RGB (3 quint16 each) in the render space -> w pixels of
           RGB888 for the display. Called on many threads at once. */
        virtual void Row(const quint16 *in, uchar *out, int w) const = 0;
    };
    struct Proof {
        bool gamutAlarm = false;
        std::shared_ptr<const ProofStep> rows;
        bool any() const { return gamutAlarm || rows; }
    };

    /* Scene-linear float -> 8-bit QImage (Format_RGB888) in space.
       view defaults to None: the identity, so a caller that does not carry a recipe
       renders the pixels as they are rather than imposing a look of its own.
       proof: the soft proof's part (above); null for every ordinary render. */
    bool ToImage(const WorkingImage &img, QImage &out, Space space = Space::sRGB,
                 ViewTransform view = ViewTransform::None, const Proof *proof = nullptr);

    /* The encoded level the gamut warning paints (all three channels): mid grey. */
    static constexpr uchar kGamutAlarmLevel = 128;

    /* Is a linear color in an output space's primaries outside that space? lw is the
       space's luma weights. Exposed for the tests; Proof::gamutAlarm uses it. */
    static bool OutOfGamut(float r, float g, float b, float lr, float lg, float lb);

    /*
        WHERE A PERCEPTUAL TONE LANDS ON THE DISPLAY, as a 0..1 position on the axis the
        histogram scope is drawn on. Takes a value in Develop's perceptual (gamma) working
        domain and returns where the finished render puts it, view transform and transfer
        function included.

        IT EXISTS FOR THE TONE REGIONS. Develop's blacks/shadows/highlights/whites weights
        are placed by handles the user drags underneath that histogram, so a handle at 0.5
        has to mean the middle of the picture they are looking at. The weights are computed
        three stages upstream, before any of this has been applied, where 0.5 means
        something else entirely: under Filmic, perceptual 0.5 lands at display level 170,
        not 128. Without this the handles do not sit where they are drawn.

        The primaries are deliberately NOT applied: this is a position on a tone axis, and
        the histogram's x-axis is likewise tone, not color. Cheap enough to call per LUT
        entry (1024 of them per render), never per pixel.
    */
    static float DisplayPosition(float perceptual, ViewTransform view);

    /*
        The inverse of DisplayPosition: given a place on the display axis, the perceptual
        working value that lands there.

        IT EXISTS BECAUSE THE TONE CONTROLS NOW WORK IN DISPLAY SPACE. Lightroom's
        operators were measured as shifts in levels of 255, and the only way to apply a
        shift in those units is to go out to that axis, move, and come back. Doing it the
        other way -- converting the target shift into a working-value shift -- needs the
        local slope of the view transform, which near the shoulder is small enough that
        the conversion blows up.

        BISECTION rather than a closed form, because the view transforms have no tractable
        inverse (AgX especially) and this runs 1024 times per render, not per pixel. Above
        the display range the transform saturates and no inverse exists; the caller is
        responsible for not asking, which the tone bands guarantee by tapering to zero
        before white. Monotonic by construction, so bisection cannot pick a wrong branch.
    */
    static float PerceptualFromDisplay(float display, ViewTransform view, float maxPerceptual);

    /* Standard roll-off's curve (Filmic): scene-linear in, display-linear 0..1 out. It
       reaches white at v = 2.318. Develop also uses it as the curve a display-referred
       file is treated as having been rendered through, which is what lets Exposure move
       a JPEG the way Lightroom does (see buildExposureCurve in develop.cpp). */
    static float StandardRollOff(float v);

    /* Scene-linear float -> 16-bit QImage (Format_RGBX64), for export. Same view
       transform, primaries and transfer function as ToImage, quantised to 16 bits
       instead of 8 -- one shared code path, so export cannot drift from the loupe. */
    bool ToImage16(const WorkingImage &img, QImage &out, Space space = Space::sRGB,
                   ViewTransform view = ViewTransform::None);

    /*
        THE INVERSE: a picture made for a display, back to img's scene light. What puts a
        pasted layer into the stack (Develop/Layers, "Layers in Develop"): its pixels have
        been tone-mapped already, by Photoshop's source or a camera, and the photo's still
        have it to come. With this photo's own look and tone mapping taken off first, the
        output step puts them back and the layer comes out as it was pasted -- while every
        adjustment in between works on light, as it does on the photo.

        For img: view is Base's, resolved against the image as ToImage does (Auto, a JPEG's
        None), and the profile's curve is img.look's, so img must have been through the
        base develop. A display-referred photo has nothing to take off (isIdentity).

        TWO STEPS ARE NOT UNDONE; WorkingImage::display keeps them off these pixels.
          The profile's LookTable  is this camera's rendering of its own sensor's colors.
              Many colors have no way back through one: measured with Sony's Camera Standard,
              saturated ones came out up to 200 levels off, and Camera Monochrome leaves
              no color at all.
          The gamut op  rolls off from below the edge of the gamut.

        WHERE THERE IS NO INVERSE. Display white is a range of scene values: the lowest is
        taken (2.3 for Standard roll-off). The camera curves never reach white, and 64 is
        the top of their table, which prints as 254 of 255.
    */
    class Inverse
    {
    public:
        Inverse() = default;                        // changes nothing
        Inverse(const WorkingImage &img, ViewTransform view);
        bool isIdentity() const { return !d; }

        /* Display light (linear, in img's primaries, 0..1) -> img's scene light. */
        void ToScene(float v[3]) const;

        /*
            THE SCALE A SOFT EDGE IS MIXED ON. Encode takes one channel of scene light to
            about where the display shows it, at gamma 2.2; Decode comes back. Mixed here,
            a half-covered pixel lands halfway between the two as SEEN, which is what
            Photoshop's blend gives; mixed as scene light, a white edge over a dark photo
            comes out far too wide.

            Unlike the tone curve it goes on rising past white (as a logarithm) and below
            zero, so it always has an inverse and a photo's highlights survive a faint
            edge laid over them.
        */
        float Encode(float v) const;
        float Decode(float e) const;

        /* The profile's LookTable, on all of a scene color but its `exempt` share (0..1):
           the color that shows without the table as v does with it. */
        bool hasLook() const;
        void Look(float v[3], float exempt) const;

    private:
        struct Impl;
        std::shared_ptr<const Impl> d;
    };
};

#endif // OUTPUTTRANSFORM_H
