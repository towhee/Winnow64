#ifndef WORKINGIMAGE_H
#define WORKINGIMAGE_H

#include <vector>
#include <memory>
#include <mutex>
#include <QString>
#include "Develop/colorspace.h"

/* Forward declared rather than included: a WorkingImage carries a camera profile but does
   not read one, and ImageFormats/Dcp/dcp.h drags in QFile and the TIFF walk. shared_ptr
   is happy with an incomplete type -- its deleter is type-erased where the profile is
   actually built (CameraProfileStore). */
namespace Dcp { struct Profile; }
/* Likewise the profile's look, built by Develop and applied by OutputTransform. */
struct OutputLook;
/* And a DNG's gain table map (Develop/gaintablemap.h), parsed by the DNG reader. */
struct GainTableMap;

struct WorkingImage;
/*
    A SMALL COPY OF THE WHOLE FRAME, for the image statistics an adaptive op needs (the
    Highlights band's strength -- see Develop::StatSample). The slot is SHARED by every
    copy, proxy and crop of one image through copyMetadata, so a Detail patch (a crop)
    and a proxy measure the same full frame the settle render does. Filled lazily, once,
    under the mutex; Develop::Apply hands its output image a NEW slot holding the sample
    developed with the same params, so pixels and sample never disagree about state.
*/
struct StatSampleSlot {
    std::mutex mutex;
    std::shared_ptr<const WorkingImage> sample;
    std::shared_ptr<const WorkingImage> local;   // ~1024 px, Develop::LocalSample
};

/*
    The shared, high-precision representation that both decode paths converge on and the
    Develop stage operates on:

        RAW:      ... -> Demosaic -> camera-RGB           (RawColor stops CAMERA-NATIVE)
        NON-RAW:  QImage decode -> un-gamma to linear -> working space
        consumer: WorkingImage -> Develop(EditParams) -> OutputTransform -> QImage

    Pixels are interleaved float RGB, linear (no display gamma). Adjustments such as
    exposure, tone recovery and dehaze need this linear headroom; the display gamma / ICC
    transform is applied last, by OutputTransform.

    COLOR SPACE. `space` says which primaries the pixels are in RIGHT NOW; it is not an
    assumption any more. A raw decode hands over CameraNative (sensor primaries, described
    by `cam`) and Develop's first stage converts to ColorSpaceMath::kWorking. A non-raw
    decode converts on the way in and arrives already in the working space.

    The working space is linear Rec.2020 / D65 -- wide enough that a saturated sensor
    color survives to the view transform instead of being clipped at decode, and D65 so
    no chromatic adaptation hides between the camera matrix and the white-balance solver.
    See Develop/colorspace.h for why not ACEScg.
*/
/*
    The color characterisation of the source, carried with the pixels so Develop can
    compute an ABSOLUTE white balance (a Kelvin temperature + green/magenta tint)
    rather than a blind relative nudge. See Develop/whitebalance.h.

    Both decode paths fill it:

      RAW      xyzToCam is the model's XYZ->camera matrix, asShotMul the as-shot
               multipliers RawColor applied, camToWorking the camera->linear-sRGB
               matrix it applied after.
      NON-RAW  a synthetic "camera", asShotMul = 1 (InputTransform). No embedded
               profile: its response IS linear sRGB (xyzToCam = XYZ->linear sRGB,
               camToWorking = sRGB->working). An embedded profile: the pixels arrive
               already in the working space, so the camera IS it (xyzToCam =
               XYZ->working, camToWorking = identity). Either way a display-referred
               file is balanced to its own white, D65 -- so the same maths resolves
               its as-shot temperature to ~6500 K and the sliders behave uniformly.

    asShotK / asShotTint are the temperature and tint the as-shot rendering
    corresponds to, solved once at decode (WhiteBalance::solve). They are what the
    Temp / Tint sliders show before the user touches them, and the reference the
    stored EditParams values are relative to -- EditParams::temp == 0 means "as
    shot", NOT 0 K.
*/
struct CameraColor {
    bool  valid = false;
    float asShotMul[3]  = {1.0f, 1.0f, 1.0f};
    float xyzToCam[3][3] = {{1,0,0}, {0,1,0}, {0,0,1}};
    float camToWorking[3][3] = {{1,0,0}, {0,1,0}, {0,0,1}};
    float asShotK    = 0.0f;    // 0 = not solved
    float asShotTint = 0.0f;

    /* Which camera this is, as the file reports it -- the key a camera profile is found
       by (CameraProfileStore). Carried on the image rather than looked up per render site
       so that a WorkingImage is self-describing: the cache hands one back with no path
       attached, and every render site would otherwise need the datamodel row to say what
       took the picture. */
    QString cameraModel;

    /*
        The DNG camera profile to render with, or null for Winnow's own matrix (the
        default, and what every image rendered with before profiles existed).

        IT IS NOT PART OF THE DECODE. The profile is an EDIT -- EditParams::cameraProfile
        names it -- so it is resolved and attached at RENDER time, by
        WorkingImageCache::render/renderStack, off pixels already in the cache. Baking a
        profile into the cached camera-native buffer would make changing it a re-decode,
        which is the whole thing the camera-native cache boundary exists to avoid.

        Shared, immutable and session-lived: one parsed profile serves every render of
        every image that selected it.
    */
    std::shared_ptr<const Dcp::Profile> profile;

    /*
        WHAT A DNG CARRIES FOR ITS OWN RENDERING, stamped at decode by the Winnow engine
        (RawFormat::StampRenderInfo -> DngRaw::RenderInfo); null / false for every other
        format and for the Apple engine, which applies these itself.

        embeddedProfile  the profile in IFD 0 (ColorMatrix, ProfileToneCurve, ...), what
                         the Profile row offers as "Embedded". Selected by name like any
                         profile (EditParams::kEmbeddedProfile), so it is attached at
                         render time; this only says what that name resolves to.
        gainMap          ProfileGainTableMap(2): NOT an edit -- the spec applies it to
                         every render, straight after BaselineExposure. Applied ONCE, when
                         the pixels leave camera-native (Develop::ToWorkingSpace).
        baselineExposure the file's BaselineExposure (EV). A DNG states its own, so it
                         replaces the per-model table (Develop/baselineexposure.h) when
                         present; the gain map's input weights assume it.
    */
    std::shared_ptr<const Dcp::Profile> embeddedProfile;
    std::shared_ptr<const GainTableMap> gainMap;
    bool  hasBaselineExposure = false;
    float baselineExposure = 0.0f;

    /*
        WHERE EACH CHANNEL SATURATED, as a share of the declared white (1 = the white):
        HighlightOpposed::MeasureLevels' pile-up on the mosaic, stamped by the Winnow
        engine's Bayer decode before the highlight rebuild erases the pile-up. 1 where
        the decode did not measure (X-Trans, Linear Raw, Apple). Read by the HDR merge
        (ImageMerge/hdrmerge.h clipMask): a camera that saturates below its white would
        otherwise merge its clipped plateau as real light.
    */
    float sensorClip[3] = {1.0f, 1.0f, 1.0f};
};

struct WorkingImage {
    std::vector<float> rgb;     // interleaved R,G,B, scene-linear
    int width = 0;
    int height = 0;

    CameraColor cam;            // color characterisation for absolute white balance

    float white = 1.0f;         // linear value that maps to display white (1.0)

    /* Which primaries `rgb` is in right now. CameraNative means the pixels are still in
       the sensor's own space and Develop's input-profile stage has not run yet -- the
       matrix that converts them is not here but in `cam`, because it is per-model. Every
       other value means the pixels are in that space's primaries, D65.

       Ops that ask for luma weights must pass this through
       ColorSpaceMath::lumaWeights(space): luma belongs to a color space, and an op
       assuming Rec.709 while running on Rec.2020 data quietly stops preserving luma. */
    ColorSpaceMath::ColorSpace space = ColorSpaceMath::ColorSpace::LinearSRGB;

    /*
        THE PROFILE'S LOOK, still to be applied: its LookTable, BaselineExposureOffset and
        ProfileToneCurve (Develop/outputlook.h). Null when no profile is selected or the
        profile carries none of the three.

        Attached by Develop::ApplyProfileTables on the base pass and applied by
        OutputTransform, AFTER every edit -- the DNG SDK's order, where the look follows
        exposure. Survives Develop::Apply's end-of-pass profile reset deliberately: the
        profile's CHARACTERISATION is spent at stage 0, its look is not.
    */
    std::shared_ptr<const OutputLook> look;

    /* True for sensor data (RAW): scene-referred linear with highlight headroom (values
       may exceed white), so the output stage applies a view transform (tone mapping) to
       render a pleasing default. False for display-referred input (a JPEG un-gamma'd by
       InputTransform): it already carries the camera's tone curve, so the output stage
       only re-applies the display gamma.

       Orthogonal to `space`: together they are the full color state -- WHICH primaries
       (space) and WHICH referring (this). Both needed; neither implies the other. */
    bool sceneReferred = false;

    /* True when the RAW DECODER already tone-mapped these pixels: the Apple engine on
       iPhone ProRAW, which keeps Apple's own rendering (its gain-table local tone map
       and tone boost; see AppleRawDecode::Decode). sceneReferred stays true -- it also
       means "the real raw decode, not the embedded-preview stand-in", which Auto and
       ImageDecoder test -- but the output stage must not tone-map a second time, so
       OutputTransform::EffectiveView forces None. */
    bool decoderToneMapped = false;

    /*
        HOW MUCH OF EACH PIXEL WAS MADE FOR A DISPLAY, 0..255, one a pixel; null = none of
        it. A pasted layer's pixels (WorkingImageCache::renderStack), and a photo's own
        that were healed or lens-blurred under one (MW, retouchUnderLayers).

        They are scene light like the rest -- the tone mapping was taken off them
        (OutputTransform::Inverse) -- but they have to come out as they went in, so the
        output step finishes them as it does a JPEG's: without the profile's LookTable, and
        with DisplayGamutClip in place of the gamut op. Neither of those two has an exact
        way back.

        Shared by copies: whoever writes it takes its own first (WritableDisplay).
    */
    std::shared_ptr<std::vector<unsigned char>> display;

    /* The share copied from this photo (PixelContent::fromPhoto), in the same form: those
       pixels have had the profile's LookTable already, and only that. Null when there are
       none, or no LookTable. */
    std::shared_ptr<std::vector<unsigned char>> looked;

    /* The heals and Lens Blur that run under the pixel layers have run (or there were
       none): WorkingImageCache::renderStack is past its first layer. False elsewhere. */
    bool retouched = false;

    /* The RAW RENDERER that decoded these pixels (RawRender::Choice::tag(): "w", "a0",
       "a9"), set by RawFormat::Decode; empty for anything not decoded from a raw (a
       JPEG, an embedded preview). WorkingImageCache files the base under it, so an
       image rendered with another decoder cannot be handed these pixels. */
    QString rawRenderTag;

    /* This render's long edge as a fraction of the FULL-RESOLUTION long edge: 1.0 for a
       full-res (settle / export) render, ~0.3 for a typical screen proxy. Every Develop
       spatial op but one scales its radius to max(w,h) and so is scale-invariant by
       construction; Sharpen has an ABSOLUTE pixel radius (acutance belongs to the pixel
       grid) and is the only op that must know how much the image has been downscaled.
       Deliberately NOT an EditParams field: EditParams is the sidecar format AND the
       per-scope render-cache key, so a render detail there would be persisted to every
       sidecar and make the proxy and settle renders miss each other's cache entries. */
    float renderScale = 1.0f;

    /* Where this buffer sits in its FRAME, in this buffer's own pixels. frameW == 0 (the
       default) means the buffer IS the frame. Only a crop sets it -- the Detail patch,
       cutDetailRoi -- so that a whole-frame field (Highlights -'s local base, built on
       the StatSample) lands on the patch's pixels where it lands on the loupe's. */
    int frameX = 0, frameY = 0, frameW = 0, frameH = 0;

    /* The whole-frame statistics sample (see StatSampleSlot). statSample marks the
       sample itself, so developing it does not recurse into a sample of the sample. */
    std::shared_ptr<StatSampleSlot> statSlot = std::make_shared<StatSampleSlot>();
    bool statSample = false;

    bool isValid() const {
        return width > 0 && height > 0 &&
               rgb.size() == static_cast<size_t>(width) * static_cast<size_t>(height) * 3;
    }
};

/*
    READING PIXELS OUT OF A WorkingImage THAT HAS NOT BEEN THROUGH DEVELOP.

    Since RawColor stops at CameraNative, anything that samples img.rgb BEFORE
    Develop::Apply has run is looking at sensor primaries, not the working space. Two
    kinds of consumer care, and both must go through the helpers below rather than
    assuming Rec.709:

      - luminance    the mask halo guide, the raw-denoise blend: they weight channels by
                     how much each contributes to brightness.
      - color        the white-balance dropper and Auto WB: they hand a sampled color to
                     WhiteBalance::solve, whose forward chain ENDS in the working space,
                     so a camera-native sample would be solved against the wrong space
                     and return the wrong temperature.

    Both transforms are LINEAR, which is what makes them cheap to use correctly: an
    average of samples can be converted once, after averaging, instead of per sample.
*/

/* The luma weights appropriate to img's actual space. For camera-native pixels these are
   row 1 of (camToWorking . diag(asShotMul)) -- how much each CAMERA channel contributes
   to working-space luminance -- normalised to sum to 1. */
inline ColorSpaceMath::Luma lumaWeightsFor(const WorkingImage &img)
{
    const ColorSpaceMath::Luma w = ColorSpaceMath::lumaWeights(ColorSpaceMath::kWorking);
    if (img.space != ColorSpaceMath::ColorSpace::CameraNative || !img.cam.valid)
        return ColorSpaceMath::lumaWeights(img.space);

    const float lw[3] = {w.r, w.g, w.b};
    float o[3] = {0.0f, 0.0f, 0.0f};
    for (int j = 0; j < 3; ++j) {
        for (int i = 0; i < 3; ++i) o[j] += lw[i] * img.cam.camToWorking[i][j];
        o[j] *= img.cam.asShotMul[j];
    }
    const float sum = o[0] + o[1] + o[2];
    if (!(sum > 1e-6f)) return w;
    return { o[0] / sum, o[1] / sum, o[2] / sum };
}

/* Luminance of one pixel of img, in img's own space. */
inline float lumaOf(const WorkingImage &img, float r, float g, float b)
{
    const ColorSpaceMath::Luma w = lumaWeightsFor(img);
    return w.r * r + w.g * g + w.b * b;
}

/* Convert ONE color sampled from img.rgb into the WORKING space -- the same transform
   Develop's stage 0 applies to every pixel. A no-op when img is already converted. */
inline void toWorkingColor(const WorkingImage &img, float &r, float &g, float &b)
{
    if (img.space != ColorSpaceMath::ColorSpace::CameraNative || !img.cam.valid) return;
    const float cr = r * img.cam.asShotMul[0];
    const float cg = g * img.cam.asShotMul[1];
    const float cb = b * img.cam.asShotMul[2];
    r = img.cam.camToWorking[0][0]*cr + img.cam.camToWorking[0][1]*cg
      + img.cam.camToWorking[0][2]*cb;
    g = img.cam.camToWorking[1][0]*cr + img.cam.camToWorking[1][1]*cg
      + img.cam.camToWorking[1][2]*cb;
    b = img.cam.camToWorking[2][0]*cr + img.cam.camToWorking[2][1]*cg
      + img.cam.camToWorking[2][2]*cb;
}

/*
    Copy EVERY non-pixel field of src onto dst -- dimensions excepted, since a caller that
    resamples owns those.

    ONE PLACE, because there are two callers that must not diverge: assignReusing (which
    keeps dst's buffer) and WorkingImageCache::downscaled (which builds a proxy). Both
    used to list the fields by hand, and a field added to WorkingImage but missed in one
    of them does not fail to compile -- it silently ships the DEFAULT.

    That is not hypothetical: `space` was added for the camera-native decode and missed
    here, so a downscaled proxy claimed to be in the working space while still holding
    sensor pixels. Develop then skipped its input-profile stage and the interactive render
    came out strongly green (camera-native green is ~2x the other channels), snapping to
    the right color on the full-res settle pass that still had the tag. Add new fields
    HERE and both callers get them.
*/
inline void copyMetadata(WorkingImage &dst, const WorkingImage &src)
{
    dst.cam           = src.cam;
    dst.white         = src.white;
    dst.space         = src.space;
    dst.sceneReferred = src.sceneReferred;
    dst.decoderToneMapped = src.decoderToneMapped;
    dst.display       = src.display;
    dst.looked        = src.looked;
    dst.retouched     = src.retouched;
    dst.rawRenderTag  = src.rawRenderTag;
    dst.look          = src.look;
    dst.renderScale   = src.renderScale;
    dst.statSlot      = src.statSlot;
    dst.frameX        = src.frameX;
    dst.frameY        = src.frameY;
    dst.frameW        = src.frameW;
    dst.frameH        = src.frameH;
}

/* img's display (or looked) plane, to write: made if there is none, and its own if it was
   shared. */
inline std::vector<unsigned char> &
WritablePlane(const WorkingImage &img, std::shared_ptr<std::vector<unsigned char>> &plane)
{
    const size_t n = size_t(img.width) * size_t(img.height);
    if (!plane || plane->size() != n)
        plane = std::make_shared<std::vector<unsigned char>>(n, 0);
    else if (plane.use_count() > 1)
        plane = std::make_shared<std::vector<unsigned char>>(*plane);
    return *plane;
}
inline std::vector<unsigned char> &WritableDisplay(WorkingImage &img)
{
    return WritablePlane(img, img.display);
}
inline std::vector<unsigned char> &WritableLooked(WorkingImage &img)
{
    return WritablePlane(img, img.looked);
}

/*
    Copy src into dst REUSING dst's existing pixel buffer instead of replacing it.

    Plain assignment (dst = src) releases dst's buffer and allocates a new one. At proxy
    resolution that buffer is ~w*h*12 bytes -- 38 MB on a 3.1 MP proxy -- and on macOS a
    free that size goes back to the OS, so the next tick faults every page in again. It
    is not a rounding error: [DevTime] measured 29 ms per free against 2 ms to memcpy the
    same bytes, and an interactive Develop tick was spending 72% of its time there.

    vector::assign keeps the allocation whenever the capacity already fits, which for a
    scratch buffer reused tick after tick at one proxy size is always. Use this anywhere
    a WorkingImage is refilled on a hot path; use plain assignment when the destination
    is genuinely new.
*/
inline void assignReusing(WorkingImage &dst, const WorkingImage &src)
{
    /* Nothing to reuse -- dst has no allocation big enough. Take plain assignment, which
       is exactly what the one-shot callers (the full-res settle render, which allocates
       locally and should give its ~290 MB back) did before this helper existed. Forcing
       those down vector::assign's grow path instead measured 631 ms against 49 ms for
       the same copy at 24 MP, so the fast path here is load-bearing, not a nicety. */
    if (dst.rgb.capacity() < src.rgb.size()) {
        dst = src;
        return;
    }
    dst.width         = src.width;
    dst.height        = src.height;
    copyMetadata(dst, src);
    dst.rgb.assign(src.rgb.begin(), src.rgb.end());
}

#endif // WORKINGIMAGE_H
