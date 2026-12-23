#include "Develop/Properties/developproperties.h"
#include "Main/mainwindow.h"
#include "Develop/Properties/scopeheader.h"
#include "Develop/History/develophistory.h"
#include "Develop/History/historystore.h"
#include "Develop/Layers/layerpanel.h"
#include "Develop/Layers/layertool.h"
#include "Develop/Layers/layerassets.h"
#include "Develop/workingimagecache.h"
#include "Utilities/versionkey.h"
#include "Metadata/versions.h"
#include "Utilities/fileops.h"
#include "Utilities/popup.h"

/*
    PIXEL LAYERS IN THE DEVELOP PANEL: DevelopProperties' part of "Layers in Develop"
    (notes/Documentation.md). The recipe is here, as for every scope; the canvas tool
    (LayerTool) and the panel (LayerPanel) only report gestures, and MW (mwlayers.cpp) does
    what needs a file, a render or a thread: pasting, matching, baking, cleaning up.

    ONE GESTURE, ONE HISTORY STEP. A drag writes the recipe and re-renders on every move,
    and is recorded when the button comes up. So an undo takes back a whole move or a whole
    eraser stroke, and the sidecar is not written mid-drag.
*/

namespace {

/* Is b's mask still the one a is a copy of? */
bool sameSubmasks(const EditScope &a, const EditScope &b)
{
    if (a.components.size() != b.components.size() || a.inverted != b.inverted) return false;
    for (int i = 0; i < a.components.size(); ++i) {
        const MaskComponent &x = a.components.at(i), &y = b.components.at(i);
        if (x.tool != y.tool || x.op != y.op || x.enabled != y.enabled ||
            x.inverted != y.inverted || x.feather != y.feather || x.edge != y.edge ||
            x.paramsJson != y.paramsJson)
            return false;
    }
    return true;
}

} // namespace

QString DevelopProperties::activeLayerName() const
{
    return currentScopeNames().value(activeScopeIndex);
}

bool DevelopProperties::activeIsPixelLayer() const
{
    const auto it = stackCache.constFind(currentImagePath);
    if (currentImagePath.isEmpty() || it == stackCache.constEnd()) return false;
    return activeScopeIndex > 0 && activeScopeIndex < it->scopes.size() &&
           it->scopes.at(activeScopeIndex).isPixelLayer();
}

PixelContent DevelopProperties::activePixels() const
{
    return activeIsPixelLayer()
        ? stackCache.value(currentImagePath).scopes.at(activeScopeIndex).pixels
        : PixelContent();
}

QVector<PixelContent> DevelopProperties::pixelLayers() const
{
    QVector<PixelContent> r;
    const EditStack s = stackCache.value(currentImagePath);
    for (const EditScope &l : s.scopes) if (l.isPixelLayer()) r << l.pixels;
    return r;
}

QString DevelopProperties::pixelLayerOnlyNote() const
{
    if (!activeIsPixelLayer() || otherSelectedPaths().isEmpty()) return QString();
    return tr(" It went to the selected pixel layer only, not to the other selected "
              "images.");
}

bool DevelopProperties::layerSceneColor(const WorkingImage &work, double nx, double ny,
                                        float v[3]) const
{
/*
    For the white balance dropper: 5 x 5 photo pixels of the layer, as the renderer takes
    them into the stack (WorkingImageCache::LayerTone), weighed by how much of the layer is
    there. nx, ny are in the photo as shown, which is the frame a layer is placed in.
*/
    const QSizeF frame = layerFrame ? layerFrame() : QSizeF();
    if (!activeIsPixelLayer() || frame.isEmpty()) return false;
    const PixelContent c = activePixels();
    const auto pixels = LayerAssets::Pixels(currentImagePath, c.asset);
    if (!pixels) return false;
    const auto packed = LayerAssets::Strokes(currentImagePath, c.strokeAsset);
    const int w = qRound(frame.width()), h = qRound(frame.height());
    const PixelLayer::Raster r = PixelLayer::draw(
        *pixels, c, packed.get(), w, h, 0,
        QRect(int(nx * w) - 2, int(ny * h) - 2, 5, 5).intersected(QRect(0, 0, w, h)));

    const EditStack s = stackCache.value(currentImagePath);
    const OutputTransform::Inverse tone = WorkingImageCache::LayerTone(
        work, s.scopes.isEmpty() ? EditParams() : effectiveScopeParams(s.scopes.at(0)));
    double sum[3] = {0, 0, 0}, cover = 0;
    for (size_t i = 0; i + 3 < r.px.size(); i += 4) {
        const float a = r.px[i + 3] / 65535.0f;
        if (a < 0.1f) continue;
        float p[3];
        for (int k = 0; k < 3; ++k)
            p[k] = PixelLayer::decode(qMin(1.0f, r.px[i + size_t(k)] / 65535.0f / a));
        tone.ToScene(p);
        for (int k = 0; k < 3; ++k) sum[k] += double(p[k]) * a;
        cover += a;
    }
    if (cover < 0.5) return false;
    for (int k = 0; k < 3; ++k) v[k] = float(sum[k] / cover);
    return true;
}

/* ---- The panel ---- */

void DevelopProperties::bindLayerPanel(LayerPanel *panel)
{
    if (G::isLogger) G::log("DevelopProperties::bindLayerPanel");
    layerPanel = panel;
    if (!layerPanel) return;
    layerEraser.size = setting->value("Develop/Eraser/size", 5.0).toDouble();
    layerEraser.feather = setting->value("Develop/Eraser/feather", 40.0).toDouble();
    layerEraser.flow = setting->value("Develop/Eraser/flow", 100.0).toDouble();
    layerPanel->setBrush(layerEraser.size, layerEraser.feather, layerEraser.flow);

    connect(layerPanel, &LayerPanel::sourceEdited, this, [this](const QString &source) {
        EditScope *l = activeScope();
        if (!l || !l->isPixelLayer() || l->pixels.source == source) return;
        l->pixels.source = source;
        noteEdit(tr("Layer source"), source);
        refreshScopeList();                 // the list shows it
    });
    connect(layerPanel, &LayerPanel::fieldEdited, this, &DevelopProperties::onLayerField);
    connect(layerPanel, &LayerPanel::opacityEdited, this, [this](int percent) {
        EditScope *l = activeScope();
        if (!l || !l->isPixelLayer()) return;
        l->opacity = qBound(0, percent, 100) / 100.0f;
        noteEdit(tr("Opacity"), QString::number(percent), "layer/opacity");
        emit paramsChanged();
    });
    connect(layerPanel, &LayerPanel::toolRequested, this, &DevelopProperties::setLayerTool);
    connect(layerPanel, &LayerPanel::brushEdited, this,
            [this](double size, double feather, double flow) {
        layerEraser = {size, feather, flow};
        saveLayerEraser();
        emit layerBrushChanged(size, feather, flow);
    });
    connect(layerPanel, &LayerPanel::helpRequested, this, &DevelopProperties::layersHelp);
}

void DevelopProperties::setLayerBrush(double size, double feather)
{
    layerEraser.size = size;                // the wheel or [ ] on the photo
    layerEraser.feather = feather;
    saveLayerEraser();
    if (layerPanel) layerPanel->setBrush(size, feather, layerEraser.flow);
}

void DevelopProperties::sendLayerBrush()
{
    emit layerBrushChanged(layerEraser.size, layerEraser.feather, layerEraser.flow);
}

void DevelopProperties::saveLayerEraser()
{
    setting->setValue("Develop/Eraser/size", layerEraser.size);
    setting->setValue("Develop/Eraser/feather", layerEraser.feather);
    setting->setValue("Develop/Eraser/flow", layerEraser.flow);
}

void DevelopProperties::syncLayerPanel()
{
/*
    Show the active layer's settings, and keep the canvas tool on the layer it was picked
    up for. Called at the end of every buildTree and after every change to the layer.
*/
    const bool pixels = activeIsPixelLayer();
    const EditScope *l = pixels ? activeScope() : nullptr;
    if (layerToolMode != LayerTool::Off) {
        if (!l || !l->enabled || layerToolPath != currentImagePath)
            setLayerTool(LayerTool::Off);                   // comes back here
        else emit layerContentChanged(l->pixels);
    }
    syncLayerNotice();
    if (!layerPanel) return;
    if (!l) { layerPanel->hide(); return; }

    LayerPanel::State st;
    st.source = l->pixels.source;
    const QSizeF frame = layerFrame ? layerFrame() : QSizeF();
    if (!frame.isEmpty()) {
        const QRectF b = LayerTransform::bounds(l->pixels, frame);
        st.x = b.x();
        st.y = b.y();
        st.scale = LayerTransform::scaleOf(l->pixels, frame) * 100.0;
    }
    st.rotation = l->pixels.rotation;
    st.opacity = qRound(l->opacity * 100.0f);
    st.shown = l->enabled;
    st.tool = layerToolMode;
    st.problem = layerProblems.value(l->pixels.asset);
    if (l->pixels.isBaked()) {
        const EditStack s = stackCache.value(currentImagePath);
        if (st.problem.isEmpty() &&
            !LayerAssets::IsUsable(currentImagePath, l->pixels.asset))
            st.problem = tr("Its picture is no longer stored, so the layers under it are "
                            "shown.");
        else if (st.problem.isEmpty())
            st.baked = bakeKey(currentImagePath, s, activeScopeIndex) == l->pixels.bakedFrom
                           ? tr("A picture of everything under it, up to date.")
                           : tr("A picture of everything under it, out of date.");
    }
    layerPanel->setCaptionWidth(maskPanelCaptionWidth());
    layerPanel->setState(st);
    layerPanel->show();
}

/* ---- The tools ---- */

void DevelopProperties::setLayerTool(int mode)
{
    if (G::isLogger) G::log("DevelopProperties::setLayerTool", QString::number(mode));
    if (mode != LayerTool::Off) {
        const EditScope *l = activeIsPixelLayer() ? activeScope() : nullptr;
        QString why;
        if (!l)
            why = tr("This works on a pixel layer. Select one in Layers, or paste a picture "
                     "with %1 to make one.")
                      .arg(QKeySequence(QKeySequence::Paste).toString(
                          QKeySequence::NativeText));
        else if (!l->enabled)
            why = tr("%1 is hidden. Click its eye in Layers to show it first.").arg(l->name);
        else if (layerProblems.contains(l->pixels.asset))
            why = layerProblems.value(l->pixels.asset);
        else if (!layerFrame || layerFrame().isEmpty())
            why = tr("The photo is still being prepared for Develop. Try again in a moment.");
        if (!why.isEmpty()) {
            if (G::popup) G::popup->showPopup(why, 3500);
            if (layerPanel && l) syncLayerPanel();      // un-press the button
            return;
        }
        /* One tool has the canvas at a time. (MW closes an open Transform.) */
        if (spotMode) onSpotToolToggled(false);
        cancelWbDropper();
        cancelPointColorPick();
        endHistoryPreview();
    }
    if (mode == layerToolMode) return;
    /* A drag the tool is taken away from (another image, another tool) is kept, and
       recorded, or the sidecar would have it only if something else was changed too. */
    if (layerMoveOpen && activeIsPixelLayer()) onLayerPlaced(activePixels(), true);
    layerToolMode = mode;
    layerToolPath = mode == LayerTool::Off ? QString() : currentImagePath;
    layerStrokeOpen = false;
    syncLayerPanel();
    emit layerToolChanged(mode, activePixels());
}

static QString layerChangeName(const PixelContent &was, const PixelContent &is,
                               const QSizeF &frame, QString &value)
{
    /* A corner drag moves the center too, so scale and rotation are asked first. */
    if (was.rotation != is.rotation) {
        value = QString::number(is.rotation, 'f', 1) + QChar(0x00B0);
        return QObject::tr("Rotate layer");
    }
    if (std::abs(was.size - is.size) > 1e-9) {
        if (!frame.isEmpty())
            value = QString::number(LayerTransform::scaleOf(is, frame) * 100.0, 'f', 1)
                    + " %";
        return QObject::tr("Scale layer");
    }
    return QObject::tr("Move layer");
}

void DevelopProperties::onLayerPlaced(const PixelContent &content, bool done)
{
    EditScope *l = activeScope();
    if (!l || !l->isPixelLayer()) return;
    if (!layerMoveOpen) {
        layerMoveOpen = true;
        layerMoveFrom = l->pixels;
    }
    /* The placement only: anything else in the content belongs to the recipe. */
    l->pixels.cx = content.cx;
    l->pixels.cy = content.cy;
    l->pixels.size = content.size;
    l->pixels.rotation = content.rotation;
    if (done) {
        layerMoveOpen = false;
        QString value;
        const QString name = layerChangeName(layerMoveFrom, l->pixels,
                                             layerFrame ? layerFrame() : QSizeF(), value);
        noteEdit(name, value);
    }
    syncLayerPanel();
    emit paramsChanged();
}

void DevelopProperties::onLayerField(int field, double value)
{
    EditScope *l = activeScope();
    const QSizeF frame = layerFrame ? layerFrame() : QSizeF();
    if (!l || !l->isPixelLayer() || frame.isEmpty()) return;
    const PixelContent was = l->pixels;
    PixelContent c = was;
    const QRectF b = LayerTransform::bounds(c, frame);
    switch (field) {
    case LayerPanel::X:
        c = LayerTransform::moved(c, QPointF(value - b.x(), 0), false, frame);
        break;
    case LayerPanel::Y:
        c = LayerTransform::moved(c, QPointF(0, value - b.y()), false, frame);
        break;
    case LayerPanel::Scale:
        c = LayerTransform::scaledTo(c, value / 100.0, frame);
        break;
    case LayerPanel::Rotation:
        c.rotation = value;
        c = LayerTransform::settled(c, frame);
        break;
    default: return;
    }
    if (c == was) return;
    l->pixels = c;
    QString text;
    const QString name = layerChangeName(was, c, frame, text);
    noteEdit(name, text, "layer/field" + QString::number(field));
    syncLayerPanel();
    emit paramsChanged();
}

void DevelopProperties::onLayerStroked(const QJsonObject &stroke, bool done)
{
    EditScope *l = activeScope();
    if (!l || !l->isPixelLayer()) return;
    if (!layerStrokeOpen) {
        layerStrokeOpen = true;
        layerStrokesBefore = LayerStrokes::ArrayOf(l->pixels.strokes);
    }
    QJsonArray strokes = layerStrokesBefore;
    strokes.append(stroke);
    l->pixels.strokes = LayerStrokes::ToJson(strokes);
    if (done) {
        layerStrokeOpen = false;
        noteEdit(stroke.value("do").toString() == QLatin1String("restore") ? tr("Restore")
                                                                          : tr("Erase"));
        syncLayerPanel();
    }
    emit paramsChanged();
    if (done && l->pixels.strokes.size() > LayerStrokes::kLongJson)
        emit layerStrokesLong();
}

void DevelopProperties::onLayerToolFinished(bool revert, const PixelContent &start)
{
    EditScope *l = activeScope();
    if (revert && l && l->isPixelLayer()) {
        /* Esc: back to where the tool picked the layer up, as a step of its own, so what
           was cancelled can still be had back with Undo. */
        layerMoveOpen = false;
        l->pixels.cx = start.cx;
        l->pixels.cy = start.cy;
        l->pixels.size = start.size;
        l->pixels.rotation = start.rotation;
        noteEdit(tr("Undo layer placement"));
        emit paramsChanged();
    }
    setLayerTool(LayerTool::Off);
}

void DevelopProperties::resetPixelLayer()
{
    /* The layer as it was pasted but for where it was put: full size, upright, opaque,
       nothing erased. Its adjustments are resetActiveScope's. */
    EditScope *l = activeScope();
    if (!l || !l->isPixelLayer()) return;
    layerMoveOpen = layerStrokeOpen = false;
    const QSizeF frame = layerFrame ? layerFrame() : QSizeF();
    l->pixels.rotation = 0;
    if (!frame.isEmpty()) l->pixels = LayerTransform::scaledTo(l->pixels, 1.0, frame);
    l->pixels.strokes.clear();
    l->pixels.strokeAsset.clear();
    l->opacity = 1.0f;
    noteEdit("Reset size, rotation, opacity and eraser");
    syncLayerPanel();
    emit paramsChanged();
}

/* ---- What MW does for the layers ---- */

bool DevelopProperties::pixelCopyJob(PixelCopyJob &out, QString *why)
{
/*
    THE PICTURE UNDER THE COPY is the recipe cut off above the active mask, so what the
    layers over it do is done to the copy once, as it is to the photo, and not twice. No
    crop, because a layer is placed on the uncropped photo; no kaleidoscope, because it
    folds the finished frame with the copy in it.

    The mask counts whether or not it is shown or adjusts anything, but a submask whose
    eye is off does not, as in the render. A submask not folded in yet is taken as
    flushMaskAutoCommit would leave it: with the op it is being shown with, or not at all
    when nothing has been drawn.
*/
    auto no = [why](const QString &reason) {
        if (why) *why = reason;
        return false;
    };
    out = PixelCopyJob();
    EditStack s;
    if (!currentImagePath.isEmpty()) s = stackFor(currentImagePath);
    const int at = activeScopeIndex;
    if (at <= 0 || at >= s.scopes.size())
        return no(tr("There is no mask to copy from. Draw one with the Lasso (L) or the "
                     "Marquee (Shift+L), or choose one under Layers."));
    if (s.scopes.at(at).isPixelLayer())
        return no(tr("Pixels are copied from the photo where a mask covers it. Choose a "
                     "mask, or draw one with the Lasso (L)."));
    EditScope &l = s.scopes[at];
    if (pendingIdx >= 0 && pendingIdx < l.components.size()) {
        if (pendingMaskCoversNothing(l.components.at(pendingIdx)))
            l.components.removeAt(pendingIdx);
        else if (pendingIdx > 0) l.components[pendingIdx].op = pendingOp;
    }
    out.from = l;
    out.mask = stackScope(l);
    bool covers = false;
    for (const MaskComponent &m : std::as_const(out.mask.components))
        if (l.inverted || m.inverted || !pendingMaskCoversNothing(m)) covers = true;
    if (!covers)
        return no(tr("\"%1\" covers nothing yet, so there is nothing to copy.").arg(l.name));

    out.job = jobUnder(currentImagePath, s, at + 1);
    return true;
}

bool DevelopProperties::addPixelLayer(const QString &fPath, const PixelContent &content,
                                      const QString &name, const QString &action,
                                      const EditScope *copiedFrom, bool *instead)
{
/*
    A new pixel layer on the CURRENT image's stack, made the active one. A paste goes on
    top, like every new scope (see duplicateActiveScope).

    A COPY goes directly over the mask it was copied from: it holds the picture as it was
    at that point, and what is above has still to be done to it. A mask that adjusts
    nothing was drawn only to say what to copy, so the layer takes its place, in the same
    History step: one Undo brings it back. Not when it was changed while the copy was
    being made, which would throw that work away.
*/
    if (G::isLogger) G::log("DevelopProperties::addPixelLayer", fPath);
    if (currentImagePath.isEmpty() || fPath != currentImagePath) return false;
    flushMaskAutoCommit();
    flushPropagation();
    EditStack &s = stackCache[currentImagePath];
    if (s.scopes.isEmpty()) s.scopes.append(EditScope());
    s.scopes[0].name = "Global";
    EditScope l;
    l.kind = int(LayerKind::Pixel);
    l.name = uniqueScopeName(isReservedScopeName(name) ? tr("Layer") : name);
    l.pixels = content;
    int at = int(s.scopes.size());
    bool replaces = false;
    for (int i = 1; copiedFrom && i < s.scopes.size(); ++i) {
        const EditScope &mask = s.scopes.at(i);
        if (mask.name != copiedFrom->name || mask.isPixelLayer()) continue;
        at = i + 1;
        replaces = mask.params.isIdentity() && sameSubmasks(mask, *copiedFrom);
        break;
    }
    /* The state diffLinkedScopes compares with gets the same change, as in moveScope: it
       matches by position. It also keeps a mask that is linked to other selected images
       on those, where nothing was copied. */
    const bool mirrored = propagateScopesBase.size() == s.scopes.size();
    if (replaces) {
        s.scopes[--at] = l;
        if (mirrored) propagateScopesBase[at] = l;
    }
    else {
        s.scopes.insert(at, l);
        if (mirrored) propagateScopesBase.insert(at, l);
    }
    if (instead) *instead = replaces;
    activeScopeIndex = at;
    selectedMaskIndex = -1;
    maskLatched = false;                    // a pixel layer has no mask to show
    noteScopeEdit(l.name, action);
    refreshScopeList();
    buildTree();
    noteNonMaskInteraction();
    emit paramsChanged();
    return true;
}

bool DevelopProperties::strokesPacked(const QString &fPath, const PixelContent &was,
                                      const QString &strokeAsset)
{
/*
    The strokes of `was` are now in strokeAsset: take them out of the recipe, here and in
    every History step that begins with them. Strokes made since stay, after those. False
    when the layer is no longer what was packed (undone, deleted, another image).

    NOT A STEP OF ITS OWN: the picture is the same, so there is nothing to undo. For the
    same reason a baked layer over it that was up to date still is, and gets the new key.
*/
    if (G::isLogger) G::log("DevelopProperties::strokesPacked", fPath);
    if (fPath != currentImagePath || strokeAsset.isEmpty()) return false;
    auto take = [&was, &strokeAsset](PixelContent &c) {
        if (c.asset != was.asset || c.strokeAsset != was.strokeAsset) return false;
        if (!LayerStrokes::Without(c.strokes, was.strokes, &c.strokes)) return false;
        c.strokeAsset = strokeAsset;
        return true;
    };
    auto repack = [this, &fPath, &take](EditStack &s) {
        EditStack t = s;
        bool any = false;
        for (EditScope &l : t.scopes)
            if (l.isPixelLayer() && take(l.pixels)) any = true;
        if (!any) return false;
        for (int i = 1; i < t.scopes.size(); ++i)
            if (t.scopes.at(i).pixels.isBaked() &&
                s.scopes.at(i).pixels.bakedFrom == bakeKey(fPath, s, i))
                t.scopes[i].pixels.bakedFrom = bakeKey(fPath, t, i);
        s = t;
        return true;
    };
    EditStack &s = stackCache[currentImagePath];
    if (!repack(s)) return false;
    /* As in addPixelLayer: what diffLinkedScopes compares with gets the same change. */
    if (propagateScopesBase.size() == s.scopes.size())
        for (int i = 1; i < s.scopes.size(); ++i)
            if (s.scopes.at(i).isPixelLayer())
                propagateScopesBase[i].pixels = s.scopes.at(i).pixels;
    if (history) history->transformAll(currentImagePath, [&](EditStack &h) { repack(h); });
    dirty.insert(currentImagePath);
    if (G::isDevelopDebounceWrite && debounceWriteTimer)
        debounceWriteTimer->start(kDebounceWriteMs);
    syncLayerPanel();
    emit paramsChanged();       // the same picture, drawn now and not at the next stroke
    return true;
}

void DevelopProperties::setLayerProblem(const QString &asset, const QString &problem)
{
    if (asset.isEmpty() || layerProblems.value(asset) == problem) return;
    if (problem.isEmpty()) layerProblems.remove(asset);
    else layerProblems.insert(asset, problem);
    if (activePixels().asset == asset) syncLayerPanel();
}

void DevelopProperties::setLayerThumb(const QString &asset, const QImage &thumb)
{
    if (asset.isEmpty() || thumb.isNull() || layerThumbs.value(asset) == thumb) return;
    layerThumbs.insert(asset, thumb);
    const EditStack s = stackCache.value(currentImagePath);
    for (int i = 1; i < s.scopes.size(); ++i)
        if (scopeHeader && s.scopes.at(i).pixels.asset == asset)
            scopeHeader->setThumb(i, thumb);
}

void DevelopProperties::setMaskThumbs(const QString &fPath,
                                      const QHash<QString, QImage> &thumbs)
{
    if (fPath != currentImagePath) return;
    const QStringList names = currentScopeNames();
    for (auto it = thumbs.constBegin(); it != thumbs.constEnd(); ++it) {
        const int i = int(names.indexOf(it.key()));
        if (i < 1) continue;                            // renamed or deleted since
        if (maskThumbs.value(it.key()) == it.value()) continue;
        maskThumbs.insert(it.key(), it.value());
        if (scopeHeader) scopeHeader->setThumb(i, it.value());
    }
}

QImage DevelopProperties::layerThumb(const EditStack &s, int index) const
{
    if (index == 0) {
        /* The photo as the thumbnails show it. */
        if (!mw || !mw->dm) return QImage();
        const int row = mw->dm->rowForKey(-1, currentImagePath);
        if (row < 0) return QImage();
        const QVariant icon = mw->dm->index(row, 0).data(Qt::DecorationRole);
        return icon.value<QIcon>().pixmap(96, 96).toImage();
    }
    if (index >= s.scopes.size()) return QImage();
    const EditScope &l = s.scopes.at(index);
    return l.isPixelLayer() ? layerThumbs.value(l.pixels.asset) : maskThumbs.value(l.name);
}

QSet<QString> DevelopProperties::layerAssetsInUse(const QString &source, bool *complete) const
{
/*
    Every layer asset anything can still ask for: the recipe and each version's, as held
    here AND as saved, and every History step's, in memory and in the index. What is not in
    the answer is deleted (LayerAssets::Prune), and those pixels exist nowhere else, so
    *complete goes false on the slightest doubt -- a sidecar that does not open, a recipe
    that was repaired or comes from a newer Winnow -- and then nothing may be.

    A HISTORY STEP DOES NOT KEEP A BAKED PICTURE: five bakes of a 50 MP photo would be
    750 MB beside it, and one can be made again. Going back to such a step shows the
    layers it was made from (buildStackJob), and the panel offers to bake them.
*/
    QSet<QString> ids;
    bool sure = true;
    auto recipe = [&](const QString &blob) {
        if (blob.isEmpty()) return;
        EditStack::Status st = EditStack::Status::Absent;
        QStringList issues;
        const EditStack s = EditStack::fromBase64(blob, &st, &issues);
        if (st != EditStack::Status::Ok || !issues.isEmpty()) sure = false;
        ids.unite(s.assetIds());
    };
    const QString sidecar = FileOps::existingSidecar(source);
    if (!sidecar.isEmpty()) {
        QFile f(sidecar);
        if (!f.open(QIODevice::ReadOnly)) sure = false;
    }
    QStringList keys{source};
    recipe(Metadata::readDevelopSidecar(source));
    VersionSet::Status vs = VersionSet::Status::Absent;
    const VersionSet set = Versions::read(source, VersionSet::Detail::Recipe, &vs);
    if (vs != VersionSet::Status::Ok && vs != VersionSet::Status::Absent) sure = false;
    for (const ImageVersion &v : set.versions) {
        recipe(v.develop);
        keys << VersionKey::make(source, v.id);
    }
    /* A version made this session and not saved yet has no record above. */
    for (auto it = stackCache.constBegin(); it != stackCache.constEnd(); ++it)
        if (VersionKey::sourceOf(it.key()) == source) {
            ids.unite(it->assetIds());
            if (!keys.contains(it.key())) keys << it.key();
        }
    if (previewActive) ids.unite(previewStack.assetIds());
    for (const QString &key : std::as_const(keys)) {
        QVector<HistoryEntry> steps;
        if (history) steps = history->entries(key);
        QVector<HistoryEntry> saved;
        int pos = -1;
        QString stamp;
        bool unreadable = false;
        if (HistoryStore::load(key, saved, pos, stamp, &unreadable)) steps += saved;
        else if (unreadable) sure = false;
        for (const HistoryEntry &e : std::as_const(steps))
            ids.unite(e.stack.assetIds(/*baked*/false));
    }
    if (complete) *complete = sure;
    return ids;
}

/* ---- Layers do not travel to other photos (yet) ---- */

EditStack DevelopProperties::withOwnPixelLayers(EditStack s, const EditStack &own)
{
    /* "Last settings + masks" replaces the whole recipe with another image's. Pixel
       layers were placed on ONE photo and their pixels are stored beside it, so that
       image's stay behind and this one's stay, on top. Not a baked one: it is a picture
       of the recipe being replaced, and would hide the new one. */
    s.scopes.removeIf([](const EditScope &l) { return l.isPixelLayer(); });
    for (const EditScope &l : own.scopes)
        if (l.isPixelLayer() && !l.pixels.isBaked()) s.scopes.append(l);
    return s;
}
