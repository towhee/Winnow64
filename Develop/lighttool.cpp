#include "Develop/lighttool.h"
#include "Main/global.h"
#include <QKeyEvent>
#include <QPainter>

namespace {

/* Viewport pixels. */
constexpr double kReach = 15.0;             // how near the sun the pointer has to be
constexpr double kSun = 8.0;                // its disk
constexpr double kMinRadius = 50.0, kMaxRadius = 160.0;

constexpr double kBehind = 1.5;             // the dashed ring, in dome radii
constexpr int kShowMs = 1500;               // setParams

/* The angle between the camera and the light, 0..180, and its distance from the center in
   dome radii. */
double distanceOf(double el)
{
    return el >= 0.0 ? (90.0 - el) / 90.0 : 1.0 - el / 90.0 * (kBehind - 1.0);
}
double heightOf(double distance)
{
    const double el = distance <= 1.0 ? 90.0 * (1.0 - distance)
                                      : -90.0 * (distance - 1.0) / (kBehind - 1.0);
    return std::clamp(el, -90.0, 90.0);
}

double lengthOf(QPointF v) { return std::hypot(v.x(), v.y()); }

} // namespace

LightTool::LightTool(const ToolCanvas &canvas, QObject *parent)
    : QObject(parent), canvas(canvas)
{
    showing.setSingleShot(true);
    showing.setInterval(kShowMs);
    connect(&showing, &QTimer::timeout, this, [this] { this->canvas.update(); });
}

void LightTool::begin(const QString &paramsJson)
{
    /* Called again whenever the panel is rebuilt. The drag in flight is ahead of what the
       panel was last told. */
    if (on && down) return;
    if (!on && G::isLogger) G::log("LightTool::begin");
    on = true;
    json = QJsonDocument::fromJson(paramsJson.toUtf8()).object();
    canvas.update();
}

void LightTool::end()
{
    if (!on) return;
    if (G::isLogger) G::log("LightTool::end");
    on = down = changed = over = false;
    json = QJsonObject();
    showing.stop();
    canvas.update();
}

void LightTool::setParams(const QString &paramsJson)
{
    if (!on || down) return;
    json = QJsonDocument::fromJson(paramsJson.toUtf8()).object();
    showing.start();
    canvas.update();
}

void LightTool::setHidden(bool hide)
{
    if (hidden == hide) return;
    hidden = hide;
    over = false;
    if (on) canvas.update();
}

QString LightTool::params() const
{
    return QString::fromUtf8(QJsonDocument(json).toJson(QJsonDocument::Compact));
}

/* ---- Where things are ---- */

QPointF LightTool::center() const
{
    return canvas.pictureInView().center();
}

double LightTool::radius() const
{
    const QRectF r = canvas.pictureInView();
    return std::clamp(0.3 * std::min(r.width(), r.height()), kMinRadius, kMaxRadius);
}

QPointF LightTool::towardOnScreen(double azimuth) const
{
    const double a = azimuth * 0.017453292519943295;
    const QPointF along(std::cos(a), std::sin(a));
    const QPointF from = ToolBox::photoAt(canvas, center());
    const double step = 50.0 * std::max(1e-6, ToolBox::photoPerPixel(canvas, center()));
    const QPointF v = ToolBox::viewAt(canvas, from + along * step)
                      - ToolBox::viewAt(canvas, from);
    const double len = lengthOf(v);
    return len > 1e-9 ? v / len : along;
}

double LightTool::azimuthOf(QPointF onScreen) const
{
    const double len = lengthOf(onScreen);
    if (len < 1e-9) return az();
    const QPointF v = ToolBox::photoAt(canvas, center() + onScreen * (50.0 / len))
                      - ToolBox::photoAt(canvas, center());
    if (lengthOf(v) < 1e-9) return az();
    return std::atan2(v.y(), v.x()) * 57.29577951308232;
}

QPointF LightTool::sunAt() const
{
    return center() + towardOnScreen(az()) * distanceOf(el()) * radius();
}

bool LightTool::isOnSun(QPointF at) const
{
    return on && !hidden && lengthOf(at - sunAt()) <= kReach;
}

bool LightTool::aim(QPointF offset, bool keepDirection)
{
    double azimuth = az();
    double distance = lengthOf(offset) / radius();
    if (keepDirection)
        distance = std::max(0.0, QPointF::dotProduct(offset, heldAlong) / radius());
    /* At the very center there is no direction: the one it had stays. */
    else if (distance * radius() >= 1.0)
        azimuth = azimuthOf(offset);
    /* Whole degrees, as the panel's sliders. Adding 0 makes a -0 plain. */
    azimuth = LightMask::wrapAz(std::round(azimuth)) + 0.0;
    const double height = std::round(heightOf(distance)) + 0.0;
    if (azimuth == az() && height == el()) return false;
    json["az"] = azimuth;
    json["el"] = height;
    canvas.update();
    return true;
}

/* ---- The mouse ---- */

bool LightTool::press(QPointF at)
{
    over = isOnSun(at);
    if (!over) return false;
    down = true;
    changed = false;
    grab = at - sunAt();
    heldAlong = towardOnScreen(az());
    emit opStarted();
    canvas.update();
    return true;
}

void LightTool::move(QPointF at, Qt::KeyboardModifiers mods)
{
    if (!on) return;
    if (!down) {
        const bool now = isOnSun(at);
        if (now == over) return;
        over = now;
        canvas.update();
        return;
    }
    if (!aim(at - grab - center(), mods & Qt::ShiftModifier)) return;
    changed = true;
    emit shaped(params(), false);
}

void LightTool::release()
{
    if (!down) return;
    down = false;
    canvas.update();
    /* What went out during the drag may have been held back (see ImageView). */
    if (changed) emit shaped(params(), true);
    changed = false;
}

bool LightTool::doubleClick(QPointF at)
{
    if (!isOnSun(at)) return false;
    json["az"] = LightMask::kDefaultAz;
    json["el"] = LightMask::kDefaultEl;
    over = isOnSun(at);
    canvas.update();
    emit shaped(params(), true);
    return true;
}

void LightTool::leave()
{
    if (!over || down) return;
    over = false;
    canvas.update();
}

QCursor LightTool::cursor() const
{
    return down ? Qt::ClosedHandCursor : over ? Qt::OpenHandCursor : Qt::ArrowCursor;
}

/* ---- Keys ---- */

bool LightTool::wants(const QKeyEvent *event) const
{
    /* `over` is left as it is when a nudge moves the sun from under the pointer, so a
       second press of the key carries on; the next move of the mouse decides afresh. */
    if (!on || hidden || !over || down) return false;
    const Qt::KeyboardModifiers mods = event->modifiers() & ~Qt::KeypadModifier;
    return (mods == Qt::NoModifier || mods == Qt::ShiftModifier)
           && !ToolBox::nudgeOf(event->key(), false).isNull();
}

bool LightTool::key(QKeyEvent *event)
{
    if (!wants(event)) return false;
    /* Two degrees: enough that whole degrees never round a nudge away. */
    const QPointF by = ToolBox::nudgeOf(event->key(), event->modifiers() & Qt::ShiftModifier)
                       * (2.0 / 90.0) * radius();
    if (aim(sunAt() - center() + by, false)) emit shaped(params(), true);
    return true;
}

/* ---- Paint ---- */

void LightTool::paint(QPainter *painter) const
{
    if (!on || hidden) return;
    const QPointF c = center(), sun = sunAt();
    const double r = radius();
    const bool behind = el() < 0.0;

    painter->save();
    painter->setRenderHint(QPainter::Antialiasing, true);
    painter->setBrush(Qt::NoBrush);

    /* Light lines over a dark one, to be seen on any photo. */
    auto line = [painter](const QColor &color, double width, auto draw,
                          Qt::PenStyle style = Qt::SolidLine) {
        /* The dark one is never broken: dashes scale with the width, so the two would
           not lie on each other. */
        painter->setPen(QPen(QColor(0, 0, 0, style == Qt::SolidLine ? 110 : 60),
                             width + 1.6, Qt::SolidLine, Qt::RoundCap));
        draw();
        painter->setPen(QPen(color, width, style, Qt::RoundCap));
        draw();
    };
    line(QColor(255, 255, 255, 190), 1.4, [&] { painter->drawEllipse(c, r, r); });
    if (down || behind)
        line(QColor(255, 255, 255, 120), 1.1,
             [&] { painter->drawEllipse(c, r * kBehind, r * kBehind); }, Qt::DashLine);

    /* From the center to the sun's edge. */
    const QPointF d = sun - c;
    const double len = lengthOf(d);
    if (len > kSun)
        line(QColor(255, 255, 255, 190), 1.4,
             [&] { painter->drawLine(c, c + d * ((len - kSun) / len)); });
    painter->setPen(QPen(QColor(0, 0, 0, 180), 1.2));
    painter->setBrush(QColor(255, 255, 255, 235));
    painter->drawEllipse(c, 3.0, 3.0);

    /* The sun: filled in front, a ring with a dark middle behind. */
    const QColor gold(255, 206, 70);
    const double rayTo = kSun + (over || down ? 9.0 : 7.0);
    painter->setBrush(Qt::NoBrush);
    line(gold, over || down ? 2.2 : 1.7, [&] {
        for (int k = 0; k < 8; ++k) {
            const double a = k * 0.7853981633974483;
            const QPointF u(std::cos(a), std::sin(a));
            painter->drawLine(sun + u * (kSun + 3.0), sun + u * rayTo);
        }
    });
    painter->setPen(QPen(behind ? gold : QColor(0, 0, 0, 180), behind ? 2.2 : 1.2));
    painter->setBrush(behind ? QColor(40, 34, 14, 230) : gold);
    painter->drawEllipse(sun, kSun, kSun);
    painter->restore();
}
