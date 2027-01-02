#include "Develop/Properties/submasklist.h"
#include "Main/global.h"

#include <QAbstractItemView>
#include <QAction>
#include <QHBoxLayout>
#include <QMenu>
#include <QPainter>
#include <QPainterPath>
#include <QPixmap>
#include <QTimer>

/*
    SubmaskList (see submasklist.h): the mask's ordered submasks as a non-editable
    drop-down, the first row under the Submasks band.
*/

namespace {
/* A QComboBox that says when its popup closes, so the footprint of the item the
   highlight was on stops showing (QComboBox has no signal for it). */
class SubmaskCombo : public QComboBox
{
public:
    using QComboBox::QComboBox;
    std::function<void()> onPopupHidden;
    void hidePopup() override
    {
        QComboBox::hidePopup();
        if (onPopupHidden) onPopupHidden();
    }
};
}

SubmaskList::SubmaskList(QWidget *parent) : QWidget(parent)
{
    if (G::isLogger) G::log("SubmaskList::SubmaskList");
    setAttribute(Qt::WA_TranslucentBackground);
    QHBoxLayout *hb = new QHBoxLayout(this);
    hb->setContentsMargins(0, 0, 0, 0);
    hb->setSpacing(0);

    SubmaskCombo *c = new SubmaskCombo(this);
    combo = c;
    combo->setEditable(false);
    combo->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
    /* A floor wide enough for a typical submask name plus its op glyph and arrow, like
       the Masks combo's: the combo has the band's only stretch, so without one it would
       shrink to nothing as the dock narrows. The POPUP is widened to its longest item in
       refill(), so a long name ("Luminance Range (inverted)") is never cut off there. */
    combo->setMinimumWidth(combo->fontMetrics().horizontalAdvance("Color Range ") + 16 + 34);
    combo->setIconSize(QSize(16, 16));
    combo->setPlaceholderText(tr("No submasks yet"));
    combo->setToolTip(tr("The submasks this mask is built from, in the order they combine.\n"
                         "Pick one to edit its settings below. While the list is open,\n"
                         "the highlighted submask shows on the image."));
    hb->addWidget(combo, 1);

    /* activated, not currentIndexChanged: only a USER pick opens a submask (refill is
       blocked anyway). Picking the one already open does nothing -- it is open. */
    connect(combo, QOverload<int>::of(&QComboBox::activated), this, [this](int idx){
        if (idx < 0 || idx == selectedIndex) return;
        emitDeferred([this, idx]{ emit submaskSelected(idx); });
    });

    hoverTimer = new QTimer(this);
    hoverTimer->setSingleShot(true);
    hoverTimer->setInterval(kHoverDelayMs);
    connect(hoverTimer, &QTimer::timeout, this, [this]{ emitHovered(hoverCandidate); });
    connect(combo, QOverload<int>::of(&QComboBox::highlighted), this, [this](int idx){
        hoverCandidate = idx;
        if (idx == hoveredEmitted) hoverTimer->stop();
        else hoverTimer->start();
    });
    c->onPopupHidden = [this]{
        hoverTimer->stop();
        hoverCandidate = -1;
        emitHovered(-1);
    };

    setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
}

QString SubmaskList::opName(int op)
{
    return op == 1 ? tr("Subtract") : op == 2 ? tr("Intersect") : tr("Add");
}

QString SubmaskList::refineModeName(int mode)
{
    return mode == 1 ? tr("Remove") : mode == 2 ? tr("Fix Edge") : tr("Add");
}

QIcon SubmaskList::opIcon(int op)
{
    /* Painted rather than shipped, drawn to match images/icon16/new.png (the [+] on the
       Submasks band): 16x16 logical, 2px strokes in the same grey spanning x/y 3..12, and
       G::iconOpacity like every BarBtn icon. Painted at 2x so it stays crisp on Retina. */
    const qreal dpr = 2.0;
    QPixmap pm(int(16 * dpr), int(16 * dpr));
    pm.setDevicePixelRatio(dpr);
    pm.fill(Qt::transparent);
    QPainter p(&pm);
    p.setRenderHint(QPainter::Antialiasing);
    p.setOpacity(G::iconOpacity);
    QPen pen(G::glyphColor, 2.0, Qt::SolidLine, Qt::FlatCap, Qt::MiterJoin);
    p.setPen(pen);
    p.setBrush(Qt::NoBrush);
    if (op == kBlankIcon) {                     // Refine Fix Edge: no glyph
    }
    else if (op == 1) {                         // Subtract: -
        p.drawLine(QPointF(3, 8), QPointF(13, 8));
    }
    else if (op == 2) {                         // Intersect: an arch (n)
        QPainterPath path;
        path.moveTo(4, 13);
        path.lineTo(4, 8);
        path.arcTo(QRectF(4, 4, 8, 8), 180, -180);
        path.lineTo(12, 13);
        p.drawPath(path);
    }
    else {                                      // Add: +
        p.drawLine(QPointF(3, 8), QPointF(13, 8));
        p.drawLine(QPointF(8, 3), QPointF(8, 13));
    }
    p.end();
    return QIcon(pm);
}

QString SubmaskList::opGlyph(int op)
{
    /* One character that says what the submask DOES to the mask so far: it adds area,
       takes area away, or keeps only the overlap. */
    return op == 1 ? QString("-") : op == 2 ? QString("∩") : QString("+");
}

void SubmaskList::emitDeferred(std::function<void()> fn)
{
    QTimer::singleShot(0, this, [fn]{ fn(); });
}

void SubmaskList::emitHovered(int index)
{
    if (index == hoveredEmitted) return;
    hoveredEmitted = index;
    emit hoveredChanged(index);
}

void SubmaskList::setSubmasks(const QVector<SubmaskRowInfo> &rows, int selected)
{
    infos = rows;
    selectedIndex = (selected >= 0 && selected < rows.size()) ? selected : -1;
    /* The named submask is the open one; none open shows "Choose submask". */
    currentIndex = selectedIndex;
    refill();
    emit submasksChanged();
}

const SubmaskRowInfo *SubmaskList::currentInfo() const
{
    return (currentIndex >= 0 && currentIndex < infos.size()) ? &infos.at(currentIndex)
                                                              : nullptr;
}


QString SubmaskList::opChangeTip(int op)
{
    const QString what = op == 1 ? tr("its area is cut out of the mask above it")
                       : op == 2 ? tr("only where it overlaps the mask above it survives")
                                 : tr("its area joins the mask above it");
    return tr("Make this submask %1: %2.\nChanges this submask's operation; it does not "
              "add a new submask.").arg(opName(op), what);
}

QString SubmaskList::itemText(int index, const SubmaskRowInfo &r) const
{
    Q_UNUSED(index)
    QString t = r.toolName;
    if (r.inverted) t += tr(" (inverted)");
    if (!r.enabled) t += tr(" (hidden)");
    return t;
}

void SubmaskList::refill()
{
    /* Blocked: setCurrentIndex must not read back as a user pick. */
    const QSignalBlocker block(combo);
    combo->clear();
    for (int i = 0; i < infos.size(); ++i) {
        const SubmaskRowInfo &r = infos.at(i);
        /* The op glyph says what the submask does to the mask so far. The first one has
           nothing under it, so it always adds; a Refine Brush shows its mode. */
        const int glyph = r.refineMode >= 0 ? (r.refineMode == 2 ? kBlankIcon : r.refineMode)
                        : (i == 0 ? 0 : r.op);
        combo->addItem(opIcon(glyph), itemText(i, r));
        QString tip = r.pending ? tr("Being built -- it joins the mask once your edits "
                                     "settle (Return lands it now, Esc discards it)")
                                : tr("%1 -- pick to edit its settings")
                                      .arg(r.refineMode >= 0
                                           ? tr("Refine: %1").arg(refineModeName(r.refineMode))
                                           : opName(i == 0 ? 0 : r.op));
        if (i == 0) tip += tr("\nThe first submask starts the mask, so it always adds.");
        combo->setItemData(i, tip, Qt::ToolTipRole);
        if (!r.enabled)
            combo->setItemData(i, G::disabledColor, Qt::ForegroundRole);
    }
    combo->setCurrentIndex(currentIndex);        // -1 shows the placeholder
    combo->setPlaceholderText(infos.isEmpty() ? tr("No submasks yet")
                                              : tr("Choose submask"));
    /* Disabled with the reason in the tooltip rather than hidden: an empty mask's band
       still shows where its submasks will be listed. */
    combo->setEnabled(!infos.isEmpty());
    /* The popup fits its longest item, whatever the band's width. */
    int w = 0;
    const QFontMetrics fm = combo->fontMetrics();
    for (int i = 0; i < combo->count(); ++i)
        w = qMax(w, fm.horizontalAdvance(combo->itemText(i)));
    combo->view()->setMinimumWidth(w + combo->iconSize().width() + 40);
}

void SubmaskList::toggleSelectedEnabled()
{
    const SubmaskRowInfo *r = currentInfo();
    if (!r) return;
    const int index = currentIndex;
    const bool on = !r->enabled;
    emitDeferred([this, index, on]{ emit enabledToggled(index, on); });
}

namespace {
/* Codes for the selected submask's band-menu actions, kept clear of anything the band
   itself might put in QAction::data. */
enum SelectedAction { SaBase = 0x5300, SaOpAdd, SaOpSubtract, SaOpIntersect,
                      SaInvert, SaUp, SaDown, SaDup, SaCutout, SaDel,
                      SaRefineAdd, SaRefineRemove, SaRefineEdge, SaEnd };
}

void SubmaskList::addSelectedActions(QMenu *menu)
{
    const SubmaskRowInfo *rp = currentInfo();
    if (!menu || !rp) return;
    const SubmaskRowInfo r = *rp;
    const int index = currentIndex;
    /* Op is meaningless on the first submask -- there is nothing under it to combine
       with -- so offer it only from the second one down. */
    if (index > 0 && r.refineMode >= 0) {         // a Refine Brush: its modes, not ops
        menu->addSeparator();
        const int codes[3] = {SaRefineAdd, SaRefineRemove, SaRefineEdge};
        for (int mode = 0; mode < 3; ++mode) {
            QAction *a = menu->addAction(refineModeName(mode));
            a->setToolTip(tr("Change this Refine Brush's mode to %1; it does not add a "
                             "new submask.").arg(refineModeName(mode)));
            a->setData(codes[mode]);
            a->setCheckable(true);
            a->setChecked(r.refineMode == mode);
        }
    }
    else if (index > 0) {
        menu->addSeparator();
        const int codes[3] = {SaOpAdd, SaOpSubtract, SaOpIntersect};
        for (int op = 0; op < 3; ++op) {
            QAction *a = menu->addAction(opName(op));
            a->setToolTip(opChangeTip(op));
            a->setData(codes[op]);
            a->setCheckable(true);
            a->setChecked(r.op == op);
        }
    }
    menu->addSeparator();
    QAction *inv = menu->addAction(tr("Invert %1").arg(r.toolName));
    inv->setData(int(SaInvert));
    inv->setCheckable(true);
    inv->setChecked(r.inverted);
    QAction *up = menu->addAction(tr("Move %1 up").arg(r.toolName));
    up->setData(int(SaUp));
    up->setEnabled(index > 0);
    QAction *down = menu->addAction(tr("Move %1 down").arg(r.toolName));
    down->setData(int(SaDown));
    down->setEnabled(index < infos.size() - 1);
    menu->addAction(tr("Duplicate %1").arg(r.toolName))->setData(int(SaDup));
    QAction *cut = menu->addAction(tr("Copy %1 cutout").arg(r.toolName));
    cut->setData(int(SaCutout));
    cut->setEnabled(r.refineMode < 0);
    cut->setToolTip(r.refineMode < 0
        ? tr("Copy the part of the photo this submask covers by itself, to paste on another "
             "photo. The other submasks and the Mask attributes are left out: for the whole "
             "mask, use the menu of the Layers header.")
        : tr("A Refine Brush only changes the submasks above it, so it has no cutout of its "
             "own. For the whole mask, use the menu of the Layers header."));
    menu->addAction(tr("Delete %1").arg(r.toolName))->setData(int(SaDel));
}

bool SubmaskList::runSelectedAction(const QVariant &data)
{
    bool ok = false;
    const int code = data.toInt(&ok);
    if (!ok || code <= SaBase || code >= SaEnd) return false;
    const int index = currentIndex;
    if (index < 0) return true;
    const int last = infos.size() - 1;
    emitDeferred([this, index, code, last]{
        switch (code) {
            case SaOpAdd:        emit opChanged(index, 0);           break;
            case SaOpSubtract:   emit opChanged(index, 1);           break;
            case SaOpIntersect:  emit opChanged(index, 2);           break;
            case SaRefineAdd:    emit refineModeRequested(index, 0); break;
            case SaRefineRemove: emit refineModeRequested(index, 1); break;
            case SaRefineEdge:   emit refineModeRequested(index, 2); break;
            case SaInvert:       emit invertRequested(index);        break;
            case SaUp:   if (index > 0)    emit moveRequested(index, index - 1);  break;
            case SaDown: if (index < last) emit moveRequested(index, index + 1);  break;
            case SaDup:          emit duplicateRequested(index);     break;
            case SaCutout:       emit cutoutRequested(index);        break;
            case SaDel:          emit deleteRequested(index);        break;
        }
    });
    return true;
}
