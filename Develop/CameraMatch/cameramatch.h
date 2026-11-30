#ifndef CAMERAMATCH_H
#define CAMERAMATCH_H

#include <QString>
#include <functional>
#include <memory>
#include <vector>

#include "Develop/workingimage.h"
#include "ImageFormats/Dcp/dcp.h"

/*
    CAMERA MATCH -- greycard trial C4 (notes/GreycardPlan.md section 4.1.1): the maker's
    picture style fitted from the JPEG every raw carries, and written as an ordinary DNG
    camera profile (form A: a ForwardMatrix, a ProfileLookTable and a ProfileToneCurve),
    so the Profile row, hover, presets and the sidecar's cameraProfile key all work on it
    unchanged, and the .dcp opens in Lightroom or RawTherapee too.

    THIS FILE IS THE FIT AND ITS SCORE. Pure of the decoder and the GUI, so it unit-tests
    on synthetic frames (tst_cameramatch). Develop/CameraMatch/cameramatchrunner.* makes
    the Frames from raws (decode, lens profile, camera JPEG, registration, blocks); the
    sheet (cameramatchsheet.*) is the UI.

    WHAT IS FITTED, against what. A Frame is a list of block pairs: Winnow's develop of
    the raw at defaults (x, linear working space, after stage 0 with Winnow Standard as
    a DCP -- CameraProfileStore::synthesizeStandard, dual illuminant) and the camera's
    JPEG over the same block (y, linear sRGB). The fitted profile renders, per pixel:

        x -> ForwardMatrix change (M, a 3x3 in linear ProPhoto, rows summing to 1)
          -> x 2^(exposure slider) x 2^BaselineExposureOffset
          -> LookTable (36 x 8 x 8 hue/sat/value, sRGB-encoded HSV in ProPhoto)
          -> ProfileToneCurve, hue-preserving in the working space, with Winnow's knee
             and roll-off above output 0.60 (Develop/cameracurve.h)
          -> sRGB

    in the order the DCP applies (Develop/outputlook.h), and the fit runs in that order
    (plan 4.1.1 step 6): the curve on the neutrals first (a white-preserving matrix and
    a table that holds greys cannot move a neutral, so the curve is fitted alone), then
    the camera's blocks are taken back through the curve's inverse, then the matrix,
    then the table on what the matrix leaves.

    EXPOSURE stays with the Exposure slider: each frame gets the EV that lands its median
    Oklab L on the camera's, as the camera-JPEG harness does. The group's median EV is
    the look's BaselineExposureOffset, so at defaults the profile lands the camera's
    usual brightness; the per-frame remainder is the scene-adaptive part a look cannot
    carry. Solved under the base first, then again under the fitted look, and refitted.

    VERIFIED THROUGH THE REAL RENDER (step 7): every score below is the block pixels run
    through Develop::InputMatrixUnexposed (old and new profile), Develop::
    ApplyProfileTables and OutputTransform::ToImage16 -- the code the app renders with --
    never the fitter's own model. Held out over five folds, by frame.

    BEHIND G::greycard: only the Rory build reaches the sheet, and the Camera Match folder
    is listed only while the trials are on (CameraProfileStore::forModel).
*/
namespace CameraMatch {

/* ProfileCalibrationSignature of every profile this writes: how the renderer knows a
   Camera Match profile (its Auto tone mapping is its own curve) and how the sheet knows
   which files are its. */
constexpr const char *kSignature = "net.winnow.cameramatch";

/* Bump with any change to the fit that changes what a profile does to a picture; a
   profile from an older fit is marked "refit" in the Profile row. */
constexpr int kFitVersion = 1;

constexpr int kHueDivs = 36;
constexpr int kSatDivs = 8;
constexpr int kValDivs = 8;

/* Frames a group needs before it is fitted at all, and before the sheet stops warning
   that the fit is thin (greycard's 20 to 40 a group). */
constexpr int kMinFrames = 8;
constexpr int kGoodFrames = 20;

/* One block pair. */
struct Block {
    float x[3];         // Winnow at defaults, linear working space, exposure 0
    float y[3];         // the camera's JPEG, linear sRGB
    float rad;          // from the frame's center, each axis 0..1 (corner = 0.707)
};

struct Frame {
    QString path;
    CameraColor cam;    // as-shot solved under base, no profile attached
    std::shared_ptr<const Dcp::Profile> base;   // Winnow Standard as a DCP
    std::vector<Block> blocks;
    float corr = 0.0f;  // registration correlation
};

/* The fitted look, in the profile's own terms. */
struct Look {
    double m[3][3] = {{1, 0, 0}, {0, 1, 0}, {0, 0, 1}};  // linear ProPhoto, rows sum 1
    std::vector<float> curve;       // ProfileToneCurve pairs, 0..1, x ascending
    Dcp::Table3D table;             // ProfileLookTable, sRGB encoding
    float exposureOffset = 0.0f;    // BaselineExposureOffset, EV
    bool mono = false;              // the camera's JPEGs were grey
};

/*
    The Camera Match profile for one body: base's ColorMatrices, illuminants and
    per-camera corrections unchanged (so the white balance and the Temp readout are Winnow
    Standard's), a ForwardMatrix per illuminant that is the base's own (derived from its
    ColorMatrix exactly as the no-ForwardMatrix path derives it) with M composed in, and
    the look. ProfileName "Camera Match: <style>".
*/
std::shared_ptr<Dcp::Profile> MakeProfile(const Dcp::Profile &base, const Look &look,
                                          const QString &style);

/* The look back out of a profile this wrote, for borrowing it onto another body: the
   tables, curve and offset from the profile, M from the fit's JSON (passed in). */
Look LookFromProfile(const Dcp::Profile &p, const double m[3][3]);

/*
    The frame's blocks through the REAL render: profile null = Winnow's default (Winnow
    Standard, Standard roll-off); else the profile at its own curve (Profile curve).
    ev is the Exposure slider. out = linear sRGB, 3 per block.
*/
bool RenderBlocks(const Frame &f, const std::shared_ptr<const Dcp::Profile> &profile,
                  float ev, std::vector<float> &out);

/* The Exposure slider value that lands the frame's median Oklab L on the camera's. */
float SolveExposure(const Frame &f, const std::shared_ptr<const Dcp::Profile> &profile);

struct FrameScore {
    QString path;
    float ev = 0.0f;        // exposure slider used
    double dE = 0.0;        // mean Oklab dE over the frame's blocks
    double dC = 0.0;        // mean Oklab chroma difference (a, b only)
    double dL = 0.0;        // mean signed Oklab L difference (render - camera)
};

/* Each frame scored through the real render, at its own solved exposure. */
std::vector<FrameScore> Score(const std::vector<Frame> &frames,
                              const std::shared_ptr<const Dcp::Profile> &profile);

/* Mean of the frames' dE / dC. */
double MeanDE(const std::vector<FrameScore> &s);
double MeanDC(const std::vector<FrameScore> &s);

/* Is this set monochrome: the camera's blocks grey while Winnow's carry color? */
bool DetectMono(const std::vector<Frame> &frames);

/*
    Fit a look to frames at the given per-frame EVs (exposure total: offset + slider).
    The fit's model only -- what FitGroup calls each pass.
*/
Look FitLook(const std::vector<Frame> &frames, const std::vector<float> &ev, bool mono);

struct GroupResult {
    bool ok = false;
    QString message;                // why not, when !ok
    Look look;
    std::shared_ptr<Dcp::Profile> profile;
    int frames = 0;
    int blocks = 0;
    int folds = 0;
    double dEWinnow = 0.0, dCWinnow = 0.0;      // Winnow Standard, default render
    double dEFit = 0.0, dCFit = 0.0;            // in sample
    double dEHeld = 0.0, dCHeld = 0.0;          // held out
    double radialDL = 0.0;          // Oklab L left at the corner (render - camera)
    std::vector<FrameScore> perFrame;           // in sample, final profile
};

/*
    The whole group: fit (two passes of exposure and look), the held-out score over
    min(5, frames) folds, and the final fit on every frame. stage() reports progress
    text; aborted() is polled between steps. Every frame must share one body (one base).
*/
GroupResult FitGroup(const std::vector<Frame> &frames, const QString &style,
                     const std::function<bool()> &aborted = {},
                     const std::function<void(const QString &)> &stage = {});

} // namespace CameraMatch

#endif // CAMERAMATCH_H
