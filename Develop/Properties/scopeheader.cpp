#include "Develop/Properties/scopeheader.h"
#include "Develop/Layers/layerrowdelegate.h"
#include "Main/dockwidget.h"        // BarBtn
#include "Main/global.h"
#include "Utilities/clipboardimage.h"

#include <QComboBox>
#include <QAbstractItemView>
#include <QApplication>
#include <QLabel>
#include <QListView>
#include <QScrollBar>
#include <QStandardItemModel>
#include <QLineEdit>
#include <QKeyEvent>
#include <QMenu>
#include <QAction>
#include <QHBoxLayout>
#include <QVBoxLayout>
#include <QPainter>
#include <QPixmap>
#include <QIcon>
#include <QEvent>
#include <QMouseEvent>
#include <QLinearGradient>
#include <QTimer>

/*
    The Develop dock's scope control -- see scopeheader.h for the shape and the wiring.
*/

/* The layer name (Base, Mask 1, ...) is G::attentionColor (yellow) so the thing the
   panel below is editing reads apart from the section headers and slider captions under
   it. */

ScopeHeader::ScopeHeader(QWidget *parent) : QWidget(parent)
{
    if (G::isLogger) G::log("ScopeHeader::ScopeHeader");

    QVBoxLayout *outer = new QVBoxLayout(this);
    /* 4 px of dock background ABOVE the bar, so "Layers" is not welded to whatever ends
       directly above it. It goes on the layout rather than the bar's own padding:
       paintEvent fills scopeBar->geometry() with the header gradient, so padding the bar
       would grow the gradient instead of leaving a gap. */
    outer->setContentsMargins(0, 4, 0, 0);
    outer->setSpacing(0);

    buildScopeBar(outer);

    /* Host for the detail widgets, rebuilt by nobody: the details outlive every refresh.
       Translucent for the same reason the bar is -- under the app stylesheet a plain
       QWidget fills its background opaquely, painting over the dock background. */
    rowsContainer = new QWidget(this);
    rowsContainer->setAttribute(Qt::WA_TranslucentBackground);
    rowsLayout = new QVBoxLayout(rowsContainer);
    /* No bottom margin: the tree's first section header butts straight onto the bar's
       block, so the scope control and the sections read as one uninterrupted block. */
    rowsLayout->setContentsMargins(0, 0, 0, 0);
    rowsLayout->setSpacing(0);
    outer->addWidget(rowsContainer);

    setSizePolicy(QSizePolicy::Preferred, QSizePolicy::Fixed);
}

void ScopeHeader::buildScopeBar(QVBoxLayout *outer)
{
    /* "> Layers: 3 [Base v] [+] [-] [eye] [:]" -- the whole control on one line. It
       stands in for a panel header band, so it carries the band's gradient (painted in
       paintEvent) and the trailing [eye] [:] pair, plus a [+] that promotes New layer
       out of the menu it would otherwise be buried in. The combo lists every layer; the
       pair acts on whichever it has selected.
       The LEADING arrow opens the list of all the layers under the bar, or closes it
       to the one in the combo -- the same 9px glyph every band in this dock uses,
       sitting in the same gutter so the sub-headers below line up offset right of it. */
    scopeBar = new QWidget(this);
    scopeBar->setAttribute(Qt::WA_TranslucentBackground);
    QHBoxLayout *hb = new QHBoxLayout(scopeBar);
    /* Vertical padding ALL AT THE BOTTOM (0 / 6, where every other band in the dock uses
       3 / 3). The combo is ~6px taller than a bare caption, so this band is taller than
       the Raw, Mask, Submasks and section bands -- and with the padding split evenly the
       whole row rides the combo's centreline, sitting the arrow and "Layers" a few pixels
       lower than every caption above and below them. Hanging the extra height below the
       contents instead puts this arrow and caption the same distance from their band's
       top as Raw's and Basic's are from theirs, which is what the eye lines up on. */
    hb->setContentsMargins(G::headerLeftInset, 0, G::headerBtnRightInset, 6);
    hb->setSpacing(0);

    /* Collapse arrow, 9px in the tree's gutter like RawPanel's and the Mask bands' --
       the ONE control here that acts on the panel rather than on a scope, so it leads. */
    barCollapseBtn = new BarBtn();
    barCollapseBtn->setIconSize(QSize(9, 9));
    barCollapseBtn->setFixedSize(9, 16);
    barCollapseBtn->setStyleSheet("QToolButton { border: none; padding: 0;"
                                  " background: transparent; }");
    connect(barCollapseBtn, &BarBtn::clicked, this, [this]{ toggleLayersList(); });

    /* Captioned "Layers" (2026-12-23, when pixel layers joined the masks; "Masks"
       before that). In code the unit is still an EditScope. */
    barLabel = new QLabel(tr("Layers"), scopeBar);
    barLabel->setStyleSheet(G::labelCss(G::header2Color, G::strFontSize.toInt()));
    barLabel->setToolTip(tr("Choose the layer the settings below belong to. Base is the "
                            "photo, and its edits cover the whole image. A mask's edits "
                            "apply only where the mask covers. An image layer is a picture "
                            "laid over the photo, and an annotation layer holds text, "
                            "shapes or paint. Click to list all the layers, or only "
                            "the selected one."));
    /* A click anywhere on the bar that is not a button or the combo toggles too, as a
       band click does everywhere else in this dock (eventFilter). */
    scopeBar->setCursor(Qt::PointingHandCursor);
    scopeBar->installEventFilter(this);

    /* ": n" -- how many layers this image has, Base excluded (2026-12-03). Painted in
       the [+] glyph's own grey (G::glyphColor, #b8b8b8 in new.png) at the same G::iconOpacity BarBtn::setIcon
       draws it with, so the count reads as part of the bar's "add" affordance rather than
       as more caption. Refilled by updateScopeBar. */
    barCountLabel = new QLabel(scopeBar);
    /* Written out rather than via G::labelCss, whose color.name() drops the alpha. */
    barCountLabel->setStyleSheet(
        "QLabel { color: rgba(" + QString::number(G::glyphColor.red()) + ", "
        + QString::number(G::glyphColor.green()) + ", "
        + QString::number(G::glyphColor.blue()) + ", "
        + QString::number(G::iconOpacity) + ");"
        " background: transparent; font-size: " + G::strFontSize + "pt; }"
        " QLabel:disabled { color: " + G::disabledColor.name() + "; }");
    barCountLabel->setToolTip(tr("Layers on this image, Base not counted"));

    scopeCombo = new QComboBox(scopeBar);
    scopeCombo->setCursor(Qt::ArrowCursor);         // not the bar's hand
    scopeCombo->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
    scopeCombo->setToolTip(tr("The layer the settings below belong to. Type over its name "
                              "to rename it (Enter to keep, Esc to cancel). In the open "
                              "list the top layer is on top; drag a row to change the "
                              "order. Base is the photo: it stays at the bottom and "
                              "cannot be renamed."));
    /* The two views' rows, and the delegate that draws them in the combo's open list (the
       layers list has its own, with an eye). */
    rowModel = new QStandardItemModel(this);
    scopeCombo->setModel(rowModel);
    scopeCombo->setItemDelegate(new LayerRowDelegate(false, scopeCombo));
    /* The layer name (Base, Subject, Mask 1 ...) is yellow so the thing the panel below
       is editing reads apart from the section headers and slider captions under it. Only
       the text color is set: every other QComboBox property still comes from
       WidgetCSS::comboBox(), and the disabled rule is repeated here because a widget's
       own stylesheet outranks the application one. */
    scopeCombo->setStyleSheet("QComboBox { color: " + G::attentionColor.name() + "; }"
                              "QComboBox:disabled { color: " + G::disabledColor.name() + "; }"
                              /* The rename line edit of a mask scope (see hookScopeEdit)
                                 draws as the combo's own text, not as a field inside it. */
                              "QComboBox QLineEdit { color: " + G::attentionColor.name() + ";"
                              " background: transparent; border: none; padding: 0px; }");
    /* Typing renames the active scope; it never adds an item (and the Return-key insert
       is the only thing NoInsert turns off). */
    scopeCombo->setInsertPolicy(QComboBox::NoInsert);
    scopeCombo->installEventFilter(this);    // the rename edit's Enter / Esc
    /* A floor wide enough for the longest scope name the combo realistically shows
       ("Subject" / "Mask 10") plus its arrow: the combo has the bar's only stretch, so
       without this it is the part that gives when the dock narrows, and it would shrink
       to nothing before the layout defended anything else. With it, the bar has an honest
       minimum width for barMinimumWidth to report. */
    scopeCombo->setMinimumWidth(scopeCombo->fontMetrics().horizontalAdvance("Subject ") + 34);

    /* Drag-to-reorder in the open list: a filter on the popup list's viewport. view()
       creates the popup container, which installs its OWN filter on that viewport (it
       turns a release into a pick); ours is installed after it, so it runs first and can
       swallow the release that ends a drag. */
    scopeCombo->view()->viewport()->installEventFilter(this);

    /* activated (not currentIndexChanged): only a USER pick selects a scope. The refill
       in updateScopeBar is blocked as well, but activated never fires for it anyway. */
    connect(scopeCombo, QOverload<int>::of(&QComboBox::activated), this, [this](int row){
        scopeEditPending = false;            // a pick abandons a half-typed rename
        selectScopeDeferred(names.value(layerOf(row)));
    });
    barFiller = new QWidget(scopeBar);
    barFiller->setAttribute(Qt::WA_TranslucentBackground);
    barFiller->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
    barFiller->setFixedHeight(1);
    barFiller->hide();

    barAddBtn = new BarBtn();
    barAddBtn->setToolTip(tr("New layer: a mask, an image or an annotation"));
    /* new.png: the same [+] glyph SubmaskList's band uses for "add a submask", so the
       two "add" affordances in the Develop dock read alike. */
    barAddBtn->setIcon(":/images/icon16/new.png", G::iconOpacity);
    barAddBtn->setIconSize(QSize(16, 16));
    connect(barAddBtn, &BarBtn::clicked, this, [this]{
        QTimer::singleShot(0, this, [this]{ emit newLayerRequested(); });
    });

    /* [-] deletes the active layer. Disabled on Base, which cannot be deleted; the
       tooltip then says why (updateScopeBar sets both). No confirmation: the delete is a
       History step, so Undo brings the layer back. minus.png is new.png with the vertical
       stroke removed, so the pair reads alike. */
    barRemoveBtn = new BarBtn();
    barRemoveBtn->setIcon(":/images/icon16/minus.png", G::iconOpacity);
    barRemoveBtn->setIconSize(QSize(16, 16));
    barRemoveBtn->setEnabled(false);         // Base is active until setScopeRows says not
    barRemoveBtn->setToolTip(tr("Base cannot be deleted"));
    connect(barRemoveBtn, &BarBtn::clicked, this, [this]{
        QTimer::singleShot(0, this, [this]{ emit removeScopeRequested(); });
    });

    barEyeBtn = new BarBtn();
    barEyeBtn->setToolTip(tr("Show or hide the selected layer"));
    setEyeIcon(barEyeBtn, true);
    barEyeBtn->setIconSize(QSize(16, 16));
    connect(barEyeBtn, &BarBtn::clicked, this, [this]{ toggleActiveEnabled(); });

    barMenuBtn = new BarBtn();
    barMenuBtn->setToolTip(tr("Layer actions"));
    /* ellipsis_vertical.png: the vertical "kebab" glyph the whole dock uses for its
       action menus, dimmed by G::iconOpacity so it reads at the same brightness as the
       "?" tip buttons above it. */
    barMenuBtn->setIcon(":/images/icon16/ellipsis_vertical.png", G::iconOpacity);
    barMenuBtn->setIconSize(QSize(16, 16));
    connect(barMenuBtn, &BarBtn::clicked, this, [this]{ showScopeMenu(); });

    /* Every item is centred on the bar's ONE centreline. The combo is the tallest thing
       here, so without this the shorter items (the 9px arrow, the caption, the 16px
       buttons) each sit wherever their own size policy leaves them -- a plain QWidget
       stretches to the full row, a fixed one is placed by the layout's own rounding -- and
       they drift a pixel or two apart down the bar. AlignVCenter pins them all, and it
       costs the combo nothing: it keeps its stretch (a vertical flag does not touch the
       width) and its own policy already fixes its height. */
    const Qt::Alignment vc = Qt::AlignVCenter;
    hb->addWidget(barCollapseBtn, 0, vc);
    hb->addSpacing(G::decorationTitleGap);
    hb->addWidget(barLabel, 0, vc);
    hb->addWidget(barCountLabel, 0, vc);
    /* Two characters of clear space between the caption and the combo, so the band's own
       title reads apart from the scope it names. Measured from barLabel's font rather
       than hard-coded, so the gap still looks like two spaces when the font size changes
       with Preferences. */
    hb->addSpacing(barLabel->fontMetrics().averageCharWidth() * 2);
    hb->addWidget(scopeCombo, 1, vc);
    hb->addWidget(barFiller, 1, vc);
    hb->addSpacing(G::headerBtnGap);
    /* One bar-button width of clear space between the combo and the [+] [-] [eye] [:]
       run, so the buttons read as a group acting on the scope rather than as a fourth
       item in the combo's own row. 16 is BarBtn::sizeHint's width -- the gap is literally
       one button wide, which is what keeps it looking deliberate as the bar resizes. */
    hb->addSpacing(16);
    hb->addWidget(barAddBtn, 0, vc);
    hb->addSpacing(G::headerBtnGap);
    hb->addWidget(barRemoveBtn, 0, vc);
    hb->addSpacing(G::headerBtnGap);
    hb->addWidget(barEyeBtn, 0, vc);
    hb->addSpacing(G::headerBtnGap);
    hb->addWidget(barMenuBtn, 0, vc);
    outer->addWidget(scopeBar);

    /* The list of all the layers (the arrow open). Every press, click and drag is
       handled in listEvent: the view would select on the press, and a drag to reorder
       must not switch layers. */
    layerList = new QListView(this);
    listDelegate = new LayerRowDelegate(true, layerList);
    layerList->setModel(rowModel);
    layerList->setItemDelegate(listDelegate);
    layerList->setSelectionMode(QAbstractItemView::NoSelection);
    layerList->setEditTriggers(QAbstractItemView::NoEditTriggers);
    layerList->setFocusPolicy(Qt::NoFocus);
    layerList->setFrameShape(QFrame::NoFrame);
    layerList->setUniformItemSizes(true);
    layerList->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    layerList->setVerticalScrollMode(QAbstractItemView::ScrollPerPixel);
    layerList->setStyleSheet("QListView { border: none; background: "
                             + G::panelContentBg.name() + "; }");
    layerList->viewport()->setAttribute(Qt::WA_Hover);      // the row under the pointer
    layerList->viewport()->installEventFilter(this);
    layerList->setVisible(false);
    connect(listDelegate, &LayerRowDelegate::renamed, this,
            [this](int layer, const QString &name) {
        /* Deferred: the refresh closes the editor this came from. The rename is of the
           ACTIVE layer, which the first click of the double click made this one. */
        QTimer::singleShot(0, this, [this, layer, name] {
            if (layer == activeIndex) emit renameToRequested(name);
        });
    });
    outer->addWidget(layerList);

    listRule = new QWidget(this);           // drawn in paintEvent
    listRule->setAttribute(Qt::WA_TranslucentBackground);
    listRule->setFixedHeight(G::groupSeparatorWidth);
    listRule->hide();
    outer->addWidget(listRule);
    updateListArrow();
}

QString ScopeHeader::resetName(const QString &layer, bool annotation)
{
    return annotation ? tr("Reset all %1 edits").arg(layer) : tr("Reset %1").arg(layer);
}

QString ScopeHeader::resetPlacementName(const QString &layer, bool annotation)
{
    return annotation ? tr("Reset %1 parameters").arg(layer)
                      : tr("Reset size, rotation, opacity, edge and eraser");
}

QString ScopeHeader::baseName()
{
    return tr("Base");
}

int ScopeHeader::rowOf(int layer) const
{
    return int(names.size()) - 1 - layer;
}

void ScopeHeader::setSingleLine(bool on)
{
    if (singleLine == on) return;
    if (G::isLogger) G::log("ScopeHeader::setSingleLine", on ? "on" : "off");
    singleLine = on;
    scopeCombo->setVisible(on);
    barEyeBtn->setVisible(on);              // each row has its own
    barFiller->setVisible(!on);
    fitLayerList();
    layerList->setVisible(!on);
    syncListRule();
    updateListArrow();
}

void ScopeHeader::syncListRule()
{
    /* isHidden, not isVisible: whether they are up in the dock, wherever the dock is. */
    auto up = [this](int slot) { return rowDetail[slot] && !rowDetail[slot]->isHidden(); };
    listRule->setVisible(!singleLine &&
                         (up(NoticeDetail) || (up(LayerDetail) && !layerHeaded)));
}

void ScopeHeader::fitLayerList()
{
    const int n = rowModel->rowCount();
    layerList->setFixedHeight(qMin(n, kListRows) * listDelegate->rowHeight());
    layerList->setVerticalScrollBarPolicy(n > kListRows ? Qt::ScrollBarAsNeeded
                                                        : Qt::ScrollBarAlwaysOff);
}

void ScopeHeader::setRowTips(int layer, const ScopeRowInfo &info)
{
    QString tip = info.isGlobal
        ? tr("Base: the photo and the edits that cover all of it. It stays at the bottom.")
        : info.isBaked ? tr("%1: a picture of everything under it.").arg(info.name)
        : info.isPaint ? tr("%1: paint on the photo.").arg(info.name)
        : info.isText ? tr("%1: text on the photo.").arg(info.name)
        : info.isShape ? tr("%1: a shape on the photo.").arg(info.name)
        : info.isPixels ? tr("%1: an image layer.").arg(info.name)
                        : tr("%1: a mask. Its edits change everything below it, where the "
                             "mask covers.").arg(info.name);
    if (!info.source.isEmpty()) tip += " " + tr("Source: %1.").arg(info.source);
    if (!info.isGlobal && !singleLine)
        tip += " " + tr("Double-click to rename, drag to change the order.");
    rowModel->item(rowOf(layer))->setToolTip(tip);
}

QString ScopeHeader::eyeOffReason(int layer) const
{
    if (layer != 0 || baseHasEdits || !enabledStates.value(0, true)) return QString();
    return tr("The base layer has no edits to hide");
}

void ScopeHeader::setBaseHasEdits(bool on)
{
    if (baseHasEdits == on) return;
    baseHasEdits = on;
    syncEyes();
}

void ScopeHeader::syncEyes()
{
    const QString why = eyeOffReason(activeIndex);
    setEyeIcon(barEyeBtn, enabledStates.value(activeIndex, true));
    barEyeBtn->setEnabled(why.isEmpty());
    barEyeBtn->setToolTip(why.isEmpty() ? tr("Show or hide the selected layer") : why);
    if (QStandardItem *base = names.isEmpty() ? nullptr : rowModel->item(rowOf(0)))
        base->setData(eyeOffReason(0), LayerRowDelegate::EyeOffReasonRole);
}

void ScopeHeader::setThumb(int layer, const QImage &thumb)
{
    if (layer < 0 || layer >= names.size()) return;
    if (QStandardItem *item = rowModel->item(rowOf(layer)))
        item->setData(thumb, LayerRowDelegate::ThumbRole);
}

int ScopeHeader::barMinimumWidth() const
{
    if (!scopeBar || !scopeBar->layout()) return 0;
    return scopeBar->layout()->minimumSize().width();
}

void ScopeHeader::toggleLayersList()
{
    /* The owner saves the choice and calls setSingleLine. Next tick: that hides the combo
       or the list, and refills the rows. */
    const bool on = singleLine;
    QTimer::singleShot(0, this, [this, on]{ emit layersListToggled(on); });
}

void ScopeHeader::updateListArrow()
{
    if (!barCollapseBtn) return;
    /* The tree's own branch arrows: open (down) over the list of all the layers, closed
       (right) when the bar shows only the selected one. */
    const QString path = singleLine ? ":/images/branch-closed-winnow.png"
                                    : ":/images/branch-open-winnow.png";
    barCollapseBtn->setIcon(QIcon(QPixmap(path)));
    barCollapseBtn->setToolTip(singleLine ? tr("List all the layers")
                                          : tr("Show only the selected layer"));
}

bool ScopeHeader::eventFilter(QObject *obj, QEvent *event)
{
    if (scopeCombo && obj == scopeCombo->view()->viewport()
        && rowDragEvent(scopeCombo->view(), event))
        return true;
    if (layerList && obj == layerList->viewport() && listEvent(event)) return true;
    if ((event->type() == QEvent::ShowToParent || event->type() == QEvent::HideToParent)
        && (obj == rowDetail[NoticeDetail] || obj == rowDetail[LayerDetail]))
        syncListRule();
    /* The rename edit's Enter and Esc are handled HERE, on the COMBO, and consumed. The
       combo keeps the keyboard focus (its line edit is only a focus proxy) and forwards
       keys by calling lineEdit->event() directly, which bypasses any filter on the line
       edit. Unconsumed, QLineEdit emits editingFinished on Return and then IGNORES the
       key, so it would carry on up the parent chain as an unhandled Return. Esc puts
       the scope's name back. */
    if (obj == scopeCombo && hookedEdit && scopeCombo->isEditable()
        && (event->type() == QEvent::KeyPress || event->type() == QEvent::ShortcutOverride)) {
        const int k = static_cast<QKeyEvent*>(event)->key();
        if (G::isEnterKey(k) || k == Qt::Key_Escape) {
            event->accept();
            if (event->type() == QEvent::KeyPress) {
                if (k == Qt::Key_Escape) {
                    scopeEditPending = false;
                    hookedEdit->setText(names.value(activeIndex));
                }
                else commitScopeEdit();
                /* Either key ENDS the edit, so the caret leaves the field: left in it,
                   a committed rename looks like a keypress that did nothing. */
                scopeCombo->clearFocus();
            }
            return true;
        }
    }
    /* A click on the bar works the arrow, like a band click in every other Develop panel.
       The captions pass theirs up to the bar. So does a DISABLED button ([-] on Base),
       hence the look at what is under the pointer: that click must do nothing. DblClick
       is included because Qt sends it INSTEAD of the second press. */
    if (obj == scopeBar && scopeBar->isEnabled()
        && (event->type() == QEvent::MouseButtonPress
            || event->type() == QEvent::MouseButtonDblClick)) {
        QMouseEvent *me = static_cast<QMouseEvent*>(event);
        const QWidget *on = scopeBar->childAt(me->position().toPoint());
        const bool blank = !on || on == barLabel || on == barCountLabel || on == barFiller;
        if (blank && me->button() == Qt::LeftButton) { toggleLayersList(); return true; }
    }
    return QWidget::eventFilter(obj, event);
}

void ScopeHeader::updateScopeBar()
{
    /* Refill from the last setScopeRows. Blocked: setCurrentIndex must not read back as a
       user pick. */
    if (!scopeCombo) return;
    const QSignalBlocker block(scopeCombo);
    scopeCombo->setCurrentIndex(rowOf(activeIndex));
    /* A layer's name is edited in place; Base's never is. setEditable(false)
       deletes the line edit, so it is re-hooked whenever a new one appears. */
    scopeEditPending = false;
    scopeCombo->setEditable(activeIndex != 0);
    hookScopeEdit();
    if (scopeCombo->lineEdit()) scopeCombo->lineEdit()->setText(names.value(activeIndex));
    if (barCountLabel)
        barCountLabel->setText(": " + QString::number(qMax(0, int(names.size()) - 1)));
    fitLayerList();
    syncEyes();
    if (barRemoveBtn) {
        const bool canDelete = activeIndex != 0;
        barRemoveBtn->setEnabled(canDelete);
        barRemoveBtn->setToolTip(canDelete ? tr("Delete the selected layer")
                                           : tr("Base cannot be deleted"));
    }
}

bool ScopeHeader::rowDragEvent(QAbstractItemView *v, QEvent *event)
{
/*
    Drag a layer's row to a new place, in the combo's open list or the layers list. A press
    on a row arms it; moving startDragDistance turns the drag on (closed-hand cursor, a
    line marks the gap it would drop into). The release drops it: scopeMoveRequested(from,
    to) goes out next tick, and the combo's list closes. A press and release without the
    move is an ordinary click -- nothing here consumes it.

    Base (the last row) never drags, and no gap below it is offered (dropGapAt).
*/
    const bool popup = scopeCombo && v == scopeCombo->view();
    switch (event->type()) {
    case QEvent::MouseButtonPress: {
        endRowDrag(v);
        auto *me = static_cast<QMouseEvent*>(event);
        if (me->button() != Qt::LeftButton) return false;
        const QModelIndex idx = v->indexAt(me->position().toPoint());
        /* Needs two layers over Base: one alone has nowhere to go. */
        const int n = rowModel->rowCount();
        if (idx.isValid() && idx.row() < n - 1 && n > 2) {
            dragRow = idx.row();
            dragPressPos = me->position().toPoint();
        }
        return false;                        // the list still sees the press
    }
    case QEvent::MouseMove: {
        if (dragRow < 0) return false;
        auto *me = static_cast<QMouseEvent*>(event);
        if (!(me->buttons() & Qt::LeftButton)) { endRowDrag(v); return false; }
        const QPoint pos = me->position().toPoint();
        if (!dragging) {
            if ((pos - dragPressPos).manhattanLength() < QApplication::startDragDistance())
                return false;
            dragging = true;
            v->viewport()->setCursor(Qt::ClosedHandCursor);
        }
        /* Swallowed: the popup would otherwise move its highlight to the row under the
           cursor, which reads as "this one will be picked". The dragged row keeps it. */
        if (popup) v->setCurrentIndex(v->model()->index(dragRow, 0));
        showDropLine(v, dropGapAt(v, pos));
        return true;
    }
    case QEvent::MouseButtonRelease: {
        if (!dragging) { endRowDrag(v); return false; }
        const int from = dragRow;
        const int gap = dropGap;
        endRowDrag(v);
        /* Swallowed, so the popup does not read the release as a pick. */
        if (popup) scopeCombo->hidePopup();
        if (gap >= 0) {
            const int to = gap > from ? gap - 1 : gap;
            if (to != from) {
                const int a = layerOf(from), b = layerOf(to);
                QTimer::singleShot(0, this, [this, a, b]{ emit scopeMoveRequested(a, b); });
            }
        }
        return true;
    }
    case QEvent::Hide:
        endRowDrag(v);                       // Escape / click-away mid-drag
        return false;
    default:
        return false;
    }
}

bool ScopeHeader::listEvent(QEvent *event)
{
/*
    The layers list's mouse. A click acts on the RELEASE, on the row it began on: on the
    eye it shows or hides that layer, elsewhere it makes the layer the one being edited. A
    double click renames it. All of it is consumed, so the view selects nothing itself.
*/
    /* While a row is dragged the gray stays on it, not on the rows it passes over. */
    if (dragging && event->type() == QEvent::HoverMove) return true;
    if (rowDragEvent(layerList, event)) { pressedRow = -1; return true; }
    switch (event->type()) {
    case QEvent::MouseButtonPress: {
        auto *me = static_cast<QMouseEvent*>(event);
        if (me->button() != Qt::LeftButton) return false;   // the panel's context menu
        const QModelIndex idx = layerList->indexAt(me->position().toPoint());
        pressedRow = idx.isValid() ? idx.row() : -1;
        return true;
    }
    case QEvent::MouseMove:
        return static_cast<QMouseEvent*>(event)->buttons() & Qt::LeftButton;
    case QEvent::MouseButtonRelease: {
        auto *me = static_cast<QMouseEvent*>(event);
        if (me->button() != Qt::LeftButton) return false;
        const QPoint pos = me->position().toPoint();
        const QModelIndex idx = layerList->indexAt(pos);
        const int row = pressedRow;
        pressedRow = -1;
        if (!idx.isValid() || idx.row() != row) return true;
        const int layer = layerOf(row);
        if (listDelegate->eyeAt(pos, layerList->visualRect(idx))) {
            if (!eyeOffReason(layer).isEmpty()) return true;
            const bool on = enabledStates.value(layer, true);
            QTimer::singleShot(0, this,
                               [this, layer, on]{ emit scopeEnabledToggled(layer, !on); });
        }
        else if (layer != activeIndex) selectScopeDeferred(names.value(layer));
        return true;
    }
    case QEvent::MouseButtonDblClick: {
        auto *me = static_cast<QMouseEvent*>(event);
        if (me->button() != Qt::LeftButton) return false;
        const QPoint pos = me->position().toPoint();
        const QModelIndex idx = layerList->indexAt(pos);
        if (!idx.isValid()) return true;
        /* A double click on an eye is two clicks on it: the second one is this press. */
        if (listDelegate->eyeAt(pos, layerList->visualRect(idx))) pressedRow = idx.row();
        else if (layerOf(idx.row()) == activeIndex && activeIndex > 0) layerList->edit(idx);
        return true;
    }
    default:
        return false;
    }
}

int ScopeHeader::dropGapAt(QAbstractItemView *v, const QPoint &pos) const
{
    /* The insertion gap under pos: gap g sits above row g. The upper half of a row drops
       above it, the lower half below. Clamped so nothing can land below Base, the last
       row. */
    const int n = rowModel->rowCount();
    int gap;
    const QModelIndex idx = v->indexAt(pos);
    if (idx.isValid()) {
        const QRect r = v->visualRect(idx);
        gap = idx.row() + (pos.y() > r.center().y() ? 1 : 0);
    }
    else gap = pos.y() < 0 ? 0 : n;
    return qBound(0, gap, n - 1);
}

void ScopeHeader::showDropLine(QAbstractItemView *v, int gap)
{
    /* A gap either side of the dragged row is no move, so it gets no marker. */
    if (gap == dragRow || gap == dragRow + 1) gap = -1;
    dropGap = gap;
    QWidget *vp = v->viewport();
    if (gap < 0) { if (dropLine) dropLine->hide(); return; }
    if (!dropLine || dropLine->parentWidget() != vp) {
        delete dropLine;
        dropLine = new QWidget(vp);
        dropLine->setAttribute(Qt::WA_TransparentForMouseEvents);
        dropLine->setStyleSheet("background: " + G::attentionColor.name() + ";");
    }
    const int y = v->visualRect(v->model()->index(gap, 0)).top();   // gap <= n - 1
    dropLine->setGeometry(0, qMax(0, y - 1), vp->width(), 2);
    dropLine->raise();
    dropLine->show();
}

void ScopeHeader::endRowDrag(QAbstractItemView *v)
{
    if (dragging && v) v->viewport()->unsetCursor();
    dragging = false;
    dragRow = -1;
    dropGap = -1;
    if (dropLine) dropLine->hide();
}

void ScopeHeader::hookScopeEdit()
{
/*
    Wire the editable combo's line edit, once per line edit (QComboBox makes a new one each
    time setEditable(true) follows setEditable(false), i.e. on every switch away from
    Global).

    QComboBox's own editingFinished handler is DISCONNECTED: when the typed text matches
    another item ("Mask 1" typed over Mask 2) it selects that item and emits activated,
    turning a rename into a scope switch. With it gone, activated comes only from a real
    pick in the popup (or the wheel / arrow keys), and editingFinished means "rename".
    The completer goes too: it would auto-complete the typing into another scope's name.
*/
    QLineEdit *le = scopeCombo ? scopeCombo->lineEdit() : nullptr;
    if (le == hookedEdit) return;
    hookedEdit = le;
    if (!le) return;
    scopeCombo->setCompleter(nullptr);
    disconnect(le, &QLineEdit::editingFinished, scopeCombo, nullptr);
    connect(le, &QLineEdit::textEdited, this, [this]{ scopeEditPending = true; });
    connect(le, &QLineEdit::editingFinished, this, &ScopeHeader::commitScopeEdit);
}

void ScopeHeader::commitScopeEdit()
{
    /* Enter or focus-out on the rename edit. Only a USER edit counts (refills and popup
       picks set the text too). The owner validates the name ("Base" is reserved) and
       refreshes; the combo is put back first so a refused name does not stay on show.
       Deferred: the refresh can delete the line edit this signal came from. */
    if (!scopeEditPending || !hookedEdit) return;
    scopeEditPending = false;
    const QString entered = hookedEdit->text().trimmed();
    QTimer::singleShot(0, this, [this, entered]{
        updateScopeBar();
        if (!entered.isEmpty() && entered != names.value(activeIndex))
            emit renameToRequested(entered);
    });
}

void ScopeHeader::paintEvent(QPaintEvent *)
{
    /* The property-header gradient (G::headerGradientTop -> Bottom) behind the scope bar,
       which stands in for a panel header band. Everything below sits on the dock
       background.
       NO containment rail and NO panel separator under the BAR: it and the editor below
       it are ONE BLOCK, and a rule would cut the block in two. Under the open LIST there
       is one (listRule), or its last row and the layer's settings run together. It is in
       the group rule's color: G::panelSeparatorColor is all but the same as the surface
       on both sides of it. */
    if (!scopeBar || !scopeBar->isVisible()) return;
    QPainter p(this);
    const QRect r = scopeBar->geometry();
    QLinearGradient g(0, r.top(), 0, r.bottom());
    g.setColorAt(0, G::headerGradientTop);
    g.setColorAt(1, G::headerGradientBottom);
    p.fillRect(r, g);
    if (listRule->isVisible()) p.fillRect(listRule->geometry(), G::groupSeparatorColor);
}

void ScopeHeader::setScopes(const QStringList &n, int currentIndex)
{
    /* Convenience contract (default callers): all scopes enabled, 0 = Global. */
    QVector<ScopeRowInfo> rows;
    rows.reserve(n.size());
    for (int i = 0; i < n.size(); ++i) {
        ScopeRowInfo r;
        r.name = n.at(i);
        r.isGlobal = (i == 0);
        r.enabled = true;
        rows.append(r);
    }
    setScopeRows(rows, currentIndex);
}

void ScopeHeader::setScopeRows(const QVector<ScopeRowInfo> &rows, int active)
{
    activeIndex = (active >= 0 && active < rows.size()) ? active : 0;
    globalActive  = (activeIndex == 0);
    names.clear();
    enabledStates.clear();
    pixelLayers.clear();
    annotationLayers.clear();
    bakedLayers.clear();
    for (const ScopeRowInfo &r : rows) {
        names << r.name;
        enabledStates << r.enabled;
        pixelLayers << r.isPixels;
        annotationLayers << (r.isPaint || r.isText || r.isShape);
        bakedLayers << r.isBaked;
    }
    /* The rows are updated in place, never cleared: a refresh must not throw away the
       list's scroll position or a name being typed. */
    {
        const QSignalBlocker block(scopeCombo);
        rowModel->setRowCount(int(rows.size()));
        for (int i = 0; i < rows.size(); ++i) {
            const ScopeRowInfo &r = rows.at(i);
            const int row = rowOf(i);
            if (!rowModel->item(row)) rowModel->setItem(row, new QStandardItem);
            QStandardItem *item = rowModel->item(row);
            item->setText(r.isGlobal ? baseName() : r.name);
            item->setData(i, LayerRowDelegate::IndexRole);
            item->setData(r.type, LayerRowDelegate::TypeRole);
            item->setData(r.source, LayerRowDelegate::SourceRole);
            item->setData(r.enabled, LayerRowDelegate::EnabledRole);
            item->setData(i == activeIndex, LayerRowDelegate::ActiveRole);
            item->setData(r.thumb, LayerRowDelegate::ThumbRole);
            item->setData(QString(), LayerRowDelegate::EyeOffReasonRole);   // syncEyes: Base's
            setRowTips(i, r);
        }
        /* The open list is as wide as its longest row, not as the bar's combo. */
        int w = 0;
        QStyleOptionViewItem o;
        o.font = scopeCombo->view()->font();
        for (int row = 0; row < rowModel->rowCount(); ++row)
            w = qMax(w, scopeCombo->itemDelegate()->sizeHint(o, rowModel->index(row, 0))
                            .width());
        scopeCombo->view()->setMinimumWidth(qMin(w + G::scrollBarThickness, 520));
    }
    updateScopeBar();
}

void ScopeHeader::setRowDetail(QWidget *detail, int slot)
{
    if (slot < 0 || slot >= RowDetailSlotCount) return;
    if (rowDetail[slot] == detail) return;
    if (rowDetail[slot]) rowDetail[slot]->removeEventFilter(this);
    if (detailWrap[slot]) {
        /* Hand any previous detail back before the wrapper goes: re-parent it to
           rowsContainer, NOT nullptr -- a parentless QTreeView would briefly become a
           top-level window and flash on screen. */
        if (rowDetail[slot]) rowDetail[slot]->setParent(rowsContainer);
        delete detailWrap[slot];
        detailWrap[slot] = nullptr;
    }
    rowDetail[slot] = detail;
    if (!detail) { syncListRule(); return; }
    detail->installEventFilter(this);       // shown or hidden: see syncListRule

    /* No indent: the details start at the panel edge, so the adjustment tree's left edge
       -- and any rule it paints -- lines up with this widget's. The visible nesting comes
       from the section-header indent inside the tree. The wrapper is kept even so: it
       owns the slot's position in the layout, and detaching a detail must not disturb
       the other slot. */
    detailWrap[slot] = new QWidget(rowsContainer);
    detailWrap[slot]->setAttribute(Qt::WA_TranslucentBackground);
    QVBoxLayout *dl = new QVBoxLayout(detailWrap[slot]);
    dl->setContentsMargins(0, 0, 0, 0);
    dl->setSpacing(0);
    dl->addWidget(detail);
    /* Slot order IS layout order, whatever order the slots are bound in. */
    int at = 0;
    for (int i = 0; i < slot; ++i) if (detailWrap[i]) ++at;
    rowsLayout->insertWidget(at, detailWrap[slot]);
    detailWrap[slot]->show();
    syncListRule();
}

void ScopeHeader::selectScopeDeferred(const QString &name)
{
    /* Defer a tick: scopeSelected loops back through DevelopProperties -> setScopeRows,
       which refills the combo this pick came from. */
    QTimer::singleShot(0, this, [this, name]{ emit scopeSelected(name); });
}

void ScopeHeader::setEyeIcon(BarBtn *b, bool shown)
{
    if (!b) return;
    b->setIcon(shown ? ":/images/icon16/eye.png" : ":/images/icon16/eye_off.png",
               G::iconOpacity);
}

void ScopeHeader::toggleActiveEnabled()
{
    /* Flip the ACTIVE scope's enabled flag and let the owner push the new state back
       through setScopeRows (which re-syncs the icon). Deferred like every other emission
       here: the handler loops back through setScopeRows. */
    const int index = activeIndex;
    const bool on = enabledStates.value(index, true);
    QTimer::singleShot(0, this,
                       [this, index, on]{ emit scopeEnabledToggled(index, !on); });
}

void ScopeHeader::addHelpAction(QMenu *menu)
{
    /* "Layers help", last item in the menu -- the same place each section band in the tree
       below carries its own help. */
    if (!menu) return;
    menu->addSeparator();
    connect(menu->addAction(tr("Layers help")), &QAction::triggered,
            this, [this]{ emit helpRequested(); });
}

void ScopeHeader::showScopeMenu()
{
    if (G::isLogger) G::log("ScopeHeader::showScopeMenu");

    /* The bar's [:] is the ONLY menu in the panel, so it carries BOTH the active scope's
       actions and the panel-wide ones ("Reset all edits"). Read the choice as an int code
       while the menu is alive, then fire everything on the next tick (a select refills
       the combo this menu hangs off -- must not happen inside its own click handler). */
    enum { AddMask = 1, Reset, ResetPlacement, Remove, Rename, NewScope, Duplicate,
           CopyToLayer, CopyPixels, PasteCutout, Bake, BakeAgain, MoveToNew,
           MergeDown };
    const int index = activeIndex;
    const QString name = names.value(index);
    const bool isGlobal = (index == 0);
    const bool isPixels = pixelLayers.value(index);
    const bool isAnnotation = annotationLayers.value(index);

    QMenu menu(this);
    menu.setToolTipsVisible(true);       // the disabled "Show masked areas only" says why
    /* Any copied picture, not only a cutout made here. Offered for every layer. */
    auto addPaste = [&menu] {
        const bool can = ClipboardImage::Available();
        QAction *a = menu.addAction(tr("Paste cutout") + "\t"
                         + QKeySequence(QKeySequence::Paste)
                               .toString(QKeySequence::NativeText));
        a->setData(PasteCutout);
        a->setEnabled(can);
        a->setToolTip(can
            ? tr("Put the copied cutout or picture on a new image layer, directly above "
                 "this layer")
            : tr("No picture has been copied. Choose Copy cutout in the menu of a mask "
                 "first, or copy a selection in Photoshop or another app."));
    };
    if (isGlobal) {
        /* Base is the whole image: it has no mask, cannot be renamed and cannot
           be deleted, so its menu carries only what it can actually do. */
        menu.addAction(tr("New mask\tM"))->setData(NewScope);
        addPaste();
        menu.addSeparator();
        menu.addAction(tr("Reset %1").arg(baseName()))->setData(Reset);
    }
    else {
        if (!isPixels) {
            QAction *aMask = menu.addAction(tr("Modify %1 mask").arg(name) + "\t"
                             + QKeySequence("Alt+M").toString(QKeySequence::NativeText));
            aMask->setData(AddMask);
            menu.addSeparator();
        }
        menu.addAction(resetName(name, isAnnotation))->setData(Reset);
        if (isPixels)
            menu.addAction(resetPlacementName(name, isAnnotation))->setData(ResetPlacement);
        menu.addAction(tr("Rename %1").arg(name))->setData(Rename);
        const QString copyKey =
            "\t" + QKeySequence("Ctrl+J").toString(QKeySequence::NativeText);
        menu.addAction(tr("Duplicate %1").arg(name) + (isPixels ? copyKey : QString()))
            ->setData(Duplicate);
        const DrawnCommands drawn = isPixels && drawnCommands ? drawnCommands()
                                                              : DrawnCommands();
        if (!drawn.move.isEmpty()) {
            menu.addSeparator();
            auto add = [&menu](const QString &text, int code, const QString &tip,
                               const QString &whyNot) {
                QAction *a = menu.addAction(text);
                a->setData(code);
                a->setEnabled(whyNot.isEmpty());
                a->setToolTip(whyNot.isEmpty() ? tip : whyNot);
            };
            add(drawn.move, MoveToNew, drawn.moveTip, drawn.moveWhyNot);
            add(tr("Merge with layer below"), MergeDown, drawn.mergeTip, drawn.mergeWhyNot);
        }
        menu.addSeparator();
        if (!isPixels) {
            QAction *a = menu.addAction(tr("Copy %1 to new layer").arg(name) + copyKey);
            a->setData(CopyToLayer);
            a->setToolTip(tr("Put the part of the photo this mask covers on a layer of its "
                             "own, which can be moved, resized and erased"));
            a = menu.addAction(tr("Copy %1 cutout").arg(name));
            a->setData(CopyPixels);
            a->setToolTip(tr("Copy the part of the photo this mask covers, to paste on "
                             "another photo, or in Photoshop or another app"));
        }
        addPaste();
        menu.addSeparator();
        menu.addAction(tr("Delete %1").arg(name))->setData(Remove);
    }

    /* Everything up to this layer as one picture. Base's takes in the whole stack: with
       layers over it, a picture of the photo alone would have to be under them. */
    menu.addSeparator();
    const bool isTop = index == names.size() - 1;
    if (bakedLayers.value(index))
        menu.addAction(tr("Bake %1 again").arg(name))->setData(BakeAgain);
    if (!isTop || !bakedLayers.value(index)) {
        QAction *a = menu.addAction(names.size() < 2 ? tr("Bake the photo to a layer")
            : isGlobal || isTop ? tr("Bake all layers")
                                : tr("Bake %1 and everything under it").arg(name));
        a->setData(Bake);
        a->setToolTip(tr("Make one picture of them, as a layer of its own above them. "
                         "Editing over it is faster, and they all stay as they are."));
    }

    /* Global's "Show masked areas only", offered from every scope's menu: it is most use
       while a MASK scope is being worked, and it changes no selection. Its own connect,
       like "Reset all edits" below, so the per-scope dispatch ignores it. */
    menu.addSeparator();
    QAction *aMaskedOnly = menu.addAction(tr("Show masked areas only"));
    aMaskedOnly->setCheckable(true);
    aMaskedOnly->setChecked(maskedOnly);
    /* Needs at least one layer over Base: with none there is nothing to show, so it is
       disabled and its tooltip says why. */
    const bool haveMasks = names.size() > 1;
    aMaskedOnly->setEnabled(haveMasks);
    aMaskedOnly->setToolTip(haveMasks
        ? tr("Show only what the masks cover; the rest is transparent")
        : tr("No masks on this image: add one with New mask (M)"));
    connect(aMaskedOnly, &QAction::triggered, this,
            [this](bool on){ emit maskedOnlyToggled(on); });

    /* Wipes the whole recipe (every scope, the geometry and the spots), the history and
       the sidecar record, on every selected image. DevelopProperties confirms first.
       It fires through its own connect (no data code), so the per-scope dispatch below
       simply ignores it. */
    menu.addSeparator();
    connect(menu.addAction(tr("Reset all edits")), &QAction::triggered,
            this, [this]{ emit resetAllEditsRequested(); });
    addHelpAction(&menu);

    QAction *chosen = menu.exec(QCursor::pos());
    const int code = chosen ? chosen->data().toInt() : 0;
    if (code == 0) return;

    const int bakeTo = isGlobal ? -1 : index;
    QTimer::singleShot(0, this, [this, name, code, bakeTo]{
        emit scopeSelected(name);            // make this the active scope first
        /* The select can be REFUSED -- a submask still pending on the scope being left
           prompts, and "Cancel" keeps the old scope active (DevelopProperties re-asserts
           the rows, so currentScopeName reports the truth). Running the action anyway
           would apply it to the wrong scope: "Remove Mask 2" would remove Mask 1. */
        if (currentScopeName() != name) return;
        switch (code) {
            case AddMask:  emit addMaskRequested();     break;
            case Reset:    emit resetScopeRequested();  break;
            case ResetPlacement: emit resetPlacementRequested(); break;
            case Remove:   emit removeScopeRequested();  break;
            case Rename:   emit renameRequested();      break;
            case Duplicate: emit duplicateRequested();  break;
            case MoveToNew: emit moveToNewLayerRequested(); break;
            case MergeDown: emit mergeDownRequested();  break;
            case CopyToLayer: emit copyToLayerRequested(); break;
            case CopyPixels:  emit copyPixelsRequested();  break;
            case PasteCutout: emit pasteCutoutRequested(); break;
            case Bake:        emit bakeRequested(bakeTo, false); break;
            case BakeAgain:   emit bakeRequested(bakeTo, true);  break;
            case NewScope: emit addScopeRequested();    break;
        }
    });
}

void ScopeHeader::setCollapsed(bool c)
{
    /* State only -- the scope bar always stays visible. Hiding the adjustments below
       belongs to DevelopProperties::setTreeCollapsed; DevelopProperties drives this from
       Collapse-all / Solo / section-expand, so hiding anything here would take the scope
       control down with them. */
    collapsed = c;
}

QString ScopeHeader::currentScopeName() const
{
    return (activeIndex >= 0 && activeIndex < names.size()) ? names.at(activeIndex) : QString();
}
