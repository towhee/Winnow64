#include "Develop/Properties/rawpanel.h"
#include "Develop/Properties/paneleditor.h"
#include "Main/dockwidget.h"        // BarBtn
#include "Main/global.h"
#include "ImageFormats/Raw/applerawdecode.h"
#include "Dialogs/applecamerasdlg.h"

#include <QLabel>
#include <QRadioButton>
#include <QButtonGroup>
#include <QComboBox>
#include <QPushButton>
#include <QCheckBox>
#include <QFrame>
#include <QHBoxLayout>
#include <QVBoxLayout>
#include <QPainter>
#include <QLinearGradient>
#include <QSignalBlocker>
#include <QSettings>
#include <QMouseEvent>
#include <QPixmap>
#include <QAbstractItemView>
#include <QFontMetrics>
#include <QIcon>

/*
    RawPanel (see rawpanel.h): the raw-decode strip lifted out of the Global "Core" tree
    rows. A dumb view -- controls emit, DevelopProperties pushes state back.
*/

RawPanel::RawPanel(QWidget *parent, QSettings *settings) : QWidget(parent), setting(settings)
{
    if (G::isLogger) G::log("RawPanel::RawPanel");
    if (setting) collapsed = setting->value("Develop/rawCollapsed", false).toBool();
    buildUi();
}

/*
    A rule matching the ones the property tree draws between the Basic / Color / Effects
    groups: a G::groupSeparatorWidth line centred in G::groupSeparatorHeight, inset
    G::groupSeparatorInset, in G::groupSeparatorColor (see
    DevelopProperties::addGroupDivider), with an extra 3px of breathing room above it.
    Translucent like every other container here: a plain QWidget takes the app
    stylesheet's opaque background, which slabs a dark band across the panel's lifted
    content background instead of just showing the rule.
*/
static QWidget *makeGroupRule(QWidget *parent)
{
    QWidget *divider = new QWidget(parent);
    divider->setAttribute(Qt::WA_TranslucentBackground);
    const int sepH = G::groupSeparatorHeight;
    const int sepW = qMin(G::groupSeparatorWidth, sepH);
    const int sepAbove = (sepH - sepW) / 2;
    divider->setFixedHeight(3 + sepH);
    QVBoxLayout *l = new QVBoxLayout(divider);
    l->setContentsMargins(G::groupSeparatorInset, 3 + sepAbove,
                          G::groupSeparatorInset, sepH - sepW - sepAbove);
    l->setSpacing(0);
    QFrame *rule = new QFrame(divider);
    rule->setFixedHeight(sepW);
    rule->setStyleSheet(QString("background: %1; border: none;")
                            .arg(G::groupSeparatorColor.name()));
    l->addWidget(rule);
    return divider;
}

void RawPanel::buildUi()
{
    const QString capCss = G::labelCss(G::textColor, G::strFontSize.toInt());

    /* The bottom margin reserves the 2px separator rule paintEvent draws under every
       Develop panel (G::panelBorderHeight). */
    QVBoxLayout *outer = new QVBoxLayout(this);
    outer->setContentsMargins(0, 0, 0, G::panelBorderHeight);
    outer->setSpacing(0);

    /* Header band (collapse arrow + "Raw"); transparent so paintEvent draws the
       gradient behind. The arrow sits in the tree's gutter and the caption follows
       G::decorationTitleGap clear of it, matching the tree's section headers (same idiom
       as the old ScopeHeader). */
    headerBand = new QWidget(this);
    headerBand->setAttribute(Qt::WA_TranslucentBackground);
    headerBand->setCursor(Qt::PointingHandCursor);
    headerBand->installEventFilter(this);        // a header click toggles collapse
    /* Same height as a property-tree row, and the caption centred on the band LESS
       G::headerCaptionTrim at the bottom -- exactly what PropertyDelegate does with a
       section header (its r4) -- so "Raw" sits at the same height in its band as
       "Basic" and "Color" do in theirs. Without the fixed height the band also grows
       with any spare space its parent layout hands it, dropping the caption further. */
    headerBand->setFixedHeight(G::propertyRowHeight());
    QHBoxLayout *hb = new QHBoxLayout(headerBand);
    hb->setContentsMargins(G::headerLeftInset, 0, 6, G::headerCaptionTrim);
    hb->setSpacing(0);
    collapseBtn = new BarBtn();
    collapseBtn->setToolTip(tr("Show or hide the raw controls."));
    collapseBtn->setIconSize(QSize(9, 9));
    collapseBtn->setFixedSize(9, 16);
    collapseBtn->setStyleSheet("QToolButton { border: none; padding: 0; background: transparent; }");
    connect(collapseBtn, &BarBtn::clicked, this, [this]{ toggleCollapsed(); });
    titleLabel = new QLabel(tr("Raw"), headerBand);
    titleLabel->setStyleSheet(G::labelCss(G::header2Color, G::strFontSize.toInt()));
    hb->addWidget(collapseBtn);
    hb->addSpacing(G::decorationTitleGap);
    hb->addWidget(titleLabel);
    hb->addStretch(1);
    outer->addWidget(headerBand);

    /* Body container (normal background); hidden when collapsed. Zero horizontal margins
       so the embedded denoise editor spans full width and aligns with the property tree;
       the custom rows below re-add the 10px inset so their captions stay indented. */
    body = new QWidget(this);
    /* Translucent, like every other container in the Develop panels: under the app
       stylesheet a plain QWidget fills its background opaquely, which would cover the
       panel's content background (G::panelContentBg, painted in paintEvent). The rows
       built below are parented to it and get the same treatment. */
    body->setAttribute(Qt::WA_TranslucentBackground);
    QVBoxLayout *bl = new QVBoxLayout(body);
    /* Top margin: the panel's own 4px inset, plus the 5px spacer the property tree puts
       under every section header (DevelopProperties::addHeader), plus 4px of extra
       clearance between the "Raw" band and the Edit row. */
    bl->setContentsMargins(0, 13, 0, 6);
    bl->setSpacing(4);
    outer->addWidget(body);

    /* Edit source: Raw / Embedded Preview (always shown while the panel is visible). */
    QWidget *editRow = new QWidget(body);
    editRow->setAttribute(Qt::WA_TranslucentBackground);
    QHBoxLayout *el = new QHBoxLayout(editRow);
    el->setContentsMargins(10, 0, 10, 0);
    el->setSpacing(12);
    QLabel *editLbl = new QLabel(tr("Edit:"), editRow);
    editLbl->setStyleSheet(capCss);
    rawRadio  = new QRadioButton(tr("Raw"), editRow);
    prevRadio = new QRadioButton(tr("Embedded Preview"), editRow);
    /* Transparent like the captions beside them: an opaque control would slab the panel's
       lifted background. The app-wide checked color (cadetblue, WidgetCSS::radioButton)
       is overridden to plain caption text: the indicator already shows the choice. */
    for (QRadioButton *r : {rawRadio, prevRadio})
        r->setStyleSheet("QRadioButton { background: transparent; color: "
                         + G::textColor.name() + "; }"
                         "QRadioButton:disabled { color: "
                         + G::disabledColor.name() + "; }");
    QButtonGroup *grp = new QButtonGroup(editRow);
    grp->setExclusive(true);
    grp->addButton(rawRadio);
    grp->addButton(prevRadio);
    connect(rawRadio, &QRadioButton::toggled, this, [this](bool on){
        /* toggled fires for both halves; report the "Raw" button's new state. */
        emit editSourceChanged(on);
    });
    el->addWidget(editLbl);
    el->addWidget(rawRadio);
    el->addWidget(prevRadio);
    el->addStretch(1);
    /* [?] sits at the right end of the Edit row, inside the panel, rather than in the
       header band: it hides with the body when the panel is collapsed. */
    tipBtn = new BarBtn();
    tipBtn->setToolTip(tr("About the Raw panel."));
    tipBtn->setIcon(":/images/icon16/questionmark.png", G::iconOpacity);
    connect(tipBtn, &BarBtn::clicked, this, [this]{ emit tipsRequested(); });
    el->addWidget(tipBtn);
    bl->addWidget(editRow);

    /* Demosaic + Denoise block (hidden when editing the Embedded Preview). */
    rawBlock = new QWidget(body);
    rawBlock->setAttribute(Qt::WA_TranslucentBackground);
    QVBoxLayout *rb = new QVBoxLayout(rawBlock);
    rb->setContentsMargins(0, 0, 0, 0);
    rb->setSpacing(4);
    bl->addWidget(rawBlock);

    /* Rule between the Edit row and the "Render using" / "Apply Preset:" rows. Inside rawBlock
       so it hides with the block on Embedded Preview rather than dangling under the
       Edit row. */
    rb->addWidget(makeGroupRule(rawBlock));

    /* "Render using": hidden when there is only one choice (off macOS: Winnow alone) --
       see rebuildEngineCombo. */
    engineBlock = new QWidget(rawBlock);
    engineBlock->setAttribute(Qt::WA_TranslucentBackground);
    QVBoxLayout *eb = new QVBoxLayout(engineBlock);
    eb->setContentsMargins(0, 0, 0, 0);
    eb->setSpacing(4);
    rb->addWidget(engineBlock);

    /* Demosaic engine. */
    QWidget *demRow = new QWidget(engineBlock);
    demRow->setAttribute(Qt::WA_TranslucentBackground);
    QHBoxLayout *dl = new QHBoxLayout(demRow);
    dl->setContentsMargins(10, 0, 10, 0);
    dl->setSpacing(6);
    QLabel *demLbl = new QLabel(tr("Render using"), demRow);
    demLbl->setStyleSheet(capCss);
    engineCombo = new QComboBox(demRow);
#ifdef Q_OS_MAC
    engineCombo->setToolTip(tr("What turns this raw file into a picture: Apple's raw "
                               "converter or Winnow's own. Each image, and each version "
                               "of it, keeps its own choice. Images you have not set use "
                               "the default in Preferences."));
#else
    engineCombo->setToolTip(tr("What turns this raw file into a picture. Apple's raw "
                               "converter is only available on macOS."));
#endif
    rebuildEngineCombo();
    /*  The TOP Apple entry means "newest" (pin 0), not "this number": it keeps following
        OS updates. A lower entry pins that version. Either is THIS IMAGE's choice, kept
        in its recipe (Develop/rawrender.h). */
    connect(engineCombo, QOverload<int>::of(&QComboBox::activated), this, [this](int idx){
        const int v = engineCombo->itemData(idx).toInt();
        if (v < 0) emit demosaicChanged(false);
        else       emit appleVersionChanged(idx == 0 ? 0 : v);
    });
    dl->addWidget(demLbl);
    dl->addWidget(engineCombo, 1);
    eb->addWidget(demRow);

    /* How Winnow's engine decodes, app-wide (RawRender::Quality):
         Faster  AHD + PMRID, the default
         Better  Dual AMaZE (AMaZE + VNG4) + the learned denoise network
       Hidden on the Apple engine, which has neither. "Assess" decodes the image both
       ways in the background, times each stage (a table in the loupe's bottom right
       corner) and makes a flip a swap. */
    decodeBlock = new QWidget(rawBlock);
    decodeBlock->setAttribute(Qt::WA_TranslucentBackground);
    /* Laid out as the "Render using" row (margins, caption width, 6 px to the first
       control) so Faster lines up with the combo's left edge. 4 px above and below
       sit in the row's own margins, so the gap hides with it on the Apple engine. */
    QHBoxLayout *tl = new QHBoxLayout(decodeBlock);
    tl->setContentsMargins(10, 4, 10, 4);
    tl->setSpacing(6);
    QLabel *decodeLbl = new QLabel(tr("Decode:"), decodeBlock);
    decodeLbl->setStyleSheet(capCss);
    decodeLbl->setToolTip(tr("How Winnow turns raw files into pictures. Applies to "
                             "every raw file, not just this one."));
    tl->addWidget(decodeLbl);
    const QString radioCss = "QRadioButton { background: transparent; color: "
                             + G::textColor.name() + "; }"
                             "QRadioButton:disabled { color: "
                             + G::disabledColor.name() + "; }";
    QButtonGroup *choiceGroup = new QButtonGroup(decodeBlock);
    choiceGroup->setExclusive(true);
    fasterRadio = new QRadioButton(tr("Faster"), decodeBlock);
    fasterRadio->setToolTip(tr("Opens raw files and removes noise quickly. Winnow's "
                               "standard choice."));
    betterRadio = new QRadioButton(tr("Better (subtle)"), decodeBlock);
    betterRadio->setToolTip(tr("A little finer detail, and smoother skies and other "
                               "plain areas in noisy photos. It also removes noise from "
                               "the raw files of most Fujifilm cameras, which Faster "
                               "cannot. Slower. The difference is small: compare at "
                               "100% zoom. The first time you choose it, Winnow "
                               "downloads what it needs (18 MB)."));
    for (QRadioButton *r : {fasterRadio, betterRadio}) {
        r->setStyleSheet(radioCss);
        choiceGroup->addButton(r);
        if (r == betterRadio) tl->addSpacing(6);        // 12 between the two choices
        tl->addWidget(r);
        /* clicked, not toggled: only the user's click is a choice. */
        connect(r, &QRadioButton::clicked, this, [this, r]{
            emit decodeQualityChanged(r == betterRadio);
        });
    }
    tl->addStretch(1);
    assessCheck = new QCheckBox(tr("Assess"), decodeBlock);
    assessCheck->setStyleSheet("QCheckBox { background: transparent; }");
    assessCheck->setToolTip(tr("Prepare this image both ways in the background, so "
                               "Faster and Better switch quickly, and show how long each "
                               "takes in the corner of the picture. Uses extra memory "
                               "(about 1.2 GB for a 24-megapixel image) while the image "
                               "is open in Develop."));
    connect(assessCheck, &QCheckBox::clicked, this, &RawPanel::decodeAssessChanged);
    tl->addWidget(assessCheck);
    decodeBlock->setVisible(!engineApple);
    /* In rawBlock, not engineBlock: off macOS the engine row hides (one choice). */
    rb->addWidget(decodeBlock);

    /* "Apply Preset:" -- a develop preset merged into every raw that has no edits yet, once its
       raw render (and raw denoise, when it gets one) has landed. An APP-WIDE choice, not
       this image's: DevelopProperties::maybeApplyRawPreset does the merge. */
    QWidget *applyRow = new QWidget(rawBlock);
    applyRow->setAttribute(Qt::WA_TranslucentBackground);
    QHBoxLayout *al = new QHBoxLayout(applyRow);
    al->setContentsMargins(10, 0, 10, 0);
    al->setSpacing(6);
    QLabel *applyLbl = new QLabel(tr("Apply Preset:"), applyRow);
    applyLbl->setStyleSheet(capCss);
    presetCombo = new QComboBox(applyRow);
    presetCombo->setToolTip(tr("A develop preset applied automatically to each raw file "
                               "you open in Develop that has no edits yet. Applies to "
                               "every raw file; images you have already edited are left "
                               "alone."));
    setApplyPresets(QStringList(), QString());
    connect(presetCombo, QOverload<int>::of(&QComboBox::activated), this, [this](int idx){
        emit applyPresetChanged(presetCombo->itemData(idx).toString());
    });
    al->addWidget(applyLbl);
    al->addWidget(presetCombo, 1);
    rb->addWidget(applyRow);

    /*
        PROFILE AND TONE MAPPING: this image's rendering, set apart by a rule from the
        decode settings above. Whole-image settings, stored on the Global scope only, and
        above the scope bar so that nothing suggests a mask could carry its own (see the
        class comment). Profile first: it characterises the camera (input); Tone mapping
        fits the finished image to the screen (output).

        Each row holds the combo and, hidden, the greyed reason shown in its place when
        the setting cannot apply (setProfileAvailable / setToneAvailable).

        The closed combo keeps to the panel's width (a profile name can be long, and a
        combo sized to it would widen the whole dock); fitRenderingPopups widens the
        open LIST to the longest name so nothing in it is cut off.
    */
    rb->addWidget(makeGroupRule(rawBlock));
    auto makeRenderRow = [&](const QString &caption, QLabel *&lbl, QComboBox *&combo,
                             QLabel *&why) {
        QWidget *row = new QWidget(rawBlock);
        row->setAttribute(Qt::WA_TranslucentBackground);
        QHBoxLayout *l = new QHBoxLayout(row);
        l->setContentsMargins(10, 0, 10, 0);
        l->setSpacing(6);
        lbl = new QLabel(caption, row);
        lbl->setStyleSheet(capCss);
        combo = new QComboBox(row);
        combo->setSizeAdjustPolicy(QComboBox::AdjustToMinimumContentsLengthWithIcon);
        combo->setMinimumContentsLength(12);
        combo->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
        why = new QLabel(row);
        why->setStyleSheet(G::labelCss(G::disabledColor, G::strFontSize.toInt()));
        why->setVisible(false);
        l->addWidget(lbl);
        l->addWidget(combo, 1);
        l->addWidget(why, 1);
        rb->addWidget(row);
    };
    makeRenderRow(tr("Profile"), profileLbl, profileCombo, profileWhy);
    makeRenderRow(tr("Tone mapping"), toneLbl, toneCombo, toneWhy);

    /* One caption column, so every combo lines up. */
    int capW = 0;
    for (QLabel *c : {demLbl, applyLbl, decodeLbl, profileLbl, toneLbl})
        capW = qMax(capW, c->sizeHint().width());
    for (QLabel *c : {demLbl, applyLbl, decodeLbl, profileLbl, toneLbl})
        c->setFixedWidth(capW);         // the Decode row: Faster under the combo

    /* Apple block: shown only while an Apple decoder renders -- the counterpart of the
       Winnow-only denoise block below. A rule, then "View cameras supported". */
    appleBlock = new QWidget(rawBlock);
    appleBlock->setAttribute(Qt::WA_TranslucentBackground);
    QVBoxLayout *ab = new QVBoxLayout(appleBlock);
    ab->setContentsMargins(0, 0, 0, 0);
    ab->setSpacing(4);
    ab->addWidget(makeGroupRule(appleBlock));
    QWidget *camRow = new QWidget(appleBlock);
    camRow->setAttribute(Qt::WA_TranslucentBackground);
    QHBoxLayout *cl = new QHBoxLayout(camRow);
    cl->setContentsMargins(10, 0, 10, 0);
    cl->setSpacing(0);
    QPushButton *camBtn = new QPushButton(tr("View cameras supported"), camRow);
    /* Transparent on the panel's lifted background, keeping the app's border and
       padding. A widget stylesheet outranks the app's QPushButton:hover too, so the hover
       fill is restated; min-width: 0 defeats the global 100px minimum, which Qt applies
       as an EXPLICIT minimum that would floor the dock's width (widgetcss.cpp). */
    camBtn->setStyleSheet(
        "QPushButton { background: transparent; min-width: 0; }"
        "QPushButton:hover { background: " + G::groupSeparatorColor.name() + "; }");
    camBtn->setToolTip(tr("Show which cameras each version of Apple's raw converter "
                          "supports."));
    connect(camBtn, &QPushButton::clicked, this, [this]{
        /* Open on the version this image renders with, else the newest it supports. */
        const int v = appleUsed > 0 ? appleUsed : appleVersions.value(0);
        AppleCamerasDlg dlg(v, window());
        dlg.exec();
    });
    cl->addWidget(camBtn);
    cl->addStretch(1);
    ab->addWidget(camRow);
    rb->addWidget(appleBlock);

    /* Denoise block (hidden on the Apple engine -- PMRID needs the CFA mosaic). */
    denoiseBlock = new QWidget(rawBlock);
    denoiseBlock->setAttribute(Qt::WA_TranslucentBackground);
    QVBoxLayout *nb = new QVBoxLayout(denoiseBlock);
    nb->setContentsMargins(0, 0, 0, 0);
    nb->setSpacing(4);
    rb->addWidget(denoiseBlock);

    /* Rule below the "Render using" row. It lives in denoiseBlock so it hides with the
       denoise group on the Apple engine rather than dangling under the last visible
       row. */
    nb->addWidget(makeGroupRule(denoiseBlock));

    /* Group caption for the raw denoise controls that follow. */
    QWidget *nrRow = new QWidget(denoiseBlock);
    nrRow->setAttribute(Qt::WA_TranslucentBackground);
    QHBoxLayout *nrl = new QHBoxLayout(nrRow);
    nrl->setContentsMargins(10, 0, 10, 0);
    nrl->setSpacing(0);
    QLabel *nrLbl = new QLabel(tr("Noise Reduction:"), nrRow);
    nrLbl->setStyleSheet(capCss);
    nrl->addWidget(nrLbl);
    nrl->addStretch(1);
    nb->addWidget(nrRow);
    nb->addSpacing(4);              // extra space between the caption and its controls

    /* Run row: "Auto run", then "Run on this image" -- the per-image choice, shown only
       while Auto run is off (with it on every raw is denoised, so there is nothing to
       choose; see EditParams::wantsDenoiseRaw). */
    QWidget *runRow = new QWidget(denoiseBlock);
    runRow->setAttribute(Qt::WA_TranslucentBackground);
    QHBoxLayout *nl = new QHBoxLayout(runRow);
    nl->setContentsMargins(10, 0, 10, 0);
    nl->setSpacing(20);
    autoRunCheck = new QCheckBox(tr("Auto run"), runRow);
    autoRunCheck->setToolTip(tr("On: noise is removed from every raw image as you come "
                                "to it. Off: choose image by image with \"Run on this "
                                "image\"."));
    connect(autoRunCheck, &QCheckBox::toggled, this, [this](bool on){
        updateRunOnImageVisible();
        emit autoRunToggled(on);
    });
    denoiseCheck = new QCheckBox(tr("Run on this image"), runRow);
    denoiseCheck->setToolTip(tr("Remove noise from this image. The Lum and Color "
                                "sliders become available when it is done."));
    connect(denoiseCheck, &QCheckBox::toggled, this,
            [this](bool on){ emit denoiseRunToggled(on); });
    for (QCheckBox *c : {autoRunCheck, denoiseCheck})
        c->setStyleSheet("QCheckBox { background: transparent; }");
    nl->addWidget(autoRunCheck);
    nl->addWidget(denoiseCheck);
    nl->addStretch(1);
    nb->addWidget(runRow);
    updateRunOnImageVisible();

    /* Lum / Color amount sliders (0..100), rendered by an embedded PanelEditor so they
       look/align exactly like the property tree. In both Auto run states they SHOW only
       once this image has been denoised (setDenoiseRunState): they scale the blend of a
       computed base, so before it exists there is nothing for them to do. Their
       appearing is also the "denoise finished" cue. */
    denoiseEditor = new PanelEditor(denoiseBlock);
    denoiseEditor->addSlider("denoiseLuma", "Lum",
                             "Reduce grainy noise.", 0, 100);
    denoiseEditor->addSlider("denoiseChroma", "Color",
                             "Reduce blotchy color noise.", 0, 100);
    denoiseEditor->fitHeight();
    connect(denoiseEditor, &PanelEditor::settingChanged, this,
            [this](const QString &key, const QVariant &v){
                if      (key == "denoiseLuma")   emit denoiseLumaChanged(v.toInt());
                else if (key == "denoiseChroma") emit denoiseChromaChanged(v.toInt());
            });
    nb->addWidget(denoiseEditor);
    updateAmountsVisible();

    /* Why the group above is dead, in its place -- shown only when PMRID cannot run here
       (setDenoiseAvailable). Wraps, indented to the row text, and dimmed so it reads as an
       explanation rather than another control. */
    denoiseNote = new QLabel(denoiseBlock);
    denoiseNote->setWordWrap(true);
    denoiseNote->setContentsMargins(10, 0, 10, 2);
    denoiseNote->setStyleSheet(G::labelCss(G::disabledColor, G::strFontSize.toInt()));
    denoiseNote->setVisible(false);
    nb->addWidget(denoiseNote);

    body->setVisible(!collapsed);        // honour the persisted collapse state
    updateCollapseIcon();
    setSizePolicy(QSizePolicy::Preferred, QSizePolicy::Fixed);
}

void RawPanel::toggleCollapsed()
{
    setCollapsed(!collapsed);
    /* User-driven only: DevelopProperties folds the tree sections / Scope row in when
       Solo mode is on. Programmatic setCollapsed calls stay silent so the solo handler
       cannot bounce back into the panel that triggered it. */
    emit collapseToggled(collapsed);
}

void RawPanel::setCollapsed(bool collapse)
{
    collapsed = collapse;
    if (body) body->setVisible(!collapsed);
    updateCollapseIcon();
    if (setting) setting->setValue("Develop/rawCollapsed", collapsed);
}

void RawPanel::updateCollapseIcon()
{
    if (!collapseBtn) return;
    /* Match the tree's branch arrows: open (down) when shown, closed (right) when hidden,
       full opacity at 9x9 -- BarBtn::setIcon(path, opacity) would dim it. */
    const QString path = collapsed ? ":/images/branch-closed-winnow.png"
                                   : ":/images/branch-open-winnow.png";
    collapseBtn->setIcon(QIcon(QPixmap(path)));
}

bool RawPanel::eventFilter(QObject *watched, QEvent *event)
{
    /* A single left click anywhere on the header band -- the caption (which ignores the
       press so it propagates here) or the empty area -- toggles collapse. The [?] tip and
       collapse-arrow buttons consume their own clicks, so they keep working.
       MouseButtonDblClick is included because Qt sends it INSTEAD of the second press:
       without it a double click would toggle once (leaving the panel in the opposite
       state) rather than toggling twice back to where it started. */
    if (watched == headerBand && (event->type() == QEvent::MouseButtonPress ||
                                  event->type() == QEvent::MouseButtonDblClick)) {
        QMouseEvent *me = static_cast<QMouseEvent *>(event);
        if (me->button() == Qt::LeftButton) { toggleCollapsed(); return true; }
    }
    return QWidget::eventFilter(watched, event);
}

void RawPanel::paintEvent(QPaintEvent *)
{
    if (!headerBand) return;
    QPainter p(this);
    /* Subpanel content background (G::panelContentBg): everything BELOW the header band,
       which keeps the gradient painted just after this. */
    p.fillRect(0, headerBand->geometry().bottom() + 1, width(),
               height() - headerBand->geometry().bottom() - 1, G::panelContentBg);
    const QRect r = headerBand->geometry();
    QLinearGradient g(0, r.top(), 0, r.bottom());
    g.setColorAt(0, G::headerGradientTop);
    g.setColorAt(1, G::headerGradientBottom);
    p.fillRect(r, g);
    /* Separator rule across the bottom edge (space reserved by the layout margin). */
    p.fillRect(0, height() - G::panelBorderHeight, width(), G::panelBorderHeight,
               G::panelSeparatorColor);
}

void RawPanel::setEditSource(bool raw)
{
    if (rawRadio)  { QSignalBlocker b(rawRadio);  rawRadio->setChecked(raw); }
    if (prevRadio) { QSignalBlocker b(prevRadio); prevRadio->setChecked(!raw); }
    /* Demosaic + Denoise apply to the raw decode only; hidden on Embedded Preview. */
    if (rawBlock) rawBlock->setVisible(raw);
}

void RawPanel::setAppleVersions(const QList<int> &newestFirst, int used)
{
    if (newestFirst == appleVersions && used == appleUsed) return;
    appleVersions = newestFirst;
    appleUsed = used;
    rebuildEngineCombo();
}

void RawPanel::rebuildEngineCombo()
{
/*
    One Apple entry per decoder version THIS IMAGE supports, newest first, then Winnow.
    Item data is the version, 0 for the unnumbered entry shown for the moment it takes
    Core Image to open the file and say (AppleRawDecode::RequestVersions, 50-200 ms on a
    pool thread, whichever engine is rendering -- the camera model alone is not a
    reliable source, see notes/Documentation.txt "Apple decoder version"), and -1 for
    Winnow.

    The selection is the version this image's choice picks from its list
    (DevelopProperties::syncAppleDecoderVersions), which differs from the pin when the
    image does not support the pinned version.

    Off macOS there is no Apple decoder, so the list is Winnow alone (RawRender::resolve
    already renders a recipe that names Apple with Winnow there).
*/
    if (!engineCombo) return;
    QSignalBlocker b(engineCombo);
    engineCombo->clear();
#ifdef Q_OS_MAC
    const QString appleName = tr("Apple Raw");
    if (appleVersions.isEmpty()) {
        engineCombo->addItem(appleName, 0);
        engineCombo->setItemData(0, tr("Apple's raw converter. Checking which "
                                       "versions can open this image..."),
                                 Qt::ToolTipRole);
    }
    for (int i = 0; i < appleVersions.size(); ++i) {
        const int v = appleVersions.at(i);
        engineCombo->addItem(QString("%1 %2").arg(appleName).arg(v), v);
        engineCombo->setItemData(i, i == 0
            ? tr("Apple's newest raw converter (version %1). Always uses the newest "
                 "version that can open each image.").arg(v)
            : tr("Apple's raw converter, version %1. If it cannot open this image, the "
                 "newest version that can is used.").arg(v), Qt::ToolTipRole);
    }
#endif
    engineCombo->addItem(tr("Winnow"), -1);
    engineCombo->setItemData(engineCombo->count() - 1, tr("Winnow's own raw converter."),
                             Qt::ToolTipRole);

    int sel = engineCombo->count() - 1;                 // Winnow
#ifdef Q_OS_MAC
    if (engineApple) {
        sel = 0;
        const int at = engineCombo->findData(appleUsed);
        if (appleUsed > 0 && at >= 0) sel = at;
    }
#endif
    engineCombo->setCurrentIndex(sel);
    // nothing to choose (off macOS: Winnow alone): no "Render using" row
    if (engineBlock) engineBlock->setVisible(engineCombo->count() > 1);
}

void RawPanel::setDecode(bool better, bool assess)
{
    if (!decodeBlock) return;
    QSignalBlocker b1(fasterRadio), b2(betterRadio), b3(assessCheck);
    (better ? betterRadio : fasterRadio)->setChecked(true);
    assessCheck->setChecked(assess);
}

void RawPanel::setEngine(bool apple)
{
    engineApple = apple;
    if (decodeBlock) decodeBlock->setVisible(!apple);
    rebuildEngineCombo();
    /* PMRID denoise needs the CFA mosaic -> only meaningful on the Winnow engine. */
    if (denoiseBlock) denoiseBlock->setVisible(!apple);
    if (appleBlock) appleBlock->setVisible(apple);
}

void RawPanel::setApplyPresets(const QStringList &names, const QString &current)
{
    if (!presetCombo) return;
    QSignalBlocker b(presetCombo);
    presetCombo->clear();
    presetCombo->addItem(tr("No preset"), QString());
    for (const QString &n : names) presetCombo->addItem(n, n);
    const int at = current.isEmpty() ? 0 : presetCombo->findData(current);
    presetCombo->setCurrentIndex(at >= 0 ? at : 0);
}

void RawPanel::setDenoiseRunState(bool denoised)
{
    denoiseReady = denoised;
    updateAmountsVisible();
}

void RawPanel::setRunOnImage(bool on)
{
    if (!denoiseCheck) return;
    QSignalBlocker b(denoiseCheck);
    denoiseCheck->setChecked(on);
}

void RawPanel::updateAmountsVisible()
{
    /* The amount sliders only scale a computed PMRID base, so they are hidden until it
       exists -- and while the denoise cannot run at all (that base is never coming; the
       reason line takes their place). */
    if (denoiseEditor) denoiseEditor->setVisible(denoiseReady && denoiseAvailable);
}

void RawPanel::setDenoiseAvailable(bool available, const QString &reason)
{
    denoiseAvailable = available;
    /* The box keeps showing the saved choice; greyed, with the reason below, it reads as
       "wanted but cannot run here" rather than pretending the choice was never made. */
    if (denoiseCheck) denoiseCheck->setEnabled(available);
    if (autoRunCheck) autoRunCheck->setEnabled(available);
    updateAmountsVisible();
    if (denoiseNote) {
        denoiseNote->setText(reason);
        denoiseNote->setVisible(!available && !reason.isEmpty());
    }
}

void RawPanel::setAutoRun(bool on)
{
    if (!autoRunCheck) return;
    {
        QSignalBlocker b(autoRunCheck);
        autoRunCheck->setChecked(on);
    }
    updateRunOnImageVisible();
}

void RawPanel::updateRunOnImageVisible()
{
    if (denoiseCheck && autoRunCheck)
        denoiseCheck->setVisible(!autoRunCheck->isChecked());
}

void RawPanel::setDenoiseValues(int luma, int chroma)
{
    if (!denoiseEditor) return;
    denoiseEditor->setSliderReal("denoiseLuma", luma);     // seeds silently (no echo)
    denoiseEditor->setSliderReal("denoiseChroma", chroma);
}

void RawPanel::setCaptionWidth(int w)
{
    if (denoiseEditor) denoiseEditor->setCaptionWidth(w);
}

void RawPanel::setRowAvailable(QLabel *caption, QComboBox *combo, QLabel *reason,
                               bool available, const QString &reasonText,
                               const QString &tip)
{
    if (!caption || !combo || !reason) return;
    caption->setStyleSheet(G::labelCss(available ? G::textColor : G::disabledColor,
                                       G::strFontSize.toInt()));
    combo->setVisible(available);
    reason->setText(reasonText);
    reason->setVisible(!available);
    for (QWidget *w : {static_cast<QWidget *>(caption), static_cast<QWidget *>(combo),
                       static_cast<QWidget *>(reason)})
        w->setToolTip(tip);
}

void RawPanel::setProfileAvailable(bool available, const QString &reason,
                                   const QString &tip)
{
    setRowAvailable(profileLbl, profileCombo, profileWhy, available, reason, tip);
}

void RawPanel::setToneAvailable(bool available, const QString &reason, const QString &tip)
{
    setRowAvailable(toneLbl, toneCombo, toneWhy, available, reason, tip);
}

void RawPanel::fitRenderingPopups()
{
    for (QComboBox *c : {profileCombo, toneCombo}) {
        if (!c || !c->view()) continue;
        const QFontMetrics fm(c->view()->font());
        int w = 0;
        for (int i = 0; i < c->count(); ++i)
            w = qMax(w, fm.horizontalAdvance(c->itemText(i)));
        /* Text plus the list's item padding, check mark and scroll bar. */
        c->view()->setMinimumWidth(w + 60);
    }
}
