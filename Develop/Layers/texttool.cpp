#include "Develop/Layers/texttool.h"
#include "Main/global.h"
#include <QGuiApplication>
#include <QPainter>
#include <QPolygonF>
#include <QStyleHints>
#include <algorithm>
#include <utility>

namespace {
constexpr double kReach = 10.0;             // viewport px round a text that still are it
}

TextTool::TextTool(const ToolCanvas &canvas, QObject *parent)
    : QObject(parent), canvas(canvas)
{
    connect(&blinker, &QTimer::timeout, this, [this] {
        lit = !lit;
        this->canvas.update();
    });
}

void TextTool::begin(const PixelContent &c)
{
    if (G::isLogger) G::log("TextTool::begin");
    on = true;
    selecting = typing = false;
    drag = {};
    hover = ShapeEdit::None;
    anchor = position = 0;
    setContent(c);
}

void TextTool::end()
{
    if (!on) return;
    if (G::isLogger) G::log("TextTool::end");
    on = selecting = typing = false;
    drag = {};
    blinker.stop();
    canvas.update();
}

void TextTool::setContent(const PixelContent &c)
{
    if (drag.moved) return;                 // the gesture in flight owns it
    take(c);
}

void TextTool::take(const PixelContent &c)
{
    content = c;
    if (shown != c.drawing) {
        shown = c.drawing;
        text = shown.isEmpty() ? nullptr : LayerDrawing::Read(shown);
        if (text && text->kind != LayerDrawing::Kind::Text) text = nullptr;
        carets = text ? LayerDrawing::CaretsOf(*text) : LayerDrawing::Carets();
    }
    if (on) canvas.update();
}

void TextTool::setCaret(int newAnchor, int newPosition, bool takesKeys)
{
    anchor = newAnchor;
    position = newPosition;
    typing = takesKeys;
    if (on) blink();
}

void TextTool::blink()
{
    /* Lit from now: a caret that moves is always seen. 0 = the system's does not blink. */
    lit = true;
    const int time = QGuiApplication::styleHints()->cursorFlashTime() / 2;
    if (typing && time > 0) blinker.start(time);
    else blinker.stop();
    canvas.update();
}

/* ---- Coordinates ---- */

QPointF TextTool::photoAt(QPointF view) const
{
    const QPointF n = canvas.toNorm(view);
    const QSizeF f = canvas.frame();
    return QPointF(n.x() * f.width(), n.y() * f.height());
}

QPointF TextTool::viewAt(QPointF em) const
{
    const QSizeF f = canvas.frame();
    if (!text || f.isEmpty()) return QPointF();
    const QPointF p = PixelLayer::toOriented(content, f.width(), f.height())
        .map((text->at + em * text->size) * double(std::max(content.w, content.h)));
    return canvas.toView(QPointF(p.x() / f.width(), p.y() / f.height()));
}

QPointF TextTool::emAt(QPointF view) const
{
    const QSizeF f = canvas.frame();
    const double unit = std::max(content.w, content.h);
    if (!text || f.isEmpty() || !(unit > 0.0) || !(text->size > 0.0)) return QPointF();
    bool ok = false;
    const QPointF p = PixelLayer::toOriented(content, f.width(), f.height()).inverted(&ok)
                          .map(photoAt(view));
    return ok ? (p / unit - text->at) / text->size : QPointF();
}

bool TextTool::isOver(QPointF view) const
{
    if (!text || carets.isEmpty() || text->text.isEmpty()) return false;
    const double em = QLineF(viewAt(QPointF(0, 0)), viewAt(QPointF(0, 1))).length();
    if (!(em > 0.0)) return false;
    const double r = kReach / em;
    return carets.box().adjusted(-r, -r, r, r).contains(emAt(view));
}

int TextTool::placeAt(QPointF view) const
{
    return text ? carets.nearest(emAt(view)) : -1;
}

/* ---- The handles ---- */

bool TextTool::hasHandles() const
{
    return text && !carets.isEmpty() && !text->letters.box.isEmpty();
}

ItemHandles::Quad TextTool::quadOf(const QRectF &r) const
{
    return {viewAt(r.topLeft()), viewAt(r.topRight()), viewAt(r.bottomRight()),
            viewAt(r.bottomLeft())};
}

ItemHandles::Quad TextTool::box() const
{
    return ToolBox::grown(quadOf(carets.box()), ItemHandles::kOut);
}

int TextTool::handleAt(QPointF view) const
{
    if (!on || !hasHandles() || canvas.frame().isEmpty() ||
        carets.box().contains(emAt(view)))
        return ShapeEdit::None;
    return ItemHandles::at(ItemHandles::ofText(box()), view);
}

QCursor TextTool::cursor() const
{
    const int h = drag.isOn() ? drag.handle : hover;
    return h == ShapeEdit::None || !hasHandles()
        ? Qt::IBeamCursor
        : ItemHandles::cursor(ItemHandles::ofText(box()), h, drag.isOn());
}

/* ---- Mouse ---- */

void TextTool::press(QPointF at, Qt::KeyboardModifiers mods)
{
    if (!on) return;
    pointer = at;
    if (const int h = handleAt(at); h != ShapeEdit::None) {
        drag = ItemHandles::grab(h, content, carets.box(), at);
        /* The click took the keys from the box: a Backspace now must not be the photo's. */
        emit caretWanted(anchor, position);
        canvas.update();
        return;
    }
    const bool here = isOver(at);
    if (!here)                                      // comes back with what is there now
        emit pressedAway(photoAt(at), !canvas.onPicture || canvas.onPicture(at));
    if (!on || !isOver(at)) return;
    const int place = placeAt(at);
    if (place < 0) return;
    grabbed = here && (mods & Qt::ShiftModifier) ? anchor : place;
    selecting = true;
    emit caretWanted(grabbed, place);
}

void TextTool::move(QPointF at, Qt::KeyboardModifiers mods)
{
    if (!on) return;
    pointer = at;
    if (drag.isOn()) {
        if (!drag.to(at, mods, canvas)) return;
        take(drag.now);
        emit placed(content, false);
        return;
    }
    if (selecting) {
        const int place = placeAt(at);
        if (place >= 0 && place != position) emit caretWanted(grabbed, place);
        return;
    }
    if (const int now = handleAt(at); now != hover) {
        hover = now;
        canvas.update();
    }
}

void TextTool::release()
{
    selecting = false;
    const ItemHandles::Drag was = std::exchange(drag, {});
    if (!was.isOn()) return;
    if (was.moved) emit placed(was.now, true);
    else if (isOver(was.pressed)) {
        const int place = placeAt(was.pressed);     // a click just beside the letters
        emit caretWanted(place, place);
    }
    hover = handleAt(pointer);
    canvas.update();
}

void TextTool::leave()
{
    hover = ShapeEdit::None;
}

void TextTool::doubleClick(QPointF at)
{
    if (!on) return;
    /* Taking hold of a handle twice in a row is no double-click. */
    if (handleAt(at) != ShapeEdit::None) press(at, Qt::NoModifier);
    else if (isOver(at)) emit wordWanted(placeAt(at));
}

/* ---- Drawing ---- */

void TextTool::paint(QPainter *p)
{
    if (!on || !text || carets.isEmpty() || canvas.frame().isEmpty()) return;
    p->save();
    p->setRenderHint(QPainter::Antialiasing, true);

    /* Which text it is: a faint box, as the brushes show a layer's, with its handles once
       there is a letter to size. */
    auto polygon = [](const ItemHandles::Quad &q) {
        return QPolygonF(QList<QPointF>{q[0], q[1], q[2], q[3]});
    };
    if (!text->text.isEmpty()) {
        const ItemHandles::Quad q = box();
        p->setBrush(Qt::NoBrush);
        p->setPen(QPen(QColor(0, 0, 0, 80), 3.0));
        p->drawPolygon(polygon(q));
        p->setPen(QPen(QColor(255, 255, 255, 130), 1.2));
        p->drawPolygon(polygon(q));
        if (hasHandles())
            ItemHandles::paint(p, ItemHandles::ofText(q), drag.isOn() ? drag.handle : hover);
    }

    const int from = std::min(anchor, position), to = std::max(anchor, position);
    if (from < to) {
        QColor blue = G::appleBlue;
        blue.setAlpha(typing ? 110 : 60);
        p->setPen(Qt::NoPen);
        p->setBrush(blue);
        for (const LayerDrawing::Carets::Row &r : carets.rows) {
            /* Pieces side by side are one, or a line would show between them. Where a line
               runs both ways a selection can be in several. */
            std::vector<std::pair<double, double>> parts;
            for (int i = std::max(from, r.first); i < std::min(to, r.last()); ++i)
                parts.push_back(r.cell[size_t(i - r.first)]);
            /* The line's end is selected too: that much more. */
            if (from <= r.last() && to > r.last())
                parts.push_back({r.x.back(), r.x.back() + 0.2});
            std::sort(parts.begin(), parts.end());
            for (size_t i = 0; i < parts.size();) {
                auto run = parts[i++];
                while (i < parts.size() && parts[i].first <= run.second + 1e-3)
                    run.second = std::max(run.second, parts[i++].second);
                p->drawPolygon(polygon(quadOf(
                    QRectF(QPointF(run.first, r.y - carets.up),
                           QPointF(run.second, r.y + carets.down)))));
            }
        }
    }

    /* Where typing goes on, or a new text will start. */
    if ((typing && lit) || (!typing && text->text.isEmpty())) {
        if (const auto *r = carets.rowOf(position)) {
            const double x = carets.xOf(position);
            const QPointF top = viewAt(QPointF(x, r->y - carets.up));
            const QPointF foot = viewAt(QPointF(x, r->y + carets.down));
            p->setPen(QPen(QColor(0, 0, 0, 170), 3.6));
            p->drawLine(top, foot);
            p->setPen(QPen(QColor(255, 255, 255, 245), 1.6));
            p->drawLine(top, foot);
        }
    }
    p->restore();
}
