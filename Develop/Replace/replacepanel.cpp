#include "Develop/Replace/replacepanel.h"
#include "Develop/fillspot.h"
#include "Develop/Properties/finishrow.h"
#include "Main/dockwidget.h"        // BarBtn
#include "Main/global.h"
#include "PropertyEditor/propertywidgets.h"   // Slider
#include "Utilities/gradientheader.h"

#include <QLabel>
#include <QPushButton>
#include <QGridLayout>
#include <QHBoxLayout>
#include <QVBoxLayout>
#include <QPainter>
#include <cmath>

ReplacePanel::ReplacePanel(QWidget *parent)
    : QWidget(parent)
{
    if (G::isLogger) G::log("ReplacePanel::ReplacePanel");
    buildUi();
}

QString ReplacePanel::modeName(int mode)
{
    switch (mode) {
    case FillSpotGeom::Heal:   return tr("Heal");
    case FillSpotGeom::Clone:  return tr("Clone");
    case FillSpotGeom::Fill:   return tr("Fill");
    case FillSpotGeom::Object: return tr("Inpaint");
    default:                   return tr("Spot");
    }
}

QString ReplacePanel::modeHint(int mode)
{
    switch (mode) {
    case FillSpotGeom::Heal:
        return tr("Brush over a flaw: a source area's texture is blended into the "
                  "surrounding tone. Drag the source pin to choose another source.");
    case FillSpotGeom::Clone:
        return tr("Brush over an area to cover it with an exact copy of a source area. "
                  "Drag the source pin to choose another source.");
    case FillSpotGeom::Fill:
        return tr("Paint over something thin or scattered -- a wire, a twig, a leash -- "
                  "to fill it from its surroundings.");
    case FillSpotGeom::Object:
        return tr("Paint over an object, with a little margin, to remove it with a "
                  "regenerative (AI) fill.");
    default:
        return tr("Click a blemish: it is healed from a nearby source picked for you.");
    }
}

/* The Size slider's log ramp: kSizeSteps positions from kSizeMin to kSizeMax % of the
   long edge. Log, because a spot is usually 0.2 - 3 % and a linear 0..100 track would
   squeeze that into its first few pixels. ImageView clamps the low end further
   (spotSizeMin, ~3 px). */
static constexpr double kSizeMin   = 0.02;
static constexpr double kSizeMax   = 100.0;
static constexpr int    kSizeSteps = 1000;

double ReplacePanel::sizeFromPos(int pos)
{
    const double t = double(pos) / kSizeSteps;
    return std::exp(std::log(kSizeMin) + t * (std::log(kSizeMax) - std::log(kSizeMin)));
}

int ReplacePanel::posFromSize(double size)
{
    const double s = qBound(kSizeMin, size, kSizeMax);
    const double t = (std::log(s) - std::log(kSizeMin))
                   / (std::log(kSizeMax) - std::log(kSizeMin));
    return qRound(t * kSizeSteps);
}

QString ReplacePanel::paintAreaKeysHint()
{
    return tr("Make as many strokes as you need, then press Return or Enter to execute, "
              "or Esc to cancel.");
}

void ReplacePanel::buildUi()
{
    /* -------- Header: gradient band, "Replace" left, [?] [E] [X] trailing -------- */
    header = new GradientHeader(tr("Replace"), this);
    QHBoxLayout *headerRow = qobject_cast<QHBoxLayout *>(header->layout());

    tipBtn = new BarBtn();
    tipBtn->setIcon(":/images/icon16/questionmark.png", G::iconOpacity);
    tipBtn->setToolTip(tr("Replace tools help"));
    connect(tipBtn, &BarBtn::clicked, this, &ReplacePanel::tipsRequested);

    /* The eye shows/hides every repair on the image (non-destructive, the Replace menu's
       Show repairs). */
    previewBtn = new BarBtn();
    connect(previewBtn, &BarBtn::clicked, this, [this]{
        previewShown = !previewShown;
        updatePreviewButton();
        emit previewToggled(previewShown);
    });
    updatePreviewButton();

    /* Turn the Replace tool off -- which hides this panel. Last, at the extreme right. */
    closeBtn = new BarBtn();
    closeBtn->setIcon(":/images/icon16/close.png", G::iconOpacity);
    closeBtn->setToolTip(tr("Turn off the Replace tool  (Esc)"));
    connect(closeBtn, &BarBtn::clicked, this, &ReplacePanel::closeRequested);

    if (headerRow) {
        headerRow->setSpacing(6);
        headerRow->addWidget(tipBtn);
        headerRow->addWidget(previewBtn);
        headerRow->addWidget(closeBtn);
    }

    /* -------- Title + explanation: the tool's name and how to use it -------- */
    modeLbl = new QLabel(this);
    modeLbl->setStyleSheet(G::labelCss(G::header2Color));
    QFont mf = modeLbl->font();
    mf.setBold(true);
    modeLbl->setFont(mf);

    hintLbl = new QLabel(this);
    hintLbl->setStyleSheet(G::labelCss(G::textColor));
    hintLbl->setWordWrap(true);

    /* Fill / Object: the painted area waits for Replace (Return/Enter) or Cancel. */
    strokesLbl = new QLabel(tr("Make as many strokes as you need, then Replace. Hold "
                               "Opt/Alt while painting to erase part of the area."),
                            this);
    strokesLbl->setStyleSheet(G::labelCss(G::textColor));
    strokesLbl->setWordWrap(true);

    /* -------- Size: every tool's brush (ImageView::spotBrushSize) -------- */
    QWidget *sizeRow = new QWidget(this);
    sizeRow->setAttribute(Qt::WA_TranslucentBackground);
    QHBoxLayout *sr = new QHBoxLayout(sizeRow);
    sr->setContentsMargins(0, 10, 0, 2);
    sr->setSpacing(8);
    QLabel *sizeLbl = new QLabel(tr("Size"), sizeRow);
    sizeLbl->setStyleSheet(G::labelCss(G::textColor));
    /* Slider (PropertyEditor): click jumps the handle, arrows nudge, and a vertical
       trackpad swipe scrolls the dock rather than moving it -- as the Develop sliders. */
    sizeSlider = new Slider(Qt::Horizontal, 1, sizeRow);
    sizeSlider->setRange(0, kSizeSteps);
    sizeSlider->setSingleStep(5);
    sizeSlider->setPageStep(50);
    sizeSlider->setToolTip(tr("Brush size. The mouse wheel and [ ] on the image change "
                              "it too."));
    sizeSlider->setStyleSheet(
        "QSlider { background: transparent; }"
        "QSlider::groove:horizontal { background: " + G::disabledColor.name() + ";"
            " border: none; height: 3px; }"
        "QSlider::handle:horizontal { background: gray; width: 14px; margin: -6px 0;"
            " height: 8px; border-radius: 7px; }"
        "QSlider::handle:focus, QSlider::handle:hover { background: "
            + G::appleBlue.name() + "; }"
        "QSlider::groove:horizontal:disabled { background: #4b4b4b; }"
        "QSlider::handle:horizontal:disabled { background: #5a5a5a; }");
    connect(sizeSlider, &QSlider::valueChanged, this, [this](int pos) {
        brushSize = sizeFromPos(pos);
        updateSizeLabel();
        emit brushSizeChanged(brushSize);
    });
    sizeValLbl = new QLabel(sizeRow);
    sizeValLbl->setStyleSheet(G::labelCss(G::textColor));
    sizeValLbl->setAlignment(Qt::AlignRight | Qt::AlignVCenter);
    sizeValLbl->setMinimumWidth(sizeValLbl->fontMetrics().horizontalAdvance("100.00 %"));
    sr->addWidget(sizeLbl);
    sr->addWidget(sizeSlider, 1);
    sr->addWidget(sizeValLbl);
    setBrushSize(brushSize);

    /* Transparent on the panel's lifted background, keeping the app's border and
       padding; the hover fill is restated because a widget sheet outranks the app's
       QPushButton:hover. min-width: 0 defeats the global 100px button minimum, which Qt
       applies as an EXPLICIT minimum that would floor the dock's width
       (widgetcss.cpp). */
    const QString btnCss =
        "QPushButton { background: transparent; min-width: 0; padding: 2px 12px; }"
        "QPushButton:hover { background: " + G::groupSeparatorColor.name() + "; }";

    /* -------- How to finish --------
       Fill / Object: [Replace] [Cancel]. The painted area accumulates until Replace.
       Return/Enter and Esc work wherever the focus is (MW::developShortcutIntercept ->
       ImageView::spotToolKey); the buttons run the same ImageView::commitSpotPaint /
       cancelSpotPaint. Replace is greyed until something is painted, then takes the
       focus (setPendingPaint) so it reads as the default action.
       The other tools repair as they are used, so all there is to do is put them away. */
    paintBtns = new FinishRow(this, [this] { emit replaceRequested(); },
                              [this] { emit cancelRequested(); });
    paintBtns->setButtons(FinishRow::withReturn(tr("Replace")), QString(),
                          FinishRow::withEsc(tr("Cancel")),
                          tr("Clear the painted area. With nothing painted, turn the "
                             "tool off."));
    replaceBtn = paintBtns->doneButton();
    replaceBtn->setFocusPolicy(Qt::StrongFocus);
    replaceBtn->setAutoDefault(true);   // Return on the focused button clicks it
    doneRow = new FinishRow(this, [this] { emit closeRequested(); }, [] {});
    doneRow->setButtons(FinishRow::withEither(tr("Done")),
                        tr("Put the tool away. The repairs stay. %1 takes back the last "
                           "one.").arg(QKeySequence(QKeySequence::Undo).toString(
                               QKeySequence::NativeText)));
    setPendingPaint(false);

    /* ---- Spot tool only: copy the image's spots, paste them on the selection ---- */
    spotTools = new QWidget(this);
    spotTools->setAttribute(Qt::WA_TranslucentBackground);
    QVBoxLayout *sl = new QVBoxLayout(spotTools);
    sl->setContentsMargins(0, 6, 0, 0);
    sl->setSpacing(6);

    countLbl = new QLabel(spotTools);
    countLbl->setStyleSheet(G::labelCss(G::textColor));
    countLbl->setWordWrap(true);
    sl->addWidget(countLbl);

    copyBtn = new QPushButton(tr("Copy all spots"), spotTools);
    copyBtn->setStyleSheet(btnCss);
    copyBtn->setToolTip(tr("Copy every spot on this image, ready to paste onto other "
                           "images -- sensor dust sits in the same place on every "
                           "frame."));
    connect(copyBtn, &QPushButton::clicked, this, &ReplacePanel::copySpotsRequested);

    pasteBtn = new QPushButton(tr("Paste all spots"), spotTools);
    pasteBtn->setStyleSheet(btnCss);
    pasteBtn->setToolTip(tr("Add the copied spots to every selected image. A spot an "
                            "image already has is not added twice."));
    connect(pasteBtn, &QPushButton::clicked, this, &ReplacePanel::pasteSpotsRequested);

    QHBoxLayout *btnRow = new QHBoxLayout;
    btnRow->setContentsMargins(0, 0, 0, 0);
    btnRow->setSpacing(8);
    btnRow->addWidget(copyBtn);
    btnRow->addWidget(pasteBtn);
    btnRow->addStretch(1);
    sl->addLayout(btnRow);

    copiedLbl = new QLabel(spotTools);
    copiedLbl->setStyleSheet(G::labelCss(G::disabledColor));
    copiedLbl->setWordWrap(true);
    sl->addWidget(copiedLbl);

    /* -------- Assemble -------- */
    /* The bottom margin reserves the panel separator rule drawn in paintEvent. */
    QVBoxLayout *lay = new QVBoxLayout(this);
    lay->setContentsMargins(0, 0, 0, G::panelBorderHeight);
    lay->setSpacing(4);
    lay->addWidget(header);
    QVBoxLayout *body = new QVBoxLayout;
    body->setContentsMargins(10, 4, 10, 8);
    body->setSpacing(4);
    /* Every tool reads the same way down: title, explanation, slider(s), buttons. */
    body->addWidget(modeLbl);
    body->addWidget(hintLbl);
    body->addWidget(strokesLbl);
    body->addWidget(sizeRow);
    body->addWidget(spotTools);
    body->addWidget(paintBtns);
    body->addWidget(doneRow);
    lay->addLayout(body);

    setSizePolicy(QSizePolicy::Preferred, QSizePolicy::Fixed);
    setMode(FillSpotGeom::Spot);
}

void ReplacePanel::setMode(int mode)
{
    currentMode = mode;
    const bool paintArea = FillSpotGeom::isPaintArea(mode);
    /* The header is always "Replace"; the body names the tool in use. */
    modeLbl->setText(modeName(mode));
    hintLbl->setText(modeHint(mode));
    strokesLbl->setVisible(paintArea);
    paintBtns->setVisible(paintArea);
    doneRow->setVisible(!paintArea);
    tipBtn->setToolTip(tr("%1 help").arg(modeName(mode)));
    spotTools->setVisible(mode == FillSpotGeom::Spot);
    updateSpotTools();
}

void ReplacePanel::setPendingPaint(bool hasPending)
{
    /* Replace is greyed, with its reason, until there is a painted area to replace;
       once there is, it takes the focus as the default action. */
    const bool wasEnabled = replaceBtn->isEnabled();
    replaceBtn->setEnabled(hasPending);
    replaceBtn->setToolTip(hasPending
        ? tr("Replace the painted area  (Return or Enter)")
        : tr("Paint over what to replace first  (then Return or Enter)"));
    if (hasPending && !wasEnabled && paintBtns->isVisibleTo(this) && isVisible())
        replaceBtn->setFocus(Qt::OtherFocusReason);
}

void ReplacePanel::setSpotCounts(int onImage, int copied)
{
    spotsOnImage = onImage;
    spotsCopied = copied;
    updateSpotTools();
}

void ReplacePanel::updateSpotTools()
{
    auto spots = [](int n) {
        return n == 1 ? tr("1 spot") : tr("%1 spots").arg(n);
    };
    /* Copy is greyed with its reason on the line above it, rather than left live to
       report "nothing to copy" after the click. */
    countLbl->setText(spotsOnImage > 0
                      ? tr("%1 on this image").arg(spots(spotsOnImage))
                      : tr("No spots on this image to copy yet."));
    countLbl->setStyleSheet(G::labelCss(spotsOnImage > 0 ? G::textColor
                                                          : G::disabledColor));
    copyBtn->setEnabled(spotsOnImage > 0);
    /* Paste appears only once something has been copied this session. */
    pasteBtn->setVisible(spotsCopied > 0);
    copiedLbl->setVisible(spotsCopied > 0);
    copiedLbl->setText(tr("%1 copied. Paste adds them to every selected image.")
                       .arg(spots(spotsCopied)));
}

void ReplacePanel::setBrushSize(double size)
{
    brushSize = size;
    {
        const QSignalBlocker block(sizeSlider);
        sizeSlider->setValue(posFromSize(size));
    }
    updateSizeLabel();
}

void ReplacePanel::updateSizeLabel()
{
    /* Two decimals below 1 %, where the spots live; one below 10; whole above. */
    const int dec = brushSize < 1.0 ? 2 : brushSize < 10.0 ? 1 : 0;
    sizeValLbl->setText(QString::number(brushSize, 'f', dec) + " %");
    sizeValLbl->setToolTip(tr("Brush diameter as a percentage of the image's long "
                              "edge"));
}

void ReplacePanel::setHasEdits(bool on)
{
    if (hasEdits == on) return;
    hasEdits = on;
    updatePreviewButton();
}

void ReplacePanel::setPreviewShown(bool shown)
{
    previewShown = shown;
    updatePreviewButton();
}

void ReplacePanel::updatePreviewButton()
{
    if (!previewBtn) return;
    previewBtn->setIcon(previewShown ? ":/images/icon16/eye.png"
                                     : ":/images/icon16/eye_off.png", G::iconOpacity);
    /* A closed eye always works, or the next repair could not be shown. */
    const bool works = hasEdits || !previewShown;
    previewBtn->setEnabled(works);
    if (!works) {
        previewBtn->setToolTip(tr("Replace has no repairs to hide"));
        return;
    }
    previewBtn->setToolTip(previewShown
        ? tr("Showing the repairs (click to see the photo without them)")
        : tr("Repairs hidden (click to show them)"));
}

void ReplacePanel::paintEvent(QPaintEvent *event)
{
    QWidget::paintEvent(event);
    QPainter p(this);
    /* Subpanel content background. The GradientHeader is a CHILD, and children paint
       after their parent, so its band covers this fill with the header gradient. */
    p.fillRect(rect(), G::panelContentBg);
    /* Separator rule across the bottom edge (space reserved by the layout margin). */
    p.fillRect(0, height() - G::panelBorderHeight, width(), G::panelBorderHeight,
               G::panelSeparatorColor);
}
