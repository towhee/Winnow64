#include "Develop/Properties/maskpanel.h"
#include "Develop/Properties/maskeditor.h"
#include "Develop/editstack.h"          // MaskOp
#include "Main/dockwidget.h"        // BarBtn
#include "Main/global.h"

#include <QAction>
#include <QCursor>
#include <QLabel>
#include <QLinearGradient>
#include <QKeySequence>
#include <QMenu>
#include <QMouseEvent>
#include <QPainter>
#include <QPixmap>
#include <QPushButton>
#include <QApplication>
#include <QCursor>
#include <QHBoxLayout>
#include <QTimer>
#include <QVBoxLayout>

/*
    MaskPanel (see maskpanel.h): the active mask's editor, nested under its scope row --
    the submask list and the selected submask's settings. There is no commit button: a
    submask folds itself into the mask once its edits settle (see
    DevelopProperties::armMaskAutoCommit), so the panel is settings only.
*/

MaskPanel::MaskPanel(QWidget *parent) : QWidget(parent)
{
    if (G::isLogger) G::log("MaskPanel::MaskPanel");
    buildUi();
}

void MaskPanel::buildUi()
{
    QVBoxLayout *outer = new QVBoxLayout(this);
    outer->setContentsMargins(0, 0, 0, 0);
    outer->setSpacing(0);

    /* MASK-level settings (Feather, Edge, Halo, Opacity, Invert) come FIRST, directly
       under the Masks bar: they act on the whole mask, so they read as a property of the
       mask itself rather than of anything in the list, and they stay anchored under the
       bar instead of shuffling as the list grows. The "Submasks" band follows them and
       heads the list (since 2026-12-21; until then a "Mask" band sat above the sliders
       and headed both). */
    buildMaskLevel(outer);

    /* Settings for the submask picked in the Submasks band's drop-down. Wrapped so the
       whole block hides when nothing is selected (the band alone is then the end of the
       panel). */
    attrWrap = new QWidget(this);
    /* Translucent, like levelWrap above: under the app stylesheet a plain QWidget fills
       its background opaquely, which would cover the panel's content background
       (G::panelContentBg, painted in paintEvent) with a dark slab. */
    attrWrap->setAttribute(Qt::WA_TranslucentBackground);
    QVBoxLayout *bl = new QVBoxLayout(attrWrap);
    bl->setContentsMargins(0, 2, 0, 6);
    bl->setSpacing(4);
    outer->addWidget(attrWrap);

    /* The block's first row: the scope line, and the selected tool's [?] at the right.
       A panel's [?] sits directly UNDER the rightmost button of its header -- here the
       submask row's [:] -- so this row runs to G::headerBtnRightInset like that row,
       while everything below it keeps the 10 px inset the settings have always had. */
    scopeRow = new QWidget(attrWrap);
    scopeRow->setAttribute(Qt::WA_TranslucentBackground);
    QHBoxLayout *sr = new QHBoxLayout(scopeRow);
    sr->setContentsMargins(0, 0, G::headerBtnRightInset, 0);
    sr->setSpacing(G::headerBtnGap);
    bl->addWidget(scopeRow);

    QVBoxLayout *body = new QVBoxLayout;
    body->setContentsMargins(0, 0, 10, 0);
    body->setSpacing(4);
    bl->addLayout(body);

    /* Header row: what a change to the settings below will AFFECT. A brush's attributes
       are baked per stroke, so the same slider reaches the submask's strokes when it is
       SELECTED, the next stroke while one is being ADDED, and the last stroke when Shift
       is held there -- with no way to tell which, and a slider that silently does nothing
       reads as broken. DevelopProperties keeps the text current, Shift included. */
    scopeLabel = new QLabel(attrWrap);
    scopeLabel->setWordWrap(true);
    /* Lined up with the submask settings' captions below it (see maskEditor). */
    scopeLabel->setContentsMargins(submaskSettingsIndent(), 2, 0, 2);
    scopeLabel->setStyleSheet(G::labelCss(G::disabledColor,
                                          qMax(7, G::strFontSize.toInt() - 1)));
    sr->addWidget(scopeLabel, 1);       // shown or hidden with its row (syncScopeRow)

    toolHelpBtn = new BarBtn();
    toolHelpBtn->setIcon(":/images/icon16/questionmark.png", G::iconOpacity);
    toolHelpBtn->setIconSize(QSize(16, 16));
    toolHelpBtn->setVisible(false);
    connect(toolHelpBtn, &BarBtn::clicked, this, &MaskPanel::toolHelpRequested);
    sr->addWidget(toolHelpBtn, 0, Qt::AlignTop);
    scopeRow->setVisible(false);

    /* A tool's own state, in words, where its settings are: the Segmenter's "Finding
       objects... 45%", how to use it once the objects are found, or why it cannot run
       (model not downloaded). Same dim style and indent as the scope line above. */
    toolNote = new QLabel(attrWrap);
    toolNote->setWordWrap(true);
    toolNote->setContentsMargins(submaskSettingsIndent(), 2, 0, 2);
    toolNote->setStyleSheet(G::labelCss(G::disabledColor,
                                        qMax(7, G::strFontSize.toInt() - 1)));
    toolNote->setVisible(false);
    body->addWidget(toolNote);

    /* The tool's settings render here (Size/Feather/etc.), identical to the main tree.
       DevelopProperties populates + wires it. Full left margin (0) so its own caption
       column lines up with the tree below. */
    maskEditor = new MaskEditor(attrWrap);
    /* Under the Submasks band as the mask-level rows are under theirs: half a step in
       from the band's arrow. Indentation moves the caption column only -- the sliders
       stay put. */
    maskEditor->setIndentation(submaskSettingsIndent());
    body->addWidget(maskEditor);

    /* No button row under the settings for most tools. A submask used to need one to
       fold it into the mask, but nothing was ever buffered for it to flush -- every edit
       is written into the component and rendered as it is made -- so the submask now
       lands by itself a couple of seconds after the last edit
       (DevelopProperties::armMaskAutoCommit). Return finishes it early, Esc discards one
       that has not landed yet, and a landed submask is removed from its row's [:] menu.

       The exception is the Object submask, whose perimeter strokes ARE buffered: they
       wait in ImageView until Build Mask hands them to SAM (each build is a ~1 s model
       run, so it does not fire on every stroke). Its row mirrors the Replace panel's
       Fill / Inpaint: [Build Mask (Return)] as the default, [Cancel (Esc)] beside it.
       Return/Esc reach it wherever the focus is (MW::developShortcutIntercept ->
       ImageView::objectToolKey). */
    objBtns = new QWidget(attrWrap);
    objBtns->setAttribute(Qt::WA_TranslucentBackground);
    QVBoxLayout *ov = new QVBoxLayout(objBtns);
    const int objInset = submaskSettingsIndent();
    ov->setContentsMargins(objInset, 4, 0, 0);
    ov->setSpacing(4);
    objNote = new QLabel(objBtns);
    objNote->setWordWrap(true);
    objNote->setStyleSheet(G::labelCss(G::disabledColor,
                                       qMax(7, G::strFontSize.toInt() - 1)));
    ov->addWidget(objNote);
    QWidget *objRow = new QWidget(objBtns);
    objRow->setAttribute(Qt::WA_TranslucentBackground);
    QHBoxLayout *orow = new QHBoxLayout(objRow);
    orow->setContentsMargins(0, 0, 0, 0);
    orow->setSpacing(8);
    /* As the Replace panel's buttons: transparent on the lifted background, and
       min-width: 0 so the global 100 px button minimum does not floor the dock. */
    const QString btnCss =
        "QPushButton { background: transparent; min-width: 0; padding: 2px 12px; }"
        "QPushButton:hover { background: " + G::groupSeparatorColor.name() + "; }";
#ifdef Q_OS_MAC
    const QString enterKey = tr("Return");
#else
    const QString enterKey = tr("Enter");
#endif
    buildBtn = new QPushButton(tr("Build Mask (%1)").arg(enterKey), objRow);
    buildBtn->setStyleSheet(btnCss
        + "QPushButton:focus { border: 1px solid " + G::appleBlue.name() + "; }");
    buildBtn->setAutoDefault(true);     // Return on the focused button clicks it
    connect(buildBtn, &QPushButton::clicked, this, &MaskPanel::buildObjectRequested);
    objCancelBtn = new QPushButton(tr("Cancel (Esc)"), objRow);
    objCancelBtn->setStyleSheet(btnCss);
    connect(objCancelBtn, &QPushButton::clicked, this, &MaskPanel::cancelObjectRequested);
    orow->addWidget(buildBtn);
    orow->addWidget(objCancelBtn);
    orow->addStretch(1);
    ov->addWidget(objRow);
    body->addWidget(objBtns);
    objBtns->setVisible(false);
    setObjectPending(false, false, false);

    /* The overlay's APPEARANCE (color + grayscale background) is not edited here
       either: it belongs to the veil, not to a submask, and lives on the Develop action
       row's tint button (left-click toggles the veil, right-click picks the color /
       flips grayscale). The palette itself still lives with this class --
       overlayColors(). */

    setSizePolicy(QSizePolicy::Preferred, QSizePolicy::Fixed);

    /* See syncHovered / eventFilter for why this is application-wide rather than this
       widget's own enterEvent/leaveEvent. */
    if (qApp) qApp->installEventFilter(this);
}

void MaskPanel::setTintButton(QWidget *btn)
{
/*
    Adopt the mask-overlay tint swatch onto the "Mask attributes" band, at its right-hand end
    beside the band's [:].

    MW still owns it -- it builds it, wires "O" and the right-click color/grayscale
    menu, and repaints the swatch -- because the veil's visibility and color are
    application state, not the panel's. This only decides WHERE it sits, which is the
    panel's business: the swatch tints THIS mask, and it used to sit in the Develop
    action row at the top of the dock, among the Scope / Transform / Spot buttons, with
    nothing around it to say what it acted on.

    Consequence worth knowing: the panel hides on the Global scope (syncMaskPanel), so
    there -- where there is no mask and the swatch's own answer was a popup saying so --
    the swatch is simply not there. On an EMPTY mask the Mask attributes band is hidden
    too (there is nothing for the veil to show), and with it the swatch.
*/
    if (!btn || !attrBandLayout || attrTintSlot < 0) return;
    attrBandLayout->insertWidget(attrTintSlot, btn);
    attrBandLayout->insertSpacing(attrTintSlot + 1, G::headerBtnGap);
    /* The band toggles collapse on a click, but its eventFilter only watches attrBand
       itself, so a click on this child reaches the button. */
}

void MaskPanel::syncHovered()
{
    const bool now = isVisible()
                  && rect().contains(mapFromGlobal(QCursor::pos()));
    if (now == hovered) return;
    hovered = now;
    emit hoverChanged(hovered);
}

void MaskPanel::hideEvent(QHideEvent *e)
{
    /* The panel going away is a Leave that never arrives: the scope switched, the image
       changed, or the mask was deleted out from under the cursor. Without this the veil
       would stay engaged on a panel that is no longer on screen. */
    QWidget::hideEvent(e);
    syncHovered();
}

/*
    The "Mask attributes" band and its rows, then the "Submasks" band under them.

    The mask-level rows act on the active mask as a whole, so their band sits directly
    under the Masks bar, as its child. It carries the overlay tint swatch (the veil shows
    the whole mask) and a [:] for the rows' reset. The "Submasks" band below heads the list -- its
    [+] [-] [n] add a submask, its arrow folds the rows and the selected submask's
    settings, and its [:] acts on the selected submask. Edge appears twice in this panel, once
    for the folded mask (above the band) and once inside a submask's settings (below it),
    so the band is also what tells the two apart.
*/
/* A section band like the tree's: one tree row high, its content centred less
   G::headerCaptionTrim at the bottom (PropertyDelegate's r4), so its caption lines up with
   the "Basic" / "Color" headers. It is folded away by the Masks bar's own arrow, so it
   starts G::subHeaderIndent in from that bar's arrow -- reading as its child. The bar
   itself clears the panel edge by G::headerLeftInset, which every header here adds.
   Translucent: paintEvent draws the gradient on the PANEL. A click on the band toggles
   its collapse (eventFilter). */
QWidget *MaskPanel::makeBand(QWidget *parent, BarBtn *&collapseBtn, QLabel *&title,
                             const QString &caption, const QString &collapseTip,
                             const QString &titleTip, QHBoxLayout *&hb, bool withCombo)
{
    QWidget *band = new QWidget(parent);
    band->setAttribute(Qt::WA_TranslucentBackground);
    band->setCursor(Qt::PointingHandCursor);
    band->installEventFilter(this);
    hb = new QHBoxLayout(band);
    if (withCombo) {
        /* A band carrying a combo is sized like the Masks bar (ScopeHeader::
           buildScopeBar): as tall as the combo, with the extra height ALL at the bottom
           (0 / 6) so its arrow and caption sit as far from the band's top as every
           other band's do. */
        hb->setContentsMargins(G::headerLeftInset + G::subHeaderIndent, 0,
                               G::headerBtnRightInset, 6);
    }
    else {
        band->setFixedHeight(G::propertyRowHeight());
        hb->setContentsMargins(G::headerLeftInset + G::subHeaderIndent, 0,
                               G::headerBtnRightInset, G::headerCaptionTrim);
    }
    hb->setSpacing(0);

    collapseBtn = new BarBtn();
    collapseBtn->setToolTip(collapseTip);
    collapseBtn->setIconSize(QSize(9, 9));
    collapseBtn->setFixedSize(9, 16);
    collapseBtn->setStyleSheet("QToolButton { border: none; padding: 0;"
                               " background: transparent; }");

    title = new QLabel(caption, band);
    title->setToolTip(titleTip);
    title->setStyleSheet(G::labelCss(G::scopeSubheaderColor, G::strFontSize.toInt()));

    const Qt::Alignment vc = Qt::AlignVCenter;
    hb->addWidget(collapseBtn, 0, vc);
    hb->addSpacing(G::decorationTitleGap);
    hb->addWidget(title, 0, vc);
    if (!withCombo) hb->addStretch(1);     // a combo band puts its combo here instead
    return band;
}

void MaskPanel::buildMaskLevel(QVBoxLayout *outer)
{
    /* "Mask attributes" band: arrow + caption + tint swatch + [:]. Shown only while the
       mask has a submask (syncLevelVisible): with none there is nothing to reshape and
       nothing for the veil to show. */
    attrBandWrap = new QWidget(this);
    attrBandWrap->setAttribute(Qt::WA_TranslucentBackground);
    QVBoxLayout *aw = new QVBoxLayout(attrBandWrap);
    aw->setContentsMargins(0, 4, 0, 0);        // 4 px clear of the Masks bar
    aw->setSpacing(0);
    QHBoxLayout *ahb = nullptr;
    attrBand = makeBand(attrBandWrap, attrCollapseBtn, attrTitle, tr("Mask attributes"),
                        "Hide or show the settings for the whole mask",
                        "Settings for the whole mask: all its submasks combined", ahb);
    connect(attrCollapseBtn, &BarBtn::clicked, this, [this]{ toggleAttrCollapsed(); });
    attrMenuBtn = new BarBtn();
    attrMenuBtn->setToolTip("Mask attribute actions");
    attrMenuBtn->setIcon(":/images/icon16/ellipsis_vertical.png", G::iconOpacity);
    attrMenuBtn->setIconSize(QSize(16, 16));
    connect(attrMenuBtn, &BarBtn::clicked, this, [this]{ showAttrMenu(); });
    /* The overlay tint swatch is inserted HERE by setTintButton, ahead of the band's
       [:]. See setTintButton for why it lives on this band. */
    attrTintSlot = ahb->count();
    ahb->addWidget(attrMenuBtn);
    attrBandLayout = ahb;
    aw->addWidget(attrBand);
    attrBandWrap->setVisible(false);
    outer->addWidget(attrBandWrap);

    /* The mask-level rows themselves, under their band. Spaced like a tree section
       (DevelopProperties::addHeader): half a group divider under the band, so Feather
       sits below it as Profile sits below Basic's band, and the same again under the last
       row, clear of the Submasks band. */
    levelBody = new QWidget(this);
    levelBody->setAttribute(Qt::WA_TranslucentBackground);
    QVBoxLayout *bl = new QVBoxLayout(levelBody);
    bl->setContentsMargins(0, G::groupSeparatorHeight / 2, 10, G::groupSeparatorHeight / 2);
    bl->setSpacing(0);
    maskLevelEditor = new MaskEditor(levelBody);
    /* Caption indent: half an indent step in from the section bands' arrows
       (G::headerLeftInset + G::subHeaderIndent), the way the tree's rows sit under their
       section header. Set as the tree's indentation, which moves the CAPTION column only:
       the value column starts at the caption column's width, so the sliders and amounts
       do not move (they stay aligned with the tree's). */
    maskLevelEditor->setIndentation(G::headerLeftInset + G::subHeaderIndent
                                    + G::subHeaderIndent / 2);
    bl->addWidget(maskLevelEditor);
    levelBody->setVisible(false);              // no submasks yet: nothing to reshape
    outer->addWidget(levelBody);

    levelWrap = new QWidget(this);
    /* Translucent: paintEvent draws the header gradient on the PANEL, and under the app
       stylesheet a plain QWidget fills its background opaquely and would cover it. */
    levelWrap->setAttribute(Qt::WA_TranslucentBackground);
    QVBoxLayout *lw = new QVBoxLayout(levelWrap);
    lw->setContentsMargins(0, 4, 0, 0);        // syncLevelVisible: 4 px clear of the bar
    lw->setSpacing(0);

    /* "Submasks" band, laid out like the Masks bar above it:
       arrow + "Submasks: n" + [drop-down] + [+] [-] [n] + [eye] + [:].
       The drop-down lists the submasks and opens the picked one; the eye and the [:]'s
       lower half act on it. The arrow folds the open submask's settings. */
    QHBoxLayout *hb = nullptr;
    levelBand = makeBand(levelWrap, levelCollapseBtn, levelTitle, tr("Submasks"),
                         "Hide or show the selected submask's settings",
                         "The submasks this mask is built from, combined in list order",
                         hb, true);
    connect(levelCollapseBtn, &BarBtn::clicked, this, [this]{ toggleLevelCollapsed(); });
    const Qt::Alignment vc = Qt::AlignVCenter;

    /* ": n" -- how many submasks the mask has, in the glyph grey the Masks bar's count
       uses. Refilled by syncBandFromList. */
    levelCountLabel = new QLabel(levelBand);
    levelCountLabel->setStyleSheet(
        "QLabel { color: rgba(" + QString::number(G::glyphColor.red()) + ", "
        + QString::number(G::glyphColor.green()) + ", "
        + QString::number(G::glyphColor.blue()) + ", "
        + QString::number(G::iconOpacity) + ");"
        " background: transparent; font-size: " + G::strFontSize + "pt; }");
    levelCountLabel->setToolTip("Submasks in this mask");
    hb->addWidget(levelCountLabel, 0, vc);
    /* Two characters of clear space before the combo, as on the Masks bar. */
    hb->addSpacing(levelTitle->fontMetrics().averageCharWidth() * 2);

    /* The submasks drop-down (SubmaskList). Not editable: submasks are named by their
       tool. */
    submaskList = new SubmaskList(levelBand);
    hb->addWidget(submaskList, 1, vc);
    connect(submaskList, &SubmaskList::submasksChanged, this, [this]{ syncBandFromList(); });
    hb->addSpacing(G::headerBtnGap);
    /* One button width of clear space before the buttons, as on the Masks bar. */
    hb->addSpacing(16);
    /* [+] [-] [n] add a submask that adds to, cuts out of or intersects the mask -- the
       primary actions, so they are on the band rather than only in the menu. Each pops
       the mask tools menu; the button is the op, so the menu only asks for the tool.
       Their glyphs are SubmaskList::opIcon, the same ones the submask rows wear, so the
       op picked here is recognisable on the row afterwards. [-] and [n] need a mask to
       act on: showMaskLevel enables them once there is a submask. */
    auto opBtn = [this](int op) {
        BarBtn *b = new BarBtn();
        b->setIcon(SubmaskList::opIcon(op));
        b->setIconSize(QSize(16, 16));
        connect(b, &BarBtn::clicked, this, [this, op]{
            QTimer::singleShot(0, this, [this, op]{ emit addSubmaskRequested(op); });
        });
        return b;
    };
    levelAddBtn       = opBtn(int(MaskOp::Add));
    levelAddBtn->setToolTip("New submask: add to this mask  ("
                           + QKeySequence("Alt+M").toString(QKeySequence::NativeText) + ")");
    levelSubtractBtn  = opBtn(int(MaskOp::Subtract));
    levelIntersectBtn = opBtn(int(MaskOp::Intersect));
    syncOpButtons();

    /* The selected submask's eye: show or hide its contribution (MaskComponent::
       enabled) -- a one-click A/B of what it is doing. */
    levelEyeBtn = new BarBtn();
    levelEyeBtn->setIcon(":/images/icon16/eye.png", G::iconOpacity);
    levelEyeBtn->setIconSize(QSize(16, 16));
    connect(levelEyeBtn, &BarBtn::clicked, this, [this]{
        if (submaskList) submaskList->toggleSelectedEnabled();
    });

    levelMenuBtn = new BarBtn();
    levelMenuBtn->setToolTip("Submask actions");
    levelMenuBtn->setIcon(":/images/icon16/ellipsis_vertical.png", G::iconOpacity);
    levelMenuBtn->setIconSize(QSize(16, 16));
    connect(levelMenuBtn, &BarBtn::clicked, this, [this]{ showLevelMenu(); });

    hb->addWidget(levelAddBtn, 0, vc);
    hb->addSpacing(G::headerBtnGap);
    hb->addWidget(levelSubtractBtn, 0, vc);
    hb->addSpacing(G::headerBtnGap);
    hb->addWidget(levelIntersectBtn, 0, vc);
    hb->addSpacing(G::headerBtnGap);
    hb->addWidget(levelEyeBtn, 0, vc);
    hb->addSpacing(G::headerBtnGap);
    hb->addWidget(levelMenuBtn, 0, vc);
    lw->addWidget(levelBand);
    syncBandFromList();

    outer->addWidget(levelWrap);
    updateLevelCollapseIcon();
    updateAttrCollapseIcon();
}

void MaskPanel::paintEvent(QPaintEvent *)
{
    /* Header gradient behind the "Submasks" band, drawn by the PANEL (the band itself is
       translucent). mapTo, not geometry(): the band is a grandchild here. */
    QPainter p(this);
    /* Subpanel content background (G::panelContentBg) for the WHOLE panel -- the Mask
       block, the submask rows and the submask details alike. */
    p.fillRect(rect(), G::panelContentBg);
    auto paintBand = [&](QWidget *band) {
        if (!band || !band->isVisibleTo(this)) return;
        const QRect r(band->mapTo(this, QPoint(0, 0)), band->size());
        QLinearGradient g(0, r.top(), 0, r.bottom());
        g.setColorAt(0, G::headerGradientTop);
        g.setColorAt(1, G::headerGradientBottom);
        p.fillRect(r, g);
    };
    paintBand(attrBand);
    paintBand(levelBand);
}

bool MaskPanel::eventFilter(QObject *watched, QEvent *event)
{
    /* HOVER, from the application-wide filter installed in buildUi: any Enter or Leave
       anywhere is a chance for the cursor to have crossed this panel's boundary,
       children included. Answered from the cursor position rather than from the event's
       receiver, so a rebuilt submask row cannot leave the state stale. Checked first and
       cheaply -- this filter sees every Enter/Leave in the app -- and never consumed. */
    if (event->type() == QEvent::Enter || event->type() == QEvent::Leave) {
        syncHovered();
        return QWidget::eventFilter(watched, event);
    }
    /* A click anywhere on the band (arrow or caption) toggles collapse. DblClick is
       included because Qt sends it INSTEAD of the second press, which would otherwise
       leave the section in the opposite state (same reason SubmaskList does). */
    if ((event->type() == QEvent::MouseButtonPress ||
         event->type() == QEvent::MouseButtonDblClick) && watched == levelBand) {
        QMouseEvent *me = static_cast<QMouseEvent *>(event);
        if (me->button() == Qt::LeftButton) { toggleLevelCollapsed(); return true; }
    }
    if ((event->type() == QEvent::MouseButtonPress ||
         event->type() == QEvent::MouseButtonDblClick) && watched == attrBand) {
        QMouseEvent *me = static_cast<QMouseEvent *>(event);
        if (me->button() == Qt::LeftButton) { toggleAttrCollapsed(); return true; }
    }
    return QWidget::eventFilter(watched, event);
}

void MaskPanel::toggleLevelCollapsed()
{
    /* The arrow is open exactly while a submask's settings show. Closing it folds them,
       and DevelopProperties::onMaskFolded closes the submask with them (its canvas
       handles go too). With nothing open there is nothing to unfold, so the arrow does
       what the user is after -- it drops the list down to pick a submask from. */
    if (attrShown && !levelCollapsed) {
        levelCollapsed = true;
        syncLevelVisible();
        emit maskFoldedChanged(true);
        return;
    }
    levelCollapsed = false;
    syncLevelVisible();
    if (submaskList) submaskList->showPopup();
}

void MaskPanel::toggleAttrCollapsed()
{
    /* View state only, like the Submasks band's: the rows keep their values. */
    attrCollapsed = !attrCollapsed;
    syncLevelVisible();
    updateAttrCollapseIcon();
}

void MaskPanel::updateAttrCollapseIcon()
{
    if (!attrCollapseBtn) return;
    const QString path = attrCollapsed ? ":/images/branch-closed-winnow.png"
                                       : ":/images/branch-open-winnow.png";
    attrCollapseBtn->setIcon(QIcon(QPixmap(path)));
}

void MaskPanel::showAttrMenu()
{
    if (G::isLogger) G::log("MaskPanel::showAttrMenu");
    QMenu menu(this);
    /* Feather, Edge and Halo back to 0, Opacity to 100 (Invert is left alone). */
    QAction *aReset = menu.addAction(tr("Reset attributes"));
    /* Last item, as on every band in the Develop dock. The mask attributes are
       documented on the submasks page, which is the mask's page. */
    menu.addSeparator();
    QAction *aHelp = menu.addAction(tr("Mask help"));

    QAction *chosen = menu.exec(QCursor::pos());
    if (!chosen) return;
    /* Deferred: the handlers rebuild this panel's rows from under the click. */
    if (chosen == aReset)
        QTimer::singleShot(0, this, [this]{ emit resetMaskLevelRequested(); });
    else if (chosen == aHelp)
        QTimer::singleShot(0, this, [this]{ emit helpRequested(); });
}

void MaskPanel::updateLevelCollapseIcon()
{
    if (!levelCollapseBtn) return;
    const bool open = !levelCollapsed && attrShown;
    const QString path = open ? ":/images/branch-open-winnow.png"
                              : ":/images/branch-closed-winnow.png";
    levelCollapseBtn->setIcon(QIcon(QPixmap(path)));
}

void MaskPanel::showLevelMenu()
{
    if (G::isLogger) G::log("MaskPanel::showLevelMenu");
    QMenu menu(this);
    QAction *aAdd = menu.addAction(tr("New submask") + "\t"
                                   + QKeySequence("Alt+M").toString(QKeySequence::NativeText));
    /* The selected submask's own actions (op, invert, move, duplicate, delete): they used
       to be on its row's [:]. None with no submask open. */
    if (submaskList && submaskList->selected() >= 0)
        submaskList->addSelectedActions(&menu);
    menu.addSeparator();
    QAction *aResetAll = menu.addAction(tr("Reset all edits"));   // panel-wide, every menu
    /* Last item, as on every band in the Develop dock. Edge and Halo are documented on
       the submask page, which is the mask's page. */
    menu.addSeparator();
    QAction *aHelp = menu.addAction(tr("Submasks help"));

    QAction *chosen = menu.exec(QCursor::pos());
    if (!chosen) return;
    /* Deferred: the handlers refill this panel from under the click. */
    if (submaskList && submaskList->runSelectedAction(chosen->data())) return;
    if (chosen == aAdd)
        QTimer::singleShot(0, this, [this]{ emit addSubmaskRequested(int(MaskOp::Add)); });
    else if (chosen == aResetAll)
        QTimer::singleShot(0, this, [this]{ emit resetAllEditsRequested(); });
    else if (chosen == aHelp)
        QTimer::singleShot(0, this, [this]{ emit helpRequested(); });
}

const QVector<QColor> &MaskPanel::overlayColors()
{
    /* The overlay speaks ONE color and this is the choice: red first (the default),
       then colors far enough apart in hue to survive most subjects, ending in white
       for dark ones. Shared with the Mask attributes band tint swatch's context menu. */
    static const QVector<QColor> colors = {
        QColor(220, 40, 40),   QColor(70, 200, 90),  QColor(60, 150, 255),
        QColor(240, 200, 40),  QColor(225, 70, 210), QColor(240, 240, 240)};
    return colors;
}

const QStringList &MaskPanel::overlayColorNames()
{
    static const QStringList names = {
        tr("Red"), tr("Green"), tr("Blue"), tr("Yellow"), tr("Magenta"), tr("White")};
    return names;
}

void MaskPanel::setPendingOp(int op)
{
    /* Modifiers are inert on the first submask -- there is nothing to subtract from or
       intersect with an empty mask -- and on a submask that has already landed, whose op
       is changed from the Submasks band's [:]. */
    if (editingExisting) return;
    if (firstMask) op = 0;
    if (op == pendingOp) return;
    pendingOp = op;
}

void MaskPanel::setEditingExisting(bool existing)
{
    editingExisting = existing;
    if (existing) pendingOp = 0;
}

void MaskPanel::showAttributes(bool show)
{
    attrShown = show;
    /* Opening a submask (picked in the drop-down) unfolds the band: the pick is the user
       asking for its settings. No maskFoldedChanged -- that signal closes the open
       submask, which is the one just opened. */
    if (show && levelCollapsed) levelCollapsed = false;
    syncAttrVisible();
}

void MaskPanel::showMaskLevel(bool show)
{
    levelShown = show;
    syncLevelVisible();
    syncOpButtons();
}

void MaskPanel::syncOpButtons()
{
    /* Subtract and Intersect combine with the mask so far, so an empty mask has nothing
       for them to act on. Disabled with the reason in the tooltip rather than hidden:
       the user should see the two ops exist and learn what unlocks them. */
    if (!levelSubtractBtn || !levelIntersectBtn) return;
    levelSubtractBtn->setEnabled(levelShown);
    levelIntersectBtn->setEnabled(levelShown);
    const QString need = levelShown ? QString()
                       : QString("\n(Add a submask first: there is no mask yet to ");
    /* One wording for all three: "New submask: <op> this mask". */
    levelSubtractBtn->setToolTip("New submask: subtract from this mask" +
                                 (levelShown ? QString() : need + "cut from.)"));
    levelIntersectBtn->setToolTip("New submask: intersect with this mask" +
                                  (levelShown ? QString() : need + "overlap.)"));
}

void MaskPanel::syncLevelVisible()
{
    /* Two bands, each folding only what is under it: "Mask attributes" folds the
       mask-level rows, "Submasks" folds the submask rows and the selected submask's
       settings.

       The Submasks band always shows -- its [+] is how the first submask gets made. The
       Mask attributes band and its rows need a submask (levelShown): with none there is
       nothing to reshape. With them up, the Submasks band stacks under them with no
       extra clearance (the rows' bottom margin, or flush on a folded band, as the tree's
       bands stack); alone, it keeps 4 px clear of the Masks bar. */
    if (!levelWrap) return;
    if (attrBandWrap) attrBandWrap->setVisible(levelShown);
    if (levelBody) levelBody->setVisible(levelShown && !attrCollapsed);
    if (levelWrap->layout())
        levelWrap->layout()->setContentsMargins(0, levelShown ? 0 : 4, 0, 0);
    syncAttrVisible();              // the settings block folds with everything else
    update();                       // the band moved: repaint its gradient
}

/* True while the "Submasks" band's arrow is closed: the selected submask's settings are
   folded away. */
bool MaskPanel::maskFolded() const
{
    return levelCollapsed;
}

void MaskPanel::syncAttrVisible()
{
    /* The settings block is the open submask's, under the Submasks band; a folded band
       takes it down. With none showing, the panel ends in the band, which stacks flush on
       the next one (Basic) like every other band. */
    if (!attrWrap) return;
    attrWrap->setVisible(attrShown && !maskFolded());
    updateLevelCollapseIcon();      // the arrow says whether settings are showing
}

int MaskPanel::submaskSettingsIndent()
{
    /* Half an indent step in from the Submasks band's arrow, as the mask-level rows sit
       under the Mask attributes band. */
    return G::headerLeftInset + G::subHeaderIndent + G::subHeaderIndent / 2;
}

void MaskPanel::syncBandFromList()
{
    /* The band's count and eye follow the drop-down: the eye shows the SELECTED
       submask's state and is disabled, with the reason, while none is open. */
    if (!submaskList) return;
    if (levelCountLabel)
        levelCountLabel->setText(": " + QString::number(submaskList->count()));
    if (!levelEyeBtn) return;
    const SubmaskRowInfo *r = submaskList->selectedInfo();
    levelEyeBtn->setEnabled(r != nullptr);
    levelEyeBtn->setIcon(!r || r->enabled ? ":/images/icon16/eye.png"
                                          : ":/images/icon16/eye_off.png", G::iconOpacity);
    levelEyeBtn->setToolTip(r ? tr("Show or hide this submask's contribution to the mask")
                              : tr("Show or hide the selected submask\n"
                                   "(Choose a submask in the list first.)"));
}

void MaskPanel::setAttributeScope(const QString &text)
{
    if (!scopeLabel) return;
    if (scopeLabel->text() == text) return;      // called on every Shift press/release
    scopeLabel->setText(text);
    syncScopeRow();
}

void MaskPanel::setToolHelp(const QString &tip)
{
    if (!toolHelpBtn) return;
    toolHelpBtn->setToolTip(tip);
    toolHelpBtn->setVisible(!tip.isEmpty());
    syncScopeRow();
}

void MaskPanel::syncScopeRow()
{
    /* Up when either half has something to show; with only the [?] the label still
       takes the row's width, so the button stays at the right edge. */
    if (!scopeRow) return;
    scopeRow->setVisible(!scopeLabel->text().isEmpty() || !toolHelpBtn->toolTip().isEmpty());
}

void MaskPanel::setToolNote(const QString &text)
{
    if (!toolNote) return;
    if (toolNote->text() == text) return;       // the Segmenter's progress ticks it
    toolNote->setText(text);
    toolNote->setVisible(!text.isEmpty());
}

void MaskPanel::setObjectTool(bool on)
{
    if (!objBtns || objBtns->isVisibleTo(attrWrap) == on) return;
    objBtns->setVisible(on);
}

void MaskPanel::setObjectPending(bool pending, bool canBuild, bool hasStrokes)
{
    if (!buildBtn) return;
    const bool wasEnabled = buildBtn->isEnabled();
    objPending = pending;
    buildBtn->setEnabled(canBuild);
    /* Greyed with the reason in its place (the note), never a popup after the fact. */
#ifdef Q_OS_MAC
    const QString eraseKey = tr("Opt");
#else
    const QString eraseKey = tr("Alt");
#endif
    QString note;
    if (pending && canBuild && !hasStrokes)
        note = tr("Every stroke is erased: Build Mask empties the submask.");
    else if (pending && canBuild)
        note = tr("The outline is closed (green). Build Mask finds the object's edge "
                  "inside it.");
    else if (pending)
        note = tr("The outline is still open (amber): paint until it closes around "
                  "the object, then Build Mask.");
    else if (hasStrokes)
        note = tr("Built. Paint more strokes (%1 erases) to change the outline, then "
                  "Build Mask again.").arg(eraseKey);
    else
        note = tr("Paint around the object's edge in as many strokes as you need "
                  "(%1 erases), then Build Mask.").arg(eraseKey);
    objNote->setText(note);
    buildBtn->setToolTip(canBuild
        ? tr("Build the mask from the traced outline  (Return or Enter)")
        : pending ? tr("Close the outline around the object first")
                  : tr("Paint around the object first"));
    objCancelBtn->setToolTip(pending
        ? tr("Remove the strokes painted since the last Build Mask  (Esc)")
        : tr("Close the Object submask, discarding it if it was never built  (Esc)"));
    /* Build becomes the default action the moment it can run, as Replace does. */
    if (canBuild && !wasEnabled && objBtns->isVisibleTo(this) && isVisible())
        buildBtn->setFocus(Qt::OtherFocusReason);
}

void MaskPanel::beginPending(bool first)
{
    firstMask = first;
    editingExisting = false;
    pendingOp = 0;                  // every submask opens as Add
    /* A new submask is being built: unfold the mask, or its row and settings would be
       invisible (M adds one without touching the band). No maskFoldedChanged: that
       signal closes the open submask, which is the one being built. */
    if (levelCollapsed) {
        levelCollapsed = false;
        updateLevelCollapseIcon();
        syncLevelVisible();
    }
    showAttributes(true);
    setVisible(true);
}
