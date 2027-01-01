#include "Develop/Properties/developproperties.h"
#include "Develop/Layers/layerassets.h"
#include "Develop/Layers/layerpanel.h"
#include "Develop/Layers/layertool.h"
#include "Main/global.h"
#include "Utilities/popup.h"
#include <QGuiApplication>
#include <algorithm>

/*
    CLEAN EDGE: DevelopProperties' part of the brush that sets how much of a cutout's
    edge is cleaned. "Pasted Pixels as Scene Light" under "Layers in Develop" in
    notes/Documentation.md; the cleaning itself is LayerEdge's.

    PICKING IT UP CLEANS THE WHOLE EDGE, in full, unless there is cleaning already. A
    stroke then has an amount of its own for the edge under it. The one just made is
    selected, so that the panel's Edge opacity is of it (edgeStroke, -1 = the whole
    edge). What a stroke is set to is what the next one begins with.
*/

QString DevelopProperties::edgeProblem(const EditScope &l) const
{
    if (!l.pixels.isPicture())
        return tr("Clean edge works on a cutout: a picture that was pasted, opened or copied "
                  "as a layer. Select one in Layers first.");
    const bool wait = !LayerAssets::IsLoaded(currentImagePath, l.pixels.asset);
    if (wait) QGuiApplication::setOverrideCursor(Qt::WaitCursor);
    const auto p = LayerAssets::Pixels(currentImagePath, l.pixels.asset);
    const bool whole = p && p->level(0)->opaque;
    if (wait) QGuiApplication::restoreOverrideCursor();
    return whole ? tr("No part of %1 is transparent, so it has no cut-out edge to clean.")
                       .arg(l.name)
                 : QString();
}

void DevelopProperties::beginEdge()
{
    /* From setLayerTool, with the tool in hand. */
    EditScope *l = activeScope();
    if (!l || l->pixels.cleansEdge()) return;
    l->pixels.edgeClean = 1.0f;
    noteEdit(tr("Clean edge"), "100", "layer/edgeClean");
    syncLayerPanel();
    emit paramsChanged();
}

void DevelopProperties::fillEdgeState(LayerPanel::State &st)
{
    if (layerToolMode != LayerTool::CleanEdge) return;
    const LayerStrokes::List strokes = LayerStrokes::FromJson(activePixels().edgeStrokes);
    /* Undo, or a step in History, may have taken it. */
    if (!layerStrokeOpen && edgeStroke >= int(strokes.size())) edgeStroke = -1;
    st.edgeStrokes = int(strokes.size());
    st.edgeStroke = std::min(edgeStroke, st.edgeStrokes - 1);
    st.edgeOpacity = qRound(st.edgeStroke < 0 ? activePixels().edgeClean * 100.0
                                              : strokes[size_t(st.edgeStroke)].flow);
}

void DevelopProperties::onEdgeStroked(const QJsonObject &stroke, bool done)
{
    EditScope *l = activeScope();
    if (!l || !l->pixels.isPicture()) return;
    if (!layerStrokeOpen) {
        layerStrokeOpen = true;
        layerStrokesBefore = LayerStrokes::ArrayOf(l->pixels.edgeStrokes);
        layerStrokeName = tr("Clean edge stroke");
    }
    QJsonArray strokes = layerStrokesBefore;
    strokes.append(stroke);
    l->pixels.edgeStrokes = LayerStrokes::ToJson(strokes);
    if (done) {
        edgeStroke = int(strokes.size()) - 1;
        endLayerStroke();                               // comes to syncLayerPanel
        emit edgeStrokeShown(edgeStroke, false);
    }
    emit paramsChanged();
}

void DevelopProperties::onEdgeStrokeChosen(int i, bool inPanel)
{
    if (layerToolMode != LayerTool::CleanEdge) return;
    edgeStroke = i;
    syncLayerPanel();
    emit edgeStrokeShown(edgeStroke, inPanel);
}

void DevelopProperties::onEdgeOpacity(int percent)
{
    EditScope *l = activeScope();
    if (!l || layerToolMode != LayerTool::CleanEdge || !l->pixels.isPicture()) return;
    percent = qBound(0, percent, 100);
    PixelContent c = l->pixels;
    const bool whole = edgeStroke < 0;
    if (whole) c.edgeClean = percent / 100.0f;
    else {
        QJsonArray strokes = LayerStrokes::ArrayOf(c.edgeStrokes);
        if (edgeStroke >= strokes.size()) return;
        QJsonObject s = strokes.at(edgeStroke).toObject();
        s["flow"] = percent;
        strokes[edgeStroke] = s;
        c.edgeStrokes = LayerStrokes::ToJson(strokes);
        if (layerClean.flow != percent) {               // the next one begins with it
            layerClean.flow = percent;
            saveLayerBrush();
            emit layerBrushChanged(layerClean.size, layerClean.feather, layerClean.flow);
        }
    }
    if (c == l->pixels) return;
    l->pixels = c;
    noteEdit(whole ? tr("Clean edge") : tr("Clean edge, stroke %1").arg(edgeStroke + 1),
             QString::number(percent),
             whole ? QString("layer/edgeClean")
                   : "layer/edgeStroke" + QString::number(edgeStroke));
    emit layerContentChanged(toolContent());
    emit paramsChanged();
}

void DevelopProperties::onEdgeStrokeDelete()
{
    EditScope *l = activeScope();
    if (!l || layerToolMode != LayerTool::CleanEdge) return;
    QJsonArray strokes = LayerStrokes::ArrayOf(l->pixels.edgeStrokes);
    if (edgeStroke < 0 || edgeStroke >= strokes.size()) {
        if (G::popup)
            G::popup->showPopup(tr("No stroke is selected. Click a stroke's dot on the photo "
                                   "first."), 2500);
        return;
    }
    strokes.removeAt(edgeStroke);
    l->pixels.edgeStrokes = LayerStrokes::ToJson(strokes);
    edgeStroke = -1;
    noteEdit(tr("Delete clean edge stroke"));
    syncLayerPanel();
    emit edgeStrokeShown(-1, false);
    emit paramsChanged();
}
