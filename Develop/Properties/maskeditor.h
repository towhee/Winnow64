#ifndef MASKEDITOR_H
#define MASKEDITOR_H

#include "Develop/Properties/paneleditor.h"
#include "Develop/editstack.h"      // MaskComponent
#include <QPointer>
#include <QString>
#include <QPointF>
#include <QVector>

class ColorRangeWheel;
class QButtonGroup;

/*
    MaskEditor -- a PanelEditor that renders ONE mask tool's settings inside the MaskPanel
    (above the Scope list). It reuses PanelEditor's tree-styled slider/checkbox rows, so
    the controls look identical to Exposure/Contrast, and adds the per-tool row set plus
    the Color Range hue/sat wheel.

    It carries no model state: DevelopProperties calls showTool() with the tool's current
    MaskComponent and handles the change signals (PanelEditor::settingChanged for the
    sliders/checkboxes, wheelChanged for the wheel). The rows mirror
    DevelopProperties::addToolRow. Color Range hosts a ColorRangeWheel; the wheel and its
    Hue/Sat sliders are kept in step inside this class, and the values reported out.
*/
class MaskEditor : public PanelEditor
{
    Q_OBJECT
public:
    explicit MaskEditor(QWidget *parent = nullptr);

    /* Build + seed the rows for the tool being edited (reads m.tool, m.feather,
       m.inverted, and m.paramsJson for size/flow/range/hue/sat). firstSubmask and
       effectiveOp serve the Refine Brush's Mode row: its Add/Remove IS the op, a pending
       submask's real op is the caller's pendingOp rather than m.op, and the first
       submask cannot Remove (there is nothing above it to remove from). */
    void showTool(const MaskComponent &m, bool firstSubmask = false, int effectiveOp = -1);
    /* Color Range: push the pipette-sampled colors into the wheel (hue 0..360, sat
       0..1). No-op unless a Color Range tool is showing. */
    void setWheelSamples(const QVector<QPointF> &samples);
    /* Re-check the Operation radio (op changed from the band menu, a modifier on a
       pending submask, or undo). Programmatic: no settingChanged. */
    void setOpValue(int op);
    /* The last row's rect in this view's coordinates when that row is a checkbox (its
       value column is mostly empty, so a button can sit level with it), else null.
       MaskPanel puts [Done] there. */
    QRect lastCheckboxRowRect() const;
    /* Build + seed the MASK-level rows -- Feather, which softens the whole folded mask,
       Edge, which grows or shrinks it, and Halo, which pulls its boundary onto the
       picture's real edge. A second MaskEditor instance renders these above the
       selected submask's settings, so it needs its own populate and its own
       settingChanged consumer (the keys are "scopeMaskFeather" / "scopeMaskEdge" /
       "scopeHalo" / "scopeOpacity" / "scopeInvert", not the per-submask spellings).
       Opacity (0..1, shown in percent) scales the whole mask; Invert flips it first.

       haloUseful = this mask has at least one submask with an edge in the picture to
       work from. False (an all-gradient mask) greys the Halo row and says why, rather
       than leaving a live slider that does nothing. */
    void showMaskLevel(float feather, float edge, float halo, bool haloUseful,
                       float opacity = 1.0f, bool inverted = false);
    /* The Refine Edge rows (Develop/edgematte.h), added after Halo by showMaskLevel
       when kRefineEdgeEnabled: the band radius and the "Paint refine area"
       tick. Call before showMaskLevel; it seeds them. */
    void setRefineEdgeValues(float radius, bool painting)
        { refineRadius = radius; refinePainting = painting; }

signals:
    /* Color Range wheel dragged: hue bounds in degrees, sat bounds in 0..100, commit on
       release. */
    void wheelChanged(int hueLo, int hueHi, int satLo, int satHi, bool commit);
    /* The Refine Edge slider was taken hold of (true) or let go (false; see Slider). */
    void refineEdgeHeld(bool held);

public slots:
    void itemChange(QModelIndex index) override;   // add wheel sync, then settingChanged

private:
    void addColorRangeWheel(const MaskComponent &m);   // build + wire the wheel row
    /* "Operation  (o) Add  ( ) Subtract  ( ) Intersect": settingChanged("maskOp", op).
       Subtract / Intersect are disabled on the first submask. */
    void addOpRow(int op, bool firstSubmask);
    void onWheelBounds(bool commit);               // wheel drag -> sliders + wheelChanged
    void syncWheelFromSliders();                   // Hue/Sat sliders -> wheel band

    ColorRangeWheel *wheel = nullptr;              // Color Range only; null otherwise
    QPointer<QButtonGroup> opGroup;                // the Operation radios; null for Refine
    float refineRadius = 0.0f;      // setRefineEdgeValues
    bool  refinePainting = false;
};

#endif // MASKEDITOR_H
