#include "Develop/Samples/colorsamples.h"
#include "Datamodel/keptcolors.h"
#include "Main/global.h"

#include <QSettings>

ColorSamples *ColorSamples::self = nullptr;

namespace {

constexpr char kRecentKey[] = "Develop/Colors/recent";
constexpr char kPaintRecentKey[] = "Develop/Paint/recent";      // until 2026-12-29

void copy3(float to[3], const float from[3]) { std::copy(from, from + 3, to); }

}   // namespace

ColorSamples::ColorSamples(QObject *parent) : QObject(parent)
{
    if (G::isLogger) G::log("ColorSamples::ColorSamples");
    self = this;
    for (const KeptColors::Kept &k : KeptColors::All()) {
        Color c;
        c.id = nextId++;
        c.keptId = k.id;
        copy3(c.rgb, k.rgb);
        cols << c;
    }
    if (!G::settings) return;
    /* The colors painted with were Paint's own list before every button shared one. */
    const QStringList names =
        G::settings->value(kRecentKey, G::settings->value(kPaintRecentKey)).toStringList();
    for (const QString &name : names)
        if (QColor(name).isValid() && used.size() < kRecent) used << QColor(name);
}

/* ---- Points ---- */

const ColorSample *ColorSamples::point(int number) const
{
    for (const ColorSample &s : pts) if (s.number == number) return &s;
    return nullptr;
}

void ColorSamples::setPoints(const QVector<ColorSample> &points)
{
    pts = points;
    dirty = false;
    if (selKind == Point) { selKind = None; selId = 0; }
    emit changed();
}

int ColorSamples::addPoint(QPointF at, const float rgb[3])
{
    if (isFull()) return 0;
    ColorSample s;
    s.number = ColorSampling::nextNumber(pts);
    if (s.number == 0) return 0;
    s.at = at;
    copy3(s.was, rgb);
    copy3(s.now, rgb);
    /* In the order of their numbers, wherever a freed one falls. */
    const auto after = std::find_if(pts.begin(), pts.end(), [&s](const ColorSample &o) {
        return o.number > s.number; });
    pts.insert(after, s);
    dirty = true;
    selKind = Point;
    selId = s.number;
    emit changed();
    return s.number;
}

void ColorSamples::movePoint(int number, QPointF at, const float rgb[3], bool done)
{
    for (ColorSample &s : pts) {
        if (s.number != number) continue;
        s.at = at;
        s.inFrame = true;
        copy3(s.now, rgb);
        /* Another place is another color: the trail starts again from here. */
        copy3(s.was, rgb);
        if (done) dirty = true;
        emit changed();
        return;
    }
}

void ColorSamples::removePoint(int number)
{
    const auto gone = pts.removeIf([number](const ColorSample &s) {
        return s.number == number; });
    if (!gone) return;
    dirty = true;
    if (selKind == Point && selId == number) { selKind = None; selId = 0; }
    emit changed();
}

void ColorSamples::clearPoints()
{
    if (pts.isEmpty()) return;
    pts.clear();
    dirty = true;
    if (selKind == Point) { selKind = None; selId = 0; }
    emit changed();
}

void ColorSamples::restartTrails()
{
    if (pts.isEmpty()) return;
    for (ColorSample &s : pts) copy3(s.was, s.now);
    dirty = true;
    emit changed();
}

void ColorSamples::turnPoints(int degrees)
{
    if (pts.isEmpty()) return;
    ColorSampling::turn(pts, degrees);
    dirty = true;
    emit changed();
}

void ColorSamples::reread(const std::function<bool(QPointF, float[3])> &read)
{
    bool any = false;
    for (ColorSample &s : pts) {
        float rgb[3];
        const bool on = read(s.at, rgb);
        if (on != s.inFrame) { s.inFrame = on; any = true; }
        if (!on || std::equal(rgb, rgb + 3, s.now)) continue;
        copy3(s.now, rgb);
        any = true;
    }
    if (any) emit changed();
}

/* ---- Colors ---- */

const ColorSamples::Color *ColorSamples::color(int id) const
{
    for (const Color &c : cols) if (c.id == id) return &c;
    return nullptr;
}

int ColorSamples::addColor(const float rgb[3], bool keep)
{
    if (isFull()) {
        error = tr("there are already %1 samples").arg(ColorSampling::kMaxSamples);
        return 0;
    }
    Color c;
    c.id = nextId++;
    copy3(c.rgb, rgb);
    cols << c;
    selKind = Loose;
    selId = c.id;
    if (!keep || !keepColor(c.id)) emit changed();
    return c.id;
}

bool ColorSamples::keepColor(int id)
{
    for (Color &c : cols) {
        if (c.id != id || c.keptId) continue;
        c.keptId = KeptColors::Add(c.rgb);
        if (!c.keptId) { error = KeptColors::LastError(); return false; }
        emit changed();
        return true;
    }
    return true;
}

bool ColorSamples::removeColor(int id)
{
    for (int k = 0; k < cols.size(); ++k) {
        if (cols.at(k).id != id) continue;
        if (cols.at(k).keptId && !KeptColors::Remove(cols.at(k).keptId)) {
            error = KeptColors::LastError();
            return false;
        }
        cols.removeAt(k);
        if (selKind == Loose && selId == id) { selKind = None; selId = 0; }
        emit changed();
        return true;
    }
    return true;
}

void ColorSamples::noteUsed(const QColor &color)
{
    if (!color.isValid()) return;
    const QColor c(color.rgb());
    if (!used.isEmpty() && used.first() == c) return;
    used.removeAll(c);
    used.prepend(c);
    if (used.size() > kRecent) used.resize(kRecent);
    QStringList names;
    for (const QColor &u : std::as_const(used)) names << u.name();
    if (G::settings) G::settings->setValue(kRecentKey, names);
    emit changed();
}

/* ---- The lit one ---- */

void ColorSamples::select(Kind kind, int id)
{
    if (selKind == kind && selId == id) return;
    selKind = kind;
    selId = id;
    emit changed();
}

bool ColorSamples::selectedColor(float rgb[3], QString *name) const
{
    if (selKind == Point) {
        const ColorSample *s = point(selId);
        if (!s) return false;
        copy3(rgb, s->now);
        if (name) *name = QString::number(s->number);
        return true;
    }
    const Color *c = selKind == Loose ? color(selId) : nullptr;
    if (!c) return false;
    copy3(rgb, c->rgb);
    if (name) *name = tr("Color");
    return true;
}

QString ColorSamples::tableText() const
{
    QStringList lines{ColorSampling::headerText()};
    for (const ColorSample &s : pts)
        lines << ColorSampling::rowText(QString::number(s.number), s.now);
    for (const Color &c : cols) lines << ColorSampling::rowText(tr("Color"), c.rgb);
    return lines.join('\n') + '\n';
}

QColor ColorSamples::toColor(const float rgb[3])
{
    return QColor::fromRgbF(qBound(0.0f, rgb[0], 1.0f), qBound(0.0f, rgb[1], 1.0f),
                            qBound(0.0f, rgb[2], 1.0f));
}

/* ---- One color, for a color button ---- */

void ColorSamples::requestPick(QObject *owner, const std::function<void(QColor)> &take,
                               const QString &name)
{
    pickFor = name;
    pickOwner = owner;
    pickTake = take;
    emit pickRequested();
}

void ColorSamples::finishPick(const float rgb[3])
{
    /* Emptied first: taking the color can ask for another. */
    const std::function<void(QColor)> take = std::move(pickTake);
    pickTake = nullptr;
    const bool alive = !pickOwner.isNull();
    emit pickEnded();
    if (take && alive) take(toColor(rgb));
}

void ColorSamples::cancelPick()
{
    if (!pickTake) return;
    pickTake = nullptr;
    emit pickEnded();
}
