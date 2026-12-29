#ifndef LIGHTTOOL_H
#define LIGHTTOOL_H

#include "Develop/lightmask.h"
#include "Develop/toolcanvas.h"
#include <QCursor>
#include <QObject>
#include <QTimer>

class QKeyEvent;
class QPainter;

/*
    THE LIGHTING SUBMASK'S SUN ON THE CANVAS (Develop/lightmask.h). A class of its own, as
    SelectionTool is: ImageView owns one, hands it the mouse and keys while a Lighting
    submask is open, and lets it paint. It knows the canvas only through ToolCanvas.

    IT HOLDS NO RECIPE. DevelopProperties owns the submask: begin() reads its paramsJson
    and every gesture goes back out as shaped(). It changes only `az` and `el` and carries
    the other keys (Spread, Ambient) through untouched.

    THE DOME is a circle in the middle of the part of the photo in view, a constant size
    on screen. The sun's place on it is the light's direction, seen from the camera:

        the center       the light is at the camera
        the circle       it comes from the side
        past the circle  it comes from behind, as far as the dashed ring, straight behind

    Distance from the center is the ANGLE away from the camera, not its projection: that
    way every degree is as easy to set as the next, and there is room for the light behind.

    Drag the sun to aim (Shift = keep the direction and change only the height),
    double-click it to go back to the starting light, and with the pointer on it the arrow
    keys nudge it (Shift = ten times as far). The arrows are claimed only there, since
    everywhere else they go to the next photo.
*/
class LightTool : public QObject
{
    Q_OBJECT
public:
    explicit LightTool(const ToolCanvas &canvas, QObject *parent = nullptr);

    void begin(const QString &paramsJson);
    void end();
    bool isActive() const { return on; }
    /* The panel's sliders moved the light. The dome shows for a moment, though the
       pointer is not over the photo, so the user sees what the slider does. */
    void setParams(const QString &paramsJson);
    bool isShowing() const { return showing.isActive(); }
    /* H: what is not shown cannot be dragged. */
    void setHidden(bool hide);

    /* Mouse, in viewport pixels. press and doubleClick: was it on the sun? */
    bool press(QPointF at);
    void move(QPointF at, Qt::KeyboardModifiers mods);      // hover, or the drag
    void release();
    bool doubleClick(QPointF at);
    void leave();
    bool isDown() const { return down; }
    QCursor cursor() const;

    /* wants: would key() use this one? (MW claims it from the global shortcuts first.) */
    bool wants(const QKeyEvent *event) const;
    bool key(QKeyEvent *event);

    QString params() const;
    void paint(QPainter *painter) const;                    // viewport coordinates

    QPointF center() const;
    double radius() const;                                  // of the dome's circle
    QPointF sunAt() const;

signals:
    /* The submask's new paramsJson. done = the gesture is over. */
    void shaped(const QString &params, bool done);
    /* A drag began: the modifiers held now say the submask's op. */
    void opStarted();

private:
    double az() const { return json.value("az").toDouble(LightMask::kDefaultAz); }
    double el() const { return json.value("el").toDouble(LightMask::kDefaultEl); }
    /* The light's direction round the photo as a unit vector on screen, and back: a
       straightened photo's own right is not the screen's. */
    QPointF towardOnScreen(double azimuth) const;
    double azimuthOf(QPointF onScreen) const;
    bool isOnSun(QPointF at) const;
    /* Put the sun at an offset from the center. False = the light did not change. */
    bool aim(QPointF offset, bool keepDirection);

    ToolCanvas canvas;
    bool on = false;
    bool hidden = false;
    QJsonObject json;
    bool down = false, changed = false;
    bool over = false;              // the pointer is on the sun
    QPointF grab;                   // from the sun to where it was pressed
    QPointF heldAlong;              // the sun's direction on screen when pressed
    QTimer showing;
};

#endif // LIGHTTOOL_H
