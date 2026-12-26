#include "Develop/Properties/developproperties.h"
#include "Develop/Layers/layerassets.h"
#include "Develop/Layers/layerpanel.h"
#include "Develop/Layers/layerrows.h"
#include "Develop/Layers/layertool.h"
#include "Develop/Layers/strokeitems.h"
#include <QTimer>
#include <algorithm>

/*
    THE STROKES OF A PAINT LAYER, ONE BY ONE: DevelopProperties' part of what StrokeItems
    does. "Text and Shapes" under "Layers in Develop" in notes/Documentation.md.

    Each painted stroke is an annotation, selected, dragged and deleted like a text or a
    shape (developselect.cpp). Here is what only they have: where their strokes are read,
    and the panel's rows for them.

    THE PANEL'S COLOR, SIZE, FEATHER AND FLOW are of the selected strokes, or of all on the
    layer when none is (rowItems), and with the Paint tool in hand of the next one. What is
    changed on strokes that are there is also what the next one starts with, as with texts
    and shapes.
*/

using LayerStrokes::Stroke;

const DevelopProperties::PaintRead *DevelopProperties::readPaint(const PixelContent &c,
                                                                 bool fromFile) const
{
/*
    Asked at every move of a drag and every key, so what was read last is kept. By content,
    so it need never be told of a change.
*/
    if (!c.isPaint()) return nullptr;
    for (const auto &had : paintReads)
        if (had->asset == c.strokeAsset && had->strokes == c.strokes) return had.get();
    PixelContent whole = c;
    if (!c.strokeAsset.isEmpty()) {
        /* MW reads the file with the layers, and then asks for the panel again. */
        if (!fromFile && !LayerAssets::IsLoaded(currentImagePath, c.strokeAsset))
            return nullptr;
        const auto packed = LayerAssets::Strokes(currentImagePath, c.strokeAsset);
        if (!packed) return nullptr;
        QJsonArray all = LayerStrokes::ToArray(*packed);
        for (const QJsonValue &v : LayerStrokes::ArrayOf(c.strokes)) all.append(v);
        whole.strokes = LayerStrokes::ToJson(all);
        whole.strokeAsset.clear();
    }
    auto now = std::make_shared<PaintRead>();
    now->asset = c.strokeAsset;
    now->strokes = c.strokes;
    now->whole = whole.strokes;
    now->list = StrokeItems::read(whole);
    if (!now->list) return nullptr;
    constexpr qsizetype kKept = 8;
    paintReads.prepend(now);
    if (paintReads.size() > kKept) paintReads.resize(kKept);
    return now.get();
}

std::shared_ptr<const LayerStrokes::List>
DevelopProperties::strokesOf(const PixelContent &c, bool fromFile) const
{
    const PaintRead *read = readPaint(c, fromFile);
    return read ? read->list : nullptr;
}

PixelContent DevelopProperties::wholePaint(PixelContent c) const
{
    /* For those who only have the recipe to go by (ItemPicker, LayerItems::spotsOf). */
    if (c.strokeAsset.isEmpty()) return c;
    if (const PaintRead *read = readPaint(c)) {
        c.strokes = read->whole;
        c.strokeAsset.clear();
    }
    return c;
}

int DevelopProperties::itemsOn(const PixelContent &c) const
{
    if (const auto strokes = strokesOf(c)) return StrokeItems::countIn(*strokes);
    const auto items = c.isDrawing() ? LayerDrawing::ReadItems(c.drawing) : nullptr;
    return items ? int(items->size()) : 0;
}

QVector<int> DevelopProperties::thereOn(const PixelContent &c, const QVector<int> &at) const
{
    const auto items = c.isDrawing() ? LayerDrawing::ReadItems(c.drawing) : nullptr;
    const int n = itemsOn(c);
    QVector<int> r;
    for (int i : at)
        if (i >= 0 && i < n && (!items || items->at(size_t(i)).drawing)) r << i;
    return r;
}

void DevelopProperties::packIfLong()
{
    /* A slider or an arrow key held down changes them many times a second, and each packing
       writes all of them to the file. */
    if (activePixels().strokes.size() <= LayerStrokes::kLongJson) return;
    if (!packTimer) {
        packTimer = new QTimer(this);
        packTimer->setSingleShot(true);
        packTimer->setInterval(1500);
        connect(packTimer, &QTimer::timeout, this, [this] {
            if (activePixels().strokes.size() > LayerStrokes::kLongJson)
                emit layerStrokesLong();
        });
    }
    packTimer->start();
}

/* ---- What was done to one, for History ---- */

QString DevelopProperties::strokeChangeName(const PixelContent &was, const PixelContent &is,
                                            int i, QString &value) const
{
    const auto a = strokesOf(was), b = strokesOf(is);
    if (!a || !b || a->size() != b->size()) return QString();
    const std::vector<size_t> places = StrokeItems::placesIn(*a);
    if (i < 0 || i >= int(places.size())) return QString();
    const Stroke &from = (*a)[places[size_t(i)]], &to = (*b)[places[size_t(i)]];
    if (from == to) return QString();
    if (std::abs(LayerTransform::wrapped(to.turn - from.turn)) > 0.005) {
        value = QString::number(LayerTransform::wrapped(is.rotation + to.turn), 'f', 1) +
                QChar(0x00B0);
        return tr("Rotate stroke");
    }
    if (from.size > 0.0 && std::abs(to.size / from.size - 1.0) > 1e-4) {
        value = tr("%1 %").arg(qRound(100.0 * to.size / from.size));
        return tr("Scale stroke");
    }
    return tr("Move stroke");
}

/* ---- The rows ---- */

/* The photo's long edges in the layer's: a stroke's size is of the layer, the panel's of the
   photo. */
double DevelopProperties::paintScale(const PixelContent &c) const
{
    const QSizeF frame = layerFrame ? layerFrame() : QSizeF();
    return frame.isEmpty() ? 0.0 : LayerTransform::unitOf(c, frame) /
                                       std::max(frame.width(), frame.height());
}

void DevelopProperties::fillStrokeState(LayerPanel::State &st) const
{
    const PixelContent c = activePixels();
    const auto strokes = strokesOf(c);
    const double scale = paintScale(c);
    if (!strokes || !(scale > 0.0)) return;
    st.count = StrokeItems::countIn(*strokes);
    st.selected = int(selectedItems().size());
    /* The eraser has a size of its own, and the Paint tool the next stroke's. */
    if (layerToolMode != LayerTool::Off && layerToolMode != LayerTool::Move) return;
    const QVector<int> of = rowItems();
    LayerRows::Values rows;
    int i = 0;
    for (size_t k : StrokeItems::placesIn(*strokes)) {
        if (!of.contains(i++)) continue;
        const Stroke &s = (*strokes)[k];
        rows.add(StrokeItems::Color, QColor(s.color));
        rows.add(StrokeItems::Size, s.size * scale);
        rows.add(StrokeItems::Feather, s.feather);
        rows.add(StrokeItems::Flow, s.flow);
    }
    st.ofStrokes = !rows.of.isEmpty();
    st.strokes.color = rows.value(StrokeItems::Color, paintColor);
    st.strokes.size = rows.value(StrokeItems::Size, layerPaint.size);
    st.strokes.feather = rows.value(StrokeItems::Feather, layerPaint.feather);
    st.strokes.flow = rows.value(StrokeItems::Flow, layerPaint.flow);
    st.strokes.mixed = rows.mixed;
}

void DevelopProperties::savePaintBrush()
{
    setting->setValue("Develop/Paint/size", layerPaint.size);
    setting->setValue("Develop/Paint/feather", layerPaint.feather);
    setting->setValue("Develop/Paint/flow", layerPaint.flow);
}

void DevelopProperties::onStrokeStyle(int field, const QVariant &value)
{
/*
    A row was changed: a StrokeItems::Field. No value = the color dialog was canceled over
    strokes of several colors, and each gets its own back.
*/
    if (G::isLogger) G::log("DevelopProperties::onStrokeStyle", QString::number(field));
    EditScope *l = activeScope();
    const PixelContent before = activePixels();
    const auto strokes = strokesOf(before);
    const QVector<int> of = rowItems();
    const double scale = paintScale(before);
    if (currentImagePath.isEmpty() || !l || !strokes || of.isEmpty() || !(scale > 0.0))
        return;
    const QString key = "layer/stroke" + QString::number(field) + rowsKey();
    QString name = tr("Paint color"), text;
    PixelContent now = before;
    if (!value.isValid()) {
        const auto had = strokesBefore.list;
        const bool same = had && strokesBefore.path == currentImagePath &&
                          strokesBefore.layer == activeLayerName() &&
                          StrokeItems::countIn(*had) == StrokeItems::countIn(*strokes);
        strokesBefore = {};
        if (!same) return;
        const std::vector<size_t> places = StrokeItems::placesIn(*had);
        now = StrokeItems::restyled(before, *strokes, of, [&](Stroke &s, int i) {
            s.color = (*had)[places[size_t(i)]].color;
        });
        text = tr("As they were");
    }
    else {
        const double v = value.toDouble();
        QSet<QRgb> colors;
        int i = 0;
        for (size_t k : StrokeItems::placesIn(*strokes))
            if (of.contains(i++)) colors << (*strokes)[k].color;
        /* Several colors are about to become one, while the dialog is still open. */
        if (field == StrokeItems::Color && colors.size() > 1)
            strokesBefore = {currentImagePath, activeLayerName(), strokes};
        now = StrokeItems::restyled(before, *strokes, of, [&](Stroke &s, int) {
            switch (field) {
            case StrokeItems::Color:   s.color = value.value<QColor>().rgb(); break;
            case StrokeItems::Size:    s.size = v / scale; break;
            case StrokeItems::Feather: s.feather = v; break;
            case StrokeItems::Flow:    s.flow = v; break;
            }
        });
        /* The next stroke starts with it. */
        switch (field) {
        case StrokeItems::Color:
            setPaintColor(value.value<QColor>());
            text = value.value<QColor>().name();
            break;
        case StrokeItems::Size:
            layerPaint.size = v;
            name = tr("Paint size");
            text = QString::number(v, 'f', 1);
            break;
        case StrokeItems::Feather:
            layerPaint.feather = v;
            name = tr("Paint feather");
            text = QString::number(qRound(v));
            break;
        case StrokeItems::Flow:
            layerPaint.flow = v;
            name = tr("Paint flow");
            text = QString::number(qRound(v));
            break;
        }
        if (field != StrokeItems::Color) savePaintBrush();
    }
    if (now == before) { syncLayerPanel(); return; }
    l = activeScope();
    l->pixels = now;
    noteEdit(name, text, key);
    syncLayerPanel();
    showPaintThumbs();
    emit paramsChanged();
    packIfLong();
}
