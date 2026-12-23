#include "Develop/Properties/developproperties.h"
#include "Develop/Properties/scopeheader.h"
#include "Develop/Layers/layerassets.h"
#include "Develop/Layers/layernotice.h"
#include "Develop/Layers/pixellayer.h"
#include "Develop/editrotate.h"
#include <QCryptographicHash>
#include <QJsonDocument>
#include <QJsonObject>

/*
    BAKED LAYERS: the photo and the layers up to one of them, as one full-frame picture in
    a pixel layer above them ("Baking the layers below" in notes/Documentation.md). The
    recipe's side of it; MW::bakeLayers renders and stores the picture.

    NOTHING IS LOST BY BAKING. The layers it was made from stay under it, live, and are
    what is shown when it is hidden or deleted. It is not made again by itself, however
    much changes under it: it says that it is out of date (syncLayerNotice), and the user
    decides.

    FASTER ONLY BECAUSE THE RENDER STARTS THERE (StackRenderJob::onFloor). Drawn like any
    other layer it would only add to the work.
*/

/* ---- The render's side ---- */

DevelopProperties::StackRenderJob DevelopProperties::StackRenderJob::onFloor() const
{
/*
    The topmost baked layer that covers the frame. One that was moved, erased, faded or
    masked lets what is under it show, so all of it is rendered and that layer drawn on
    top.

    Nor when something under it still counts: "Show masked areas only" asks where the
    masks are, and a kaleidoscope on one folds the finished, cropped frame, which no baked
    picture has in it. Lens Blur's "Show depth" draws the photo's depth, not the picture.
*/
    if (hasFloor() || maskedOnly || lensVisualize) return *this;
    int at = int(scopes.size()) - 1;
    for (; at >= 0; --at) {
        const Scope &l = scopes.at(at);
        if (l.isPixels && l.components.isEmpty() && l.opacity >= 1.0f &&
            PixelLayer::fillsFrame(l.pixels))
            break;
    }
    if (at < 0) return *this;
    for (int i = 0; i < at; ++i)
        if (scopes.at(i).params.hasKaleido()) return *this;

    StackRenderJob j = *this;
    Scope own = scopes.at(at);
    j.floor = own.pixels;
    j.floorName = own.name;
    j.scopes.remove(0, at + 1);
    /* Its own adjustments are then those of a scope over the whole picture. */
    own.isPixels = false;
    own.pixels = PixelContent();
    if (!own.params.isIdentity()) j.scopes.prepend(own);
    j.spots.clear();
    const EditParams def;
    j.global.lensBlurAmount = def.lensBlurAmount;
    for (Scope &l : j.scopes) l.params.lensBlurRefine = def.lensBlurRefine;
    return j;
}

/* ---- What a bake was made from ---- */

QByteArray DevelopProperties::bakeKeyOf(const StackRenderJob &job)
{
/*
    Everything the picture depends on in the recipe. Written into the sidecar, so it must
    come out the same in a later Winnow: only the settings that differ from their defaults
    are in it, or each adjustment added to the program would put every bake out of date.
    What is outside the recipe (a preference, a new version of a mask model) is not seen.
*/
    static const QJsonObject defaults = EditStack::paramsToJson(EditParams());
    auto params = [](const EditParams &p) {
        QJsonObject o = EditStack::paramsToJson(p);
        for (auto it = defaults.constBegin(); it != defaults.constEnd(); ++it)
            if (o.value(it.key()) == it.value()) o.remove(it.key());
        return QJsonDocument(o).toJson(QJsonDocument::Compact);
    };
    auto num = [](double v) { return '|' + QByteArray::number(v, 'g', 7); };
    QByteArray d = "1";
    if (job.hasFloor()) d += "floor " + PixelLayer::keyOf(job.floor);
    else {
        d += params(job.global);
        for (const FillSpot &s : job.spots)
            if (s.enabled) d += "spot " + s.paramsJson.toUtf8();
    }
    for (const StackRenderJob::Scope &l : job.scopes) {
        d += "layer " + params(l.params) + num(l.opacity) + num(l.inverted) +
             num(l.maskEdge) + num(l.maskHalo) + num(l.maskFeather) + num(l.maskRefine) +
             '|' + l.maskRefineStrokes.toUtf8();
        if (l.isPixels) d += PixelLayer::keyOf(l.pixels);
        for (const MaskComponent &m : l.components)
            d += "mask" + num(m.tool) + num(m.op) + num(m.inverted) + num(m.feather) +
                 num(m.edge) + '|' + m.paramsJson.toUtf8();
    }
    return QCryptographicHash::hash(d, QCryptographicHash::Sha1).toHex();
}

DevelopProperties::StackRenderJob
DevelopProperties::jobUnder(const QString &fPath, EditStack s, int count) const
{
/*
    The picture as it is before the scope at `count` is applied, for a copy or a bake: no
    crop, because a layer is placed on the uncropped photo; no kaleidoscope, because it
    folds the finished frame with the layer in it.
*/
    s.scopes.resize(qBound(0, count, int(s.scopes.size())));
    if (!s.scopes.isEmpty()) s.scopes[0].maskedOnly = false;
    StackRenderJob job = buildStackJob(fPath, s, /*useGeometry*/false, /*useSpots*/true);
    job.global.kaleidoSegments = 0;
    for (StackRenderJob::Scope &l : job.scopes) l.params.kaleidoSegments = 0;
    job.scopes.removeIf([](const StackRenderJob::Scope &l) {
        return !l.isPixels && l.params.isIdentity();
    });
    return job;
}

QString DevelopProperties::bakeKey(const QString &fPath, const EditStack &s, int index) const
{
    return QString::fromLatin1(bakeKeyOf(jobUnder(fPath, s, index).onFloor()));
}

void DevelopProperties::turnStack(const QString &fPath, EditStack &s, int degrees) const
{
/*
    Turning the photo rewrites every mask and spot under a bake, and the bake with them.
    It is still the picture of them, so one that was up to date gets their new key.
*/
    QVector<int> current;
    for (int i = 1; i < s.scopes.size(); ++i) {
        const PixelContent &p = s.scopes.at(i).pixels;
        if (p.isBaked() && p.bakedFrom == bakeKey(fPath, s, i)) current << i;
    }
    EditRotate::stack(s, degrees);
    for (int i : std::as_const(current))
        s.scopes[i].pixels.bakedFrom = bakeKey(fPath, s, i);
}

/* ---- Making one ---- */

bool DevelopProperties::bakeJob(int index, bool again, BakeJob &out, QString *why)
{
/*
    A new bake goes directly over the last layer in it. Where that layer already is a
    baked picture, or has one directly over it, a second would only hide the first, so
    that one is made again -- unless it has had work done on it, which the new picture
    should then have in it.
*/
    if (G::isLogger) G::log("DevelopProperties::bakeJob", QString::number(index));
    auto no = [why](const QString &reason) {
        if (why) *why = reason;
        return false;
    };
    out = BakeJob();
    if (currentImagePath.isEmpty()) return no(tr("There is no photo open in Develop."));
    flushMaskAutoCommit();
    const EditStack s = stackFor(currentImagePath);
    const int last = int(s.scopes.size()) - 1;
    if (index < 0 || index > last) index = last;

    auto untouched = [&s](int i) {
        const EditScope &l = s.scopes.at(i);
        return PixelLayer::fillsFrame(l.pixels) && l.components.isEmpty() &&
               l.opacity >= 1.0f && l.params.isIdentity();
    };
    int old = -1;
    if (again) {
        if (index < 1 || !s.scopes.at(index).pixels.isBaked())
            return no(tr("There is no baked layer to bake again."));
        old = index;
    }
    else if (index > 0 && untouched(index)) old = index;
    else if (index < last && s.scopes.at(index + 1).pixels.isBaked()) old = index + 1;
    const int count = old > 0 ? old : index + 1;

    out.job = jobUnder(currentImagePath, s, count);
    out.key = QString::fromLatin1(bakeKeyOf(out.job.onFloor()));
    out.under = s.scopes.at(count - 1).name;
    out.beforeLook = std::all_of(out.job.scopes.cbegin(), out.job.scopes.cend(),
                                 [](const StackRenderJob::Scope &l) {
        return !l.isPixels || l.pixels.beforeLook;
    });
    for (int i = 1; i < count; ++i) if (s.scopes.at(i).enabled) ++out.layers;
    out.stay = old > 0 || index < activeScopeIndex;
    if (old > 0) {
        const EditScope &l = s.scopes.at(old);
        out.again = l.name;
        out.was = l.pixels;
        if (l.enabled && l.pixels.bakedFrom == out.key &&
            LayerAssets::IsUsable(currentImagePath, l.pixels.asset))
            return no(tr("\"%1\" is up to date: nothing under it has changed since it was "
                         "baked.").arg(l.name));
    }
    return true;
}

bool DevelopProperties::addBaked(const QString &fPath, const BakeJob &q,
                                 const PixelContent &picture, QString *name)
{
/*
    One History step. A bake made AGAIN keeps the layer: its name, opacity, adjustments
    and place in the stack. It is put back over the whole photo; what was erased from it
    stays erased while that still fits, which it does not once the photo has been turned.
*/
    if (G::isLogger) G::log("DevelopProperties::addBaked", fPath);
    if (currentImagePath.isEmpty() || fPath != currentImagePath) return false;
    flushMaskAutoCommit();
    flushPropagation();
    EditStack &s = stackCache[currentImagePath];
    if (s.scopes.isEmpty()) s.scopes.append(EditScope());
    s.scopes[0].name = "Global";
    const QString active = s.scopes.at(qBound(0, activeScopeIndex,
                                              int(s.scopes.size()) - 1)).name;
    PixelContent c = picture;
    c.fromPhoto = true;
    c.bakedFrom = q.key;
    c.beforeLook = q.beforeLook;
    c.cx = c.cy = 0.5;
    c.rotation = 0.0;
    c.size = double(c.w) / std::max(c.w, c.h);

    /* As in addPixelLayer: diffLinkedScopes compares by position, so its state gets the
       same change. */
    const bool mirrored = propagateScopesBase.size() == s.scopes.size();
    int at = -1;
    for (int i = 1; !q.again.isEmpty() && i < s.scopes.size(); ++i)
        if (s.scopes.at(i).name == q.again && s.scopes.at(i).pixels.isBaked()) at = i;
    if (at > 0) {
        EditScope &l = s.scopes[at];
        if (l.pixels.w == c.w && l.pixels.h == c.h && l.pixels.rotation == 0.0) {
            c.eraseStrokes = l.pixels.eraseStrokes;
            c.eraseAsset = l.pixels.eraseAsset;
        }
        if (!l.pixels.source.isEmpty()) c.source = l.pixels.source;
        l.pixels = c;
        l.enabled = true;
        if (mirrored) propagateScopesBase[at] = l;
    }
    else {
        EditScope l;
        l.kind = int(LayerKind::Pixel);
        l.name = uniqueScopeName(tr("Baked"));
        l.pixels = c;
        at = int(s.scopes.size());                  // the layer it was to go over is gone
        for (int i = 0; i < s.scopes.size(); ++i)
            if (s.scopes.at(i).name == q.under) at = i + 1;
        s.scopes.insert(at, l);
        if (mirrored) propagateScopesBase.insert(at, l);
    }
    const QString baked = s.scopes.at(at).name;
    activeScopeIndex = at;
    for (int i = 0; q.stay && i < s.scopes.size(); ++i)
        if (s.scopes.at(i).name == active) activeScopeIndex = i;
    if (activeScopeIndex == at) {
        selectedMaskIndex = -1;
        maskLatched = false;                // a pixel layer has no mask to show
    }
    if (costPath == fPath) costMs = 0;      // judged afresh
    if (name) *name = baked;
    noteScopeEdit(baked, q.again.isEmpty() ? tr("Bake layers") : tr("Bake again"));
    refreshScopeList();
    buildTree();
    noteNonMaskInteraction();
    emit paramsChanged();
    return true;
}

/* ---- Saying so ---- */

void DevelopProperties::bindLayerNotice(LayerNotice *notice)
{
    if (G::isLogger) G::log("DevelopProperties::bindLayerNotice");
    layerNotice = notice;
    if (layerNotice)
        connect(layerNotice, &LayerNotice::chosen, this, &DevelopProperties::onLayerNotice);
}

void DevelopProperties::setBakingLayers(bool baking)
{
    if (layerNotice) layerNotice->setBusy(baking);
}

void DevelopProperties::setCostUnder(const QString &fPath, const QString &above, qint64 ms)
{
    costPath = fPath;
    costAbove = above;
    costMs = ms;
    syncLayerNotice();
}

void DevelopProperties::syncLayerNotice()
{
/*
    Called after every edit and every change of layer. In order of how much it matters:

      Lost     a baked layer's picture is not stored any more; those under it are shown
      Stale    something under a baked layer has changed since it was made. Of several,
               the topmost: one that is made again puts those over it out of date in turn
      Covered  all are up to date, but the active layer is under one, so an edit there
               will not show
      Offer    no layer is baked, and a full-size render spends long on what is under the
               active one

    The first time an edit puts a bake that hides everything out of date, bakeHidesEdit
    says it in a popup too: the picture does not change, which looks like Winnow not
    working, and the edit may have been made where this panel is not in sight (a preset,
    Undo).
*/
    if (!layerNotice) return;
    /* What must be spent under the layer being worked on, on every settled render, before
       it is worth a line in the panel. A bake takes about as long, once. */
    constexpr qint64 kOfferMs = 2000;
    const EditStack s = stackCache.value(currentImagePath);
    noticeKind = NoticeKind::None;
    noticeLayer.clear();
    QString text, primary, secondary, hidden;
    auto say = [&](NoticeKind kind, const QString &layer, const QString &what,
                   const QString &first, const QString &second) {
        noticeKind = kind;
        noticeLayer = layer;
        text = what;
        primary = first;
        secondary = second;
    };
    bool baked = false;
    for (int at = int(s.scopes.size()) - 1; at > 0; --at) {
        const EditScope &l = s.scopes.at(at);
        if (!l.enabled || !l.pixels.isBaked()) continue;
        baked = true;
        const bool covers = PixelLayer::fillsFrame(l.pixels) && l.components.isEmpty() &&
                            l.opacity >= 1.0f;
        const QString id = currentImagePath + '\n' + l.name;
        if (!LayerAssets::IsUsable(currentImagePath, l.pixels.asset)) {
            if (noticeKind == NoticeKind::None || noticeKind == NoticeKind::Covered)
                say(NoticeKind::Lost, l.name,
                    tr("The picture of \"%1\" is no longer stored, so the layers under it "
                       "are shown.").arg(l.name),
                    tr("Bake again"), QString());
        }
        else if (bakeKey(currentImagePath, s, at) != l.pixels.bakedFrom) {
            if (noticeKind == NoticeKind::None || noticeKind == NoticeKind::Covered)
                say(NoticeKind::Stale, l.name,
                    covers ? tr("\"%1\" is out of date. Something under it has changed, and "
                                "will not show until it is baked again.").arg(l.name)
                           : tr("\"%1\" is out of date. Something under it has changed "
                                "since it was baked.").arg(l.name),
                    tr("Bake again"), tr("Hide it"));
            if (bakesSeen.remove(id) && covers) hidden = l.name;
        }
        else {
            bakesSeen.insert(id);
            if (covers && activeScopeIndex < at && noticeKind == NoticeKind::None)
                say(NoticeKind::Covered, l.name,
                    tr("\"%1\" covers this layer, so a change made here will not show until "
                       "it is baked again.").arg(l.name),
                    QString(), tr("Hide it"));
        }
    }
    if (!baked && costMs >= kOfferMs && costPath == currentImagePath &&
        activeScopeIndex > 0 && activeScopeIndex < s.scopes.size() &&
        s.scopes.at(activeScopeIndex).name == costAbove &&
        !offerDeclined.contains(currentImagePath)) {
        say(NoticeKind::Offer, costAbove,
            tr("What is under \"%1\" takes %2 s to render each time. Baked into one picture, "
               "it is done only once.")
                .arg(costAbove, QString::number(costMs / 1000.0, 'f', 1)),
            tr("Bake it"), tr("Not now"));
    }
    layerNotice->setNotice(text, primary, secondary);
    if (!hidden.isEmpty()) emit bakeHidesEdit(hidden);
}

void DevelopProperties::onLayerNotice(bool primary)
{
    if (G::isLogger) G::log("DevelopProperties::onLayerNotice");
    const int at = int(currentScopeNames().indexOf(noticeLayer));
    if (noticeKind == NoticeKind::Offer) {
        if (primary && at > 0) emit bakeRequested(at - 1, false);
        else if (!primary) {
            offerDeclined.insert(currentImagePath);
            syncLayerNotice();
        }
        return;
    }
    if (at < 1) return;
    if (primary) emit bakeRequested(at, true);
    else onScopeEnabledToggled(at, false);
}
