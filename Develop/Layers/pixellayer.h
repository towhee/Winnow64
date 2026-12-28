#ifndef PIXELLAYER_H
#define PIXELLAYER_H

#include "Develop/editstack.h"
#include "Develop/Layers/layerstrokes.h"
#include "Develop/outputtransform.h"
#include <QImage>
#include <QMutex>
#include <QRect>
#include <QString>
#include <QTransform>
#include <atomic>
#include <functional>
#include <memory>
#include <vector>

/*
    DRAWING A PIXEL LAYER: where its pixels land on the photo, what has been brushed on
    them, and how the result goes over what is below. "Layers in Develop" in
    notes/Documentation.md. Qt only (no OpenCV), so tst_layers can pin it.

    THE PIXEL FORMAT. A layer's pixels are held as the working primaries (Rec.2020)
    ENCODED at gamma 2.2, PREMULTIPLIED by alpha, 16 bits a channel. The three choices:

      gamma 2.2      the space the scope compositor already blends masks in
                     (WorkingImageCache, kPerceptualMaskBlend), and close to the encoded
                     space Photoshop blends and resamples in, so a soft edge pasted from
                     it looks as it did there. Blended in linear light the same edge
                     comes out visibly lighter.
      premultiplied  resampling has to weigh color by coverage, or the undefined color
                     under a transparent pixel bleeds into the edge as a fringe.
      16 bits        8 bytes a pixel, not 16: a full-frame layer on a 50 MP photo is
                     400 MB as it is. An 8-bit sRGB value comes back as the same value.

    A picture with no transparency (a baked layer) is held without the alpha: 300 MB.

    Colors outside Rec.2020 are clipped to it on the way in; no output Winnow writes can
    show them.

    THESE ARE DISPLAY COLORS, as they were pasted, and stay so in the file and in memory:
    resampled as Photoshop would, exact, and free of any photo's tone mapping. They become
    SCENE LIGHT as they enter the stack, pixel by pixel, through the photo's own output
    transform run backwards (OutputTransform::Inverse, at float precision from these 16
    bits). So the layer shows as pasted, and adjusts as the photo does.

    THE FRAMES. A layer is placed in the ORIENTED frame (PixelContent), but the develop
    renders the UNROTATED source, so every raster is made in the source ("work") frame
    from the image's rotation in degrees -- as the masks are (buildMaskBuffer).
*/
namespace PixelLayer {

/* Premultiplied RGBA, 16 bits, row-major; or RGB when nothing in it is transparent. */
struct Bitmap {
    int w = 0, h = 0;
    bool opaque = false;
    std::vector<quint16> px;
    int channels() const { return opaque ? 3 : 4; }
    bool isValid() const
    {
        return w > 0 && h > 0 && px.size() == size_t(w) * size_t(h) * size_t(channels());
    }
    qint64 bytes() const { return qint64(px.size()) * qint64(sizeof(quint16)); }
};

/* One asset's pixels, with the halved copies a scaled-down render samples. Immutable to
   its users and shared between threads; the smaller levels are made on first use. */
class Source
{
public:
    explicit Source(Bitmap full);

    /* Another source's picture with a correction made to it: level k is that source's
       level k put through the filter, on first use. scale is 1/2^k. */
    using LevelFilter = std::function<Bitmap(const Bitmap &, double scale)>;
    Source(std::shared_ptr<const Source> of, LevelFilter filter);

    int width() const  { return w; }
    int height() const { return h; }
    qint64 bytes() const;
    /* What the levels made so far take. */
    qint64 madeBytes() const { return made; }

    /* Level k: 1/2^k of the size, rounded UP. Each pixel is the mean of the block it
       covers, the part of a block past the edge counting as transparent -- or not at all,
       in an opaque one. */
    std::shared_ptr<const Bitmap> level(int k) const;

    /* Different for every Source ever made: what a drawing of one is remembered by. */
    quint64 serial() const { return number; }

private:
    quint64 number = 0;
    int w = 0, h = 0;
    int channels = 4;
    std::shared_ptr<const Source> of;
    LevelFilter filter;
    mutable std::atomic<qint64> made{0};
    mutable QMutex mutex;
    mutable std::vector<std::shared_ptr<const Bitmap>> levels;
};

/* A layer drawn into (part of) a frame. x, y is the raster's corner in that part's own
   pixels. An empty raster is legal: the layer is in the stack but lies outside. */
struct Raster {
    int x = 0, y = 0, w = 0, h = 0;
    std::vector<quint16> px;            // premultiplied RGBA, as Bitmap
    /* The part of each pixel's coverage that is paint, on a layer copied from the photo:
       paint takes none of the photo's output steps and the copy some (see markDisplay).
       Empty = none is, or it makes no difference. */
    std::vector<quint16> painted;
    bool fromPhoto = false, beforeLook = false;         // PixelContent's
    bool isEmpty() const { return w <= 0 || h <= 0; }
};

/* ---- Placement ---- */

/* Layer pixels (origin at the layer's top left, y down) -> pixels of the ORIENTED frame
   ow x oh. A positive rotation turns the layer clockwise on screen. */
QTransform toOriented(const PixelContent &c, double ow, double oh);

/* ...and on to the unrotated work frame ww x wh, whose picture is turned `degrees`
   (0/90/180/270 clockwise) to be shown. */
QTransform toWork(const PixelContent &c, int ww, int wh, int degrees);

/* Drawn pixels per layer pixel in a frame whose long edge is longEdge. */
double scaleIn(const PixelContent &c, double longEdge);

/* Place a layer w x h at `scale` with its top left at topLeft (oriented frame ow x oh,
   pixels), unrotated. At scale 1 the corner is rounded to a whole pixel, so the layer's
   own pixels are drawn untouched (see draw). */
void place(PixelContent &c, QPointF topLeft, double scale, double ow, double oh);

/*
    COPYING PIXELS OUT OF THE PHOTO: the finished picture (16 bits, as shown) with a mask's
    coverage as its transparency. The mask is w x h, 0..1, in the unrotated work frame, and
    the picture is that frame turned `degrees`, as a render hands it back. Straight alpha.

    Coverage too faint to show (under 1/512, MaskFalloff's own cutoff) becomes none: a
    model's mask is rarely exactly 0 away from what it found, and the copy would otherwise
    be as large as the photo. A null image when the sizes do not match.
*/
QImage cutOut(const QImage &picture, const std::vector<float> &mask, int w, int h,
              int degrees);

/* The level of `Source` a render at `scale` samples: the one closest to 1:1. */
int levelFor(double scale);

/* ---- Drawing ---- */

/*
    The layer as it lands in a ww x wh work frame. window is the part of that frame to
    fill (the Detail patch); null = all of it.

    BICUBIC (Catmull-Rom) from the closest level, one inverse-mapped sample a pixel. At
    1:1, a quarter-turn rotation and a whole-pixel offset every sample lands on a pixel
    center, where the kernel is exactly (0,1,0,0): those pixels come through unchanged.

    THE STROKES GO ON THE LAYER AS IT LANDS, at the frame's own resolution, not on the
    layer's pixels before they are resampled: a brush edge is then as sharp as the render
    can show at any scale. packed is the content's strokeAsset (null = it has none); the
    strokes in the content come after those. Paint may go past the edge of the layer's own
    pixels, and a paint layer has none (src null): the raster is as large as it takes.

    TEXT AND SHAPES have none either (PixelContent::drawing, src null). They are drawn at
    the frame's resolution as the strokes are, one over the other, and the strokes go on
    them.

    WHAT A DRAG REPEATS IS REMEMBERED: the layer before its last stroke, and with none.
    While a brush is dragged only the last stroke changes, so a tick costs one stroke
    and a copy, not the whole list. Of several shapes on a layer each is remembered too: a
    drag changes one.
*/
std::shared_ptr<const Raster>
drawShared(const Source *src, const PixelContent &c, const LayerStrokes::List *packed,
           int ww, int wh, int degrees, const QRect &window = QRect());
Raster draw(const Source *src, const PixelContent &c, const LayerStrokes::List *packed,
            int ww, int wh, int degrees, const QRect &window = QRect());

/*
    The layer as the WHOLE PICTURE, for a baked one that fills the frame: scene light, rgb
    interleaved, for a ww x wh work frame or the window of it. Sampled as draw does,
    except that past its edge the layer goes on as its last pixel, so the picture has no
    hem where the two sizes differ by a fraction. Its transparency is ignored. False when
    the content is not the source's.
*/
bool fill(float *rgb, const Source &src, const PixelContent &c, int ww, int wh, int degrees,
          const QRect &window, const OutputTransform::Inverse &tone);

/* Is the layer a whole opaque picture lying exactly on the frame, so that nothing under
   it shows? Judged from the recipe alone. Its opacity and mask are the scope's. */
bool fillsFrame(const PixelContent &c);

/* The shares of the frame that take no LookTable (WorkingImage's planes, null = none), as
   they are before the layer is marked on them. */
struct LookShares {
    const uchar *display = nullptr, *looked = nullptr;
};

/*
    Lay a raster over the stack's scene light (working-space RGB, w x h, interleaved).
    mask, when given, is a further coverage per pixel (w x h). Soft edges are mixed as the
    display shows them (Inverse::Encode).

    look, given, allows for the profile's LookTable where the photo shows through: the
    photo takes the table and the layer does not, and a pixel that is part one and part the
    other takes it in part. Mixed without regard to that, the soft edge of a copy on a
    black and white profile showed the color the profile had taken out.
*/
void blendOver(float *rgb, int w, int h, const Raster &r, const float *mask,
               float opacity, const OutputTransform::Inverse &tone,
               const LookShares *look = nullptr);

/*
    A LAYER WITH ADJUSTMENTS goes on in two steps. paint puts its own color at full
    strength wherever it has any, on a copy of the picture below, and that is what gets
    developed: an adjustment that looks around itself (Clarity, Texture, a blur) then
    meets the photo past the layer's edge and not emptiness. blendEdited lays the result
    over the picture at the layer's coverage, once.

    Under a coverage of 8 of 255 the color has almost no bits left (a pasted 8-bit edge is
    premultiplied), so there paint fades into the photo.
*/
void paint(float *rgb, int w, int h, const Raster &r, const OutputTransform::Inverse &tone);
void blendEdited(float *rgb, const float *edited, int w, int h, const Raster &r,
                 const float *mask, float opacity, const OutputTransform::Inverse &tone,
                 const LookShares *look = nullptr);

/* Move a WorkingImage::display or looked plane (w x h) by the layer's coverage: toward
   `to` where it shows its own pixels, and toward toPaint where it shows paint
   (Raster::painted). */
void markDisplay(std::vector<uchar> &plane, int w, int h, const Raster &r,
                 const float *mask, float opacity, uchar to = 255, uchar toPaint = 255);

/* The raster's coverage as a w x h buffer (0..1), times mask and opacity: what the layer
   shows, for "Hide global image". */
std::vector<float> coverageOf(const Raster &r, int w, int h, const float *mask,
                              float opacity);

/* Everything a raster depends on, for the interactive cache's key. */
QByteArray keyOf(const PixelContent &c);

/* A small picture of a layer for the panels, sRGB, its coverage as transparency. */
QImage toImage(const Bitmap &b);

/* Linear <-> the layers' own gamma. */
float encode(float linear);
float decode(float encoded);

} // namespace PixelLayer

#endif // PIXELLAYER_H
