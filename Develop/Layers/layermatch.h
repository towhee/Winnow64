#ifndef LAYERMATCH_H
#define LAYERMATCH_H

#include <QImage>
#include <QPoint>
#include <QPointF>
#include <QRect>
#include <QSize>

/*
    WHERE A PASTED LAYER BELONGS ON THE PHOTO ("Layers in Develop" in
    notes/Documentation.md).

    The usual paste is a selection from the SAME photo, worked on in Photoshop, and the
    clipboard's image formats say nothing of where it came from. The picture itself does:
    its features are found again on the photo (SIFT, from the panorama merge) and the
    move, scale and turn they agree on is where the layer goes. Pixels from another photo
    find nothing, or matches that agree on nothing, and are left to the caller to center.

    A SIMILARITY, not a homography: a copied selection was only ever moved, scaled and
    turned, and with four degrees of freedom two matches make a candidate, so a small
    selection with few features still places.

    Slow (about a second on a 50 MP photo, most of it finding features): worker thread.
*/
namespace LayerMatch {

struct Result {
    bool ok = false;
    double scale = 1.0;             // photo pixels per layer pixel
    double rotation = 0.0;          // degrees clockwise
    QPointF center;                 // the layer's, in full-size photo pixels
    /* The layer is the photo's own size and way up: put its corner on a whole pixel and
       it is drawn untouched. topLeft is that corner (Refine sharpens it). */
    bool oneToOne = false;
    QPointF topLeft;
    int matches = 0, inliers = 0;   // for the issue log
};

/* photo: the photo as shown, uncropped, at any size; full: its full size. */
Result Find(const QImage &layer, const QImage &photo, QSize full);

/*
    A one-to-one match to the exact pixel. patch is a piece of the full-size photo whose
    top left is at patchAt; guess the layer's top left from Find. Slides the layer up to
    kReach pixels each way and keeps the best agreement. Returns guess, rounded, when the
    patch does not reach the layer or nothing agrees.
*/
constexpr int kReach = 4;
QPoint Refine(const QImage &layer, const QImage &patch, QPoint patchAt, QPointF guess);

/* A square of the layer, at most `side`, that is as solid as any: where to ask for
   Refine's patch. In layer pixels. */
QRect SolidSquare(const QImage &layer, int side);

} // namespace LayerMatch

#endif // LAYERMATCH_H
