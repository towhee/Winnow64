#include "Develop/Properties/scopeheader.h"
#include "Main/dockwidget.h"        // BarBtn
#include "Main/global.h"

#include <QComboBox>
#include <QAbstractItemView>
#include <QApplication>
#include <QLabel>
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

/* The scope caption (Global, Mask 1, ...) is G::attentionColor (yellow) so the thing the
   panel below is editing reads apart from the section headers and slider captions under
   it. */

ScopeHeader::ScopeHeader(QWidget *parent) : QWidget(parent)
{
    if (G::isLogger) G::log("ScopeHeader::ScopeHeader");

    QVBoxLayout *outer = new QVBoxLayout(this);
    /* 4 px of dock background ABOVE the bar, so "Masks" is not welded to whatever ends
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
    /* "v Edits [Global v] [+] [-] [eye] [:]" -- the whole scope control on one line. It stands
       in for a panel header band, so it carries the band's gradient (painted in
       paintEvent) and the trailing [eye] [:] pair, plus a [+] that promotes New mask out
       of the menu it would otherwise be buried in. The combo lists every scope; the pair
       acts on whichever it has selected.
       The LEADING arrow folds the details below away -- the Mask panel and the whole
       adjustment tree, headers and all -- the same 9px glyph every band in this dock
       uses, sitting in the same gutter so the sub-headers it hides line up offset right
       of it. */
    scopeBar = new QWidget(this);
    scopeBar->setAttribute(Qt::WA_TranslucentBackground);
    QHBoxLayout *hb = new QHBoxLayout(scopeBar);
    /* Vertical padding ALL AT THE BOTTOM (0 / 6, where every other band in the dock uses
       3 / 3). The combo is ~6px taller than a bare caption, so this band is taller than
       the Raw, Mask, Submasks and section bands -- and with the padding split evenly the
       whole row rides the combo's centreline, sitting the arrow and "Masks" a few pixels
       lower than every caption above and below them. Hanging the extra height below the
       contents instead puts this arrow and caption the same distance from their band's
       top as Raw's and Basic's are from theirs, which is what the eye lines up on. */
    hb->setContentsMargins(G::headerLeftInset, 0, G::headerBtnRightInset, 6);
    hb->setSpacing(0);

    /* Collapse arrow, 9px in the tree's gutter like RawPanel's and the Mask bands' --
       the ONE control here that acts on the panel rather than on a scope, so it leads. */
    barCollapseBtn = new BarBtn();
    barCollapseBtn->setToolTip("Hide or show the edits below");
    barCollapseBtn->setIconSize(QSize(9, 9));
    barCollapseBtn->setFixedSize(9, 16);
    barCollapseBtn->setStyleSheet("QToolButton { border: none; padding: 0;"
                                  " background: transparent; }");
    connect(barCollapseBtn, &BarBtn::clicked, this, [this]{ toggleEditsCollapsed(); });

    /* Captioned "Masks" (2026-12-01; it read "Scope", which collided with the Scopes
       strip's header above it). In code the unit is still an EditScope. */
    barLabel = new QLabel(tr("Masks"), scopeBar);
    barLabel->setStyleSheet(G::labelCss(G::header2Color, G::strFontSize.toInt()));
    barLabel->setToolTip("Choose what the edits below apply to. Global covers the whole "
                         "image; each mask has its own settings, applied only where the "
                         "mask covers. Click to hide or show the edits below.");
    /* The caption toggles too, as a band click does everywhere else in this dock. Only
       the caption: the rest of the bar is combo and buttons with their own jobs. */
    barLabel->setCursor(Qt::PointingHandCursor);
    barLabel->installEventFilter(this);

    /* ": n" -- how many masks this image has, Global excluded (2026-12-03). Painted in
       the [+] glyph's own grey (G::glyphColor, #b8b8b8 in new.png) at the same G::iconOpacity BarBtn::setIcon
       draws it with, so the count reads as part of the bar's "add" affordance rather than
       as more caption. Refilled by updateScopeBar. A click folds, like the caption. */
    barCountLabel = new QLabel(scopeBar);
    /* Written out rather than via G::labelCss, whose color.name() drops the alpha. */
    barCountLabel->setStyleSheet(
        "QLabel { color: rgba(" + QString::number(G::glyphColor.red()) + ", "
        + QString::number(G::glyphColor.green()) + ", "
        + QString::number(G::glyphColor.blue()) + ", "
        + QString::number(G::iconOpacity) + ");"
        " background: transparent; font-size: " + G::strFontSize + "pt; }"
        " QLabel:disabled { color: " + G::disabledColor.name() + "; }");
    barCountLabel->setToolTip("Masks on this image, Global not counted");
    barCountLabel->setCursor(Qt::PointingHandCursor);
    barCountLabel->installEventFilter(this);

    scopeCombo = new QComboBox(scopeBar);
    scopeCombo->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
    scopeCombo->setToolTip("The scope the settings below belong to:\n"
                           "Global, or one of this image's masks.\n"
                           "Type over a mask's name to rename it (Enter to keep,\n"
                           "Esc to cancel). Global cannot be renamed.\n"
                           "Drag a mask in the open list to change the order the\n"
                           "masks apply in. Global always stays first.");
    /* The scope name (Global, Subject, Mask 1 ...) is yellow so the thing the panel below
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
    connect(scopeCombo, QOverload<int>::of(&QComboBox::activated), this, [this](int idx){
        scopeEditPending = false;            // a pick abandons a half-typed rename
        selectScopeDeferred(names.value(idx));
    });

    barAddBtn = new BarBtn();
    barAddBtn->setToolTip("New mask  (M)");
    /* new.png: the same [+] glyph SubmaskList's band uses for "add a submask", so the
       two "add" affordances in the Develop dock read alike. */
    barAddBtn->setIcon(":/images/icon16/new.png", G::iconOpacity);
    barAddBtn->setIconSize(QSize(16, 16));
    connect(barAddBtn, &BarBtn::clicked, this, [this]{
        QTimer::singleShot(0, this, [this]{ emit addScopeRequested(); });
    });

    /* [-] deletes the active mask. Shown only while a mask is active (Global cannot be
       deleted), but it keeps its place when hidden so the combo does not jump wider and
       narrower as the selection moves between Global and a mask. No confirmation: the
       delete is a History step, so Undo brings the mask back. minus.png is new.png with
       the vertical stroke removed, so the pair reads alike. */
    barRemoveBtn = new BarBtn();
    barRemoveBtn->setToolTip("Delete the selected mask");
    barRemoveBtn->setIcon(":/images/icon16/minus.png", G::iconOpacity);
    barRemoveBtn->setIconSize(QSize(16, 16));
    QSizePolicy removeSp = barRemoveBtn->sizePolicy();
    removeSp.setRetainSizeWhenHidden(true);
    barRemoveBtn->setSizePolicy(removeSp);
    barRemoveBtn->setVisible(false);         // Global is active until setScopeRows says not
    connect(barRemoveBtn, &BarBtn::clicked, this, [this]{
        QTimer::singleShot(0, this, [this]{ emit removeScopeRequested(); });
    });

    barEyeBtn = new BarBtn();
    barEyeBtn->setToolTip("Show or hide the selected scope's changes");
    setEyeIcon(barEyeBtn, true);
    barEyeBtn->setIconSize(QSize(16, 16));
    connect(barEyeBtn, &BarBtn::clicked, this, [this]{ toggleActiveEnabled(); });

    barMenuBtn = new BarBtn();
    barMenuBtn->setToolTip("Mask actions");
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
    updateEditsCollapseIcon();
}

int ScopeHeader::barMinimumWidth() const
{
    if (!scopeBar || !scopeBar->layout()) return 0;
    return scopeBar->layout()->minimumSize().width();
}

void ScopeHeader::toggleEditsCollapsed()
{
    setEditsCollapsed(!editsCollapsed);
    /* A USER fold only: setEditsCollapsed stays silent so a programmatic sync cannot loop
       back through the owner. Deferred like every other emission here. */
    const bool c = editsCollapsed;
    QTimer::singleShot(0, this, [this, c]{ emit editsCollapseToggled(c); });
}

void ScopeHeader::setEditsCollapsed(bool c)
{
    /* Hide the DETAILS (the Mask panel and the adjustment tree), never the bar: the scope
       combo and its actions have to stay reachable to unfold them again. */
    editsCollapsed = c;
    if (rowsContainer) rowsContainer->setVisible(!editsCollapsed);
    updateEditsCollapseIcon();
}

void ScopeHeader::updateEditsCollapseIcon()
{
    if (!barCollapseBtn) return;
    /* The tree's own branch arrows: open (down) when the details show, closed (right)
       when they are hidden. */
    const QString path = editsCollapsed ? ":/images/branch-closed-winnow.png"
                                        : ":/images/branch-open-winnow.png";
    barCollapseBtn->setIcon(QIcon(QPixmap(path)));
}

bool ScopeHeader::eventFilter(QObject *obj, QEvent *event)
{
    if (scopeCombo && obj == scopeCombo->view()->viewport() && popupDragEvent(event))
        return true;
    /* A click on the "Masks" caption folds the details, like a band click in every other
       Develop panel. */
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
    if ((obj == barLabel || obj == barCountLabel)
        && event->type() == QEvent::MouseButtonPress) {
        QMouseEvent *me = static_cast<QMouseEvent*>(event);
        if (me->button() == Qt::LeftButton) { toggleEditsCollapsed(); return true; }
    }
    return QWidget::eventFilter(obj, event);
}

void ScopeHeader::updateScopeBar()
{
    /* Refill from the last setScopeRows. Blocked: setCurrentIndex must not read back as a
       user pick. */
    if (!scopeCombo) return;
    const QSignalBlocker block(scopeCombo);
    scopeCombo->clear();
    scopeCombo->addItems(names);
    scopeCombo->setCurrentIndex(activeIndex);
    /* A MASK scope's name is edited in place; Global's never is. setEditable(false)
       deletes the line edit, so it is re-hooked whenever a new one appears. */
    scopeEditPending = false;
    scopeCombo->setEditable(activeIndex != 0);
    hookScopeEdit();
    if (scopeCombo->lineEdit()) scopeCombo->lineEdit()->setText(names.value(activeIndex));
    if (barCountLabel)
        barCountLabel->setText(": " + QString::number(qMax(0, int(names.size()) - 1)));
    setEyeIcon(barEyeBtn, enabledStates.value(activeIndex, true));
    if (barRemoveBtn) barRemoveBtn->setVisible(activeIndex != 0);
}

bool ScopeHeader::popupDragEvent(QEvent *event)
{
/*
    Drag a MASK row in the combo's open list to a new place. A press on a mask row arms
    it; moving startDragDistance turns the drag on (closed-hand cursor, the dragged row
    stays highlighted, a line marks the gap it would drop into). The release drops it:
    the popup closes and scopeMoveRequested(from, to) goes out next tick. A press and
    release without the move is an ordinary pick -- nothing here consumes it.

    Global (row 0) never drags, and no gap above it is offered: popupDropGap clamps to
    gap 1, the slot just below Global.
*/
    QAbstractItemView *v = scopeCombo->view();
    switch (event->type()) {
    case QEvent::MouseButtonPress: {
        endPopupDrag();
        auto *me = static_cast<QMouseEvent*>(event);
        if (me->button() != Qt::LeftButton) return false;
        const QModelIndex idx = v->indexAt(me->position().toPoint());
        /* Needs two masks: one alone has nowhere to go. */
        if (idx.isValid() && idx.row() > 0 && scopeCombo->count() > 2) {
            dragRow = idx.row();
            dragPressPos = me->position().toPoint();
        }
        return false;                        // the list still sees the press
    }
    case QEvent::MouseMove: {
        if (dragRow < 1) return false;
        auto *me = static_cast<QMouseEvent*>(event);
        if (!(me->buttons() & Qt::LeftButton)) { endPopupDrag(); return false; }
        const QPoint pos = me->position().toPoint();
        if (!dragging) {
            if ((pos - dragPressPos).manhattanLength() < QApplication::startDragDistance())
                return false;
            dragging = true;
            v->viewport()->setCursor(Qt::ClosedHandCursor);
        }
        /* Swallowed: the popup would otherwise move its highlight to the row under the
           cursor, which reads as "this one will be picked". The dragged row keeps it. */
        v->setCurrentIndex(v->model()->index(dragRow, 0));
        showDropLine(popupDropGap(pos));
        return true;
    }
    case QEvent::MouseButtonRelease: {
        if (!dragging) { endPopupDrag(); return false; }
        const int from = dragRow;
        const int gap = dropGap;
        endPopupDrag();
        /* Swallowed, so the popup does not read the release as a pick. */
        scopeCombo->hidePopup();
        if (gap >= 1) {
            const int to = gap > from ? gap - 1 : gap;
            if (to != from)
                QTimer::singleShot(0, this, [this, from, to]{
                    emit scopeMoveRequested(from, to);
                });
        }
        return true;
    }
    case QEvent::Hide:
        endPopupDrag();                      // Escape / click-away mid-drag
        return false;
    default:
        return false;
    }
}

int ScopeHeader::popupDropGap(const QPoint &pos) const
{
    /* The insertion gap under pos: gap g sits above row g, so g == count is below the
       last row. The upper half of a row drops above it, the lower half below. Clamped to
       1..count so nothing can land above Global. */
    QAbstractItemView *v = scopeCombo->view();
    const int n = scopeCombo->count();
    int gap;
    const QModelIndex idx = v->indexAt(pos);
    if (idx.isValid()) {
        const QRect r = v->visualRect(idx);
        gap = idx.row() + (pos.y() > r.center().y() ? 1 : 0);
    }
    else {
        const QRect last = v->visualRect(v->model()->index(n - 1, 0));
        gap = (pos.y() > last.bottom()) ? n : 1;
    }
    return qBound(1, gap, n);
}

void ScopeHeader::showDropLine(int gap)
{
    /* A gap either side of the dragged row is no move, so it gets no marker. */
    if (gap == dragRow || gap == dragRow + 1) gap = -1;
    dropGap = gap;
    QWidget *vp = scopeCombo->view()->viewport();
    if (gap < 0) { if (dropLine) dropLine->hide(); return; }
    if (!dropLine || dropLine->parentWidget() != vp) {
        delete dropLine;
        dropLine = new QWidget(vp);
        dropLine->setAttribute(Qt::WA_TransparentForMouseEvents);
        dropLine->setStyleSheet("background: " + G::attentionColor.name() + ";");
    }
    QAbstractItemView *v = scopeCombo->view();
    const int n = scopeCombo->count();
    const int y = (gap < n) ? v->visualRect(v->model()->index(gap, 0)).top()
                            : v->visualRect(v->model()->index(n - 1, 0)).bottom() + 1;
    dropLine->setGeometry(0, qMax(0, y - 1), vp->width(), 2);
    dropLine->raise();
    dropLine->show();
}

void ScopeHeader::endPopupDrag()
{
    if (dragging && scopeCombo) scopeCombo->view()->viewport()->unsetCursor();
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
       picks set the text too). The owner validates the name ("Global" is reserved) and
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
       NO containment rail and NO panel separator: the bar and the editor below it are
       ONE BLOCK -- there is no list of scopes for a rail to pick the editor's owner out
       of, and a rule under the bar would cut the block in two. */
    if (!scopeBar || !scopeBar->isVisible()) return;
    QPainter p(this);
    const QRect r = scopeBar->geometry();
    QLinearGradient g(0, r.top(), 0, r.bottom());
    g.setColorAt(0, G::headerGradientTop);
    g.setColorAt(1, G::headerGradientBottom);
    p.fillRect(r, g);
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
    for (const ScopeRowInfo &r : rows) {
        names << r.name;
        enabledStates << r.enabled;
    }
    updateScopeBar();
}

void ScopeHeader::setRowDetail(QWidget *detail, int slot)
{
    if (slot < 0 || slot >= RowDetailSlotCount) return;
    if (rowDetail[slot] == detail) return;
    if (detailWrap[slot]) {
        /* Hand any previous detail back before the wrapper goes: re-parent it to
           rowsContainer, NOT nullptr -- a parentless QTreeView would briefly become a
           top-level window and flash on screen. */
        if (rowDetail[slot]) rowDetail[slot]->setParent(rowsContainer);
        delete detailWrap[slot];
        detailWrap[slot] = nullptr;
    }
    rowDetail[slot] = detail;
    if (!detail) return;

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
    /* Slot order IS layout order: MaskDetail (0) is bound before EditsDetail (1), and a
       re-bind reuses the position its predecessor held. */
    rowsLayout->insertWidget(qMin(slot, rowsLayout->count()), detailWrap[slot]);
    detailWrap[slot]->show();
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
    /* "Masks help", last item in the menu -- the same place each section band in the tree
       below carries its own help. */
    if (!menu) return;
    menu->addSeparator();
    connect(menu->addAction(tr("Masks help")), &QAction::triggered,
            this, [this]{ emit helpRequested(); });
}

void ScopeHeader::showScopeMenu()
{
    if (G::isLogger) G::log("ScopeHeader::showScopeMenu");

    /* The bar's [:] is the ONLY menu in the panel, so it carries BOTH the active scope's
       actions and the panel-wide ones ("Reset all edits"). Read the choice as an int code
       while the menu is alive, then fire everything on the next tick (a select refills
       the combo this menu hangs off -- must not happen inside its own click handler). */
    enum { AddMask = 1, Reset, Remove, Rename, NewScope, Duplicate };
    const int index = activeIndex;
    const QString name = names.value(index);
    const bool isGlobal = (index == 0);

    QMenu menu(this);
    menu.setToolTipsVisible(true);       // the disabled "Show masked areas only" says why
    if (isGlobal) {
        /* Global applies to the whole image: it has no mask, cannot be renamed and cannot
           be deleted, so its menu carries only what it can actually do. */
        menu.addAction(tr("New mask\tM"))->setData(NewScope);
        menu.addSeparator();
        menu.addAction(tr("Reset %1").arg(name))->setData(Reset);
    }
    else {
        QAction *aMask   = menu.addAction(tr("Modify %1 mask").arg(name) + "\t"
                         + QKeySequence("Alt+M").toString(QKeySequence::NativeText));
        aMask->setData(AddMask);
        menu.addSeparator();
        menu.addAction(tr("Reset %1").arg(name))->setData(Reset);
        menu.addAction(tr("Rename %1").arg(name))->setData(Rename);
        menu.addAction(tr("Duplicate %1").arg(name))->setData(Duplicate);
        menu.addSeparator();
        menu.addAction(tr("Delete %1").arg(name))->setData(Remove);
    }

    /* Global's "Show masked areas only", offered from every scope's menu: it is most use
       while a MASK scope is being worked, and it changes no selection. Its own connect,
       like "Reset all edits" below, so the per-scope dispatch ignores it. */
    menu.addSeparator();
    QAction *aMaskedOnly = menu.addAction(tr("Show masked areas only"));
    aMaskedOnly->setCheckable(true);
    aMaskedOnly->setChecked(maskedOnly);
    /* Needs at least one mask scope (names[0] is Global): with none there is nothing to
       show, so it is disabled and its tooltip says why. */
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

    QTimer::singleShot(0, this, [this, name, code]{
        emit scopeSelected(name);            // make this the active scope first
        /* The select can be REFUSED -- a submask still pending on the scope being left
           prompts, and "Cancel" keeps the old scope active (DevelopProperties re-asserts
           the rows, so currentScopeName reports the truth). Running the action anyway
           would apply it to the wrong scope: "Remove Mask 2" would remove Mask 1. */
        if (currentScopeName() != name) return;
        switch (code) {
            case AddMask:  emit addMaskRequested();     break;
            case Reset:    emit resetScopeRequested();  break;
            case Remove:   emit removeScopeRequested();  break;
            case Rename:   emit renameRequested();      break;
            case Duplicate: emit duplicateRequested();  break;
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
