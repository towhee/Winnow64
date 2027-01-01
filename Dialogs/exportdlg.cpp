#include "Dialogs/exportdlg.h"
#include "Utilities/msgbox.h"

#include "Export/imageexporter.h"
#include "Main/global.h"
#include "Dialogs/tokendlg.h"
#include "Utilities/tokenfilename.h"
#ifdef Q_OS_WIN
#include "Utilities/win.h"
#endif

/*
    See exportdlg.h. The dialog is a plain settings form; the only two pieces of behaviour
    worth knowing about are:

    FORMAT-DRIVEN VISIBILITY. The format table (Export/exportsettings.h) says which
    controls a format supports, so updateEnabledStates() HIDES (caption and all) Depth for
    JPEG, Quality for PNG/TIFF and Compression for everything but TIFF -- a setting the
    format does not have is not a setting you could switch on. Nothing here hard-codes a
    format name. Enabling, as opposed to hiding, is reserved for controls whose OWN row is
    live but momentarily irrelevant (the folder field, the sizing spin boxes).

    PRESET DIRTY STATE. Editing any control clears the preset combo's selection back to
    "(none)": the settings on screen no longer ARE that preset. Update writes them back to
    the last-chosen preset name.
*/

namespace {
/* The fixed geometry of the form. The dialog is not resizable (see fitToContents), so
   these are the layout, not a starting point: the fields are sized to their content --
   a filename template needs room, a format name or "16-bit" does not -- rather than each
   stretching to whatever share of the window its grid column happens to get. */
constexpr int kDialogWidth   = 820;
constexpr int kTemplateWidth = 290;
constexpr int kSuffixWidth   = 165;
/* The Format group's two columns. Column 1 holds the values with something to say
   ("Display P3", "Adobe RGB"); column 2's are short ("8-bit", "LZW"). */
constexpr int kTypeWidth     = 130;   // Type, Space
constexpr int kFormatWidth   = 100;   // Depth, Compression
/* Space between the Format group's two sets (Type/Space, then Depth/Compression/Quality),
   added to the LEFT of the second caption column. The captions are right-aligned in it,
   so the gap moves the whole set right and every caption still ends on one x, every
   control still starts on one x, whatever the chosen type shows. */
constexpr int kFormatPairGap = 30;
/* Buttons. kButtonWidth is the dialog's standard; the preset row's four are narrower so
   New/Update/Rename/Delete and the combo they act on share one line. Both are FRAME
   widths -- what you measure on screen -- and kButtonChrome converts to the content box a
   stylesheet width means: widgetcss.cpp gives QPushButton padding-left/right 5px and a
   1px border, so 5+5+1+1. */
constexpr int kButtonWidth    = 100;
constexpr int kPresetBtnWidth = 75;
constexpr int kButtonChrome   = 12;

/* Buttons are kButtonWidth wide unless asked otherwise -- the preset row's four are
   narrower, so they and the combo they act on fit one line. The global stylesheet's
   QPushButton min-width is the same 100, but as a CONTENT width, which is why an
   unguarded button in this dialog measures 112 (see memory
   project_global_pushbutton_minwidth). noFocus keeps the secondary buttons out of the tab
   order so Export stays the default.

   THE WIDTH HAS TO BE SAID IN THE BUTTON'S OWN STYLESHEET. Nothing else survives: Qt
   applies a stylesheet min-width by writing it onto the widget's minimumWidth when the
   button is polished, and that write always lands last -- after setFixedWidth here, and
   after an ensurePolished() meant to get ahead of it -- so a button asked for anything
   under the global rule just comes out at the global width. Setting min-width AND
   max-width on the button itself is the one instruction the re-polish cannot undo,
   because it is what the re-polish applies. (Setting only min-width: 0 undoes the floor
   but leaves each button at its own text width -- New 41, Rename 65.)

   A stylesheet width is the CONTENT box, so the padding and border come back on top:
   hence kButtonChrome. That is the one number here that has to agree with widgetcss.cpp;
   change the QPushButton padding there and these buttons move by the difference.

   fitText=true is for a caption that will not fit ("Template editor"): no width is
   imposed at all, so the caption sets it and the global min-width floors it.

   The 32px height is IngestDlg's, which this dialog is dressed to match. */
void sizeButton(QPushButton *b, bool noFocus = true, bool fitText = false,
                int width = kButtonWidth)
{
    if (fitText) {
        b->setMinimumWidth(b->sizeHint().width());
    }
    else {
        const int content = qMax(0, width - kButtonChrome);
        b->setStyleSheet(QString("QPushButton { min-width: %1px; max-width: %1px; }")
                             .arg(content));
    }
    b->setFixedHeight(32);
    if (noFocus) b->setFocusPolicy(Qt::NoFocus);
}

/* Make root's size hint current. A widget's layout caches what it measured of each child
   (QWidgetItemV2), and a nested widget's change reaches the cache only through a posted
   LayoutRequest -- which Qt delivers only to a VISIBLE widget. So in the constructor,
   before the first show, every group box still reports the height it had at its first
   measurement, part built: the sections came out ~400 px short and scrolled on a 4K
   screen. Activating each layout deepest first, then updateGeometry() on its widget,
   does by hand what those events would have. */
void refreshLayoutHints(QWidget *root)
{
    QList<QWidget*> ws = root->findChildren<QWidget*>();
    ws.prepend(root);
    for (int i = int(ws.size()) - 1; i >= 0; --i) {
        QWidget *w = ws.at(i);
        if (QLayout *l = w->layout()) {
            l->invalidate();
            l->activate();
        }
        w->updateGeometry();
    }
}

/* The thin rule dividing the settings from the footer's action row. */
QFrame *separatorLine(QWidget *parent)
{
    QFrame *line = new QFrame(parent);
    line->setFrameShape(QFrame::HLine);
    line->setStyleSheet("QFrame { border-color:" + G::disabledColor.name() + ";"
                        "border-width:0.5px; border-style:inset; }");
    return line;
}
} // namespace

ExportDlg::ExportDlg(ImageExporter *exporter,
                     ExportPresets *presets,
                     const QStringList &srcPaths,
                     const QString &currentPath,
                     QMap<QString, QString> &filenameTemplates,
                     Mode mode,
                     QWidget *parent)
    : QDialog(parent),
      exporter(exporter),
      presets(presets),
      srcPaths(srcPaths),
      currentPath(currentPath),
      filenameTemplates(filenameTemplates),
      mode(mode)
{
    setWindowTitle(tr("Export Images"));
    setModal(true);

    current = presets ? presets->readLast() : ExportSettings();
    /* No destination remembered yet: start in the source image's folder, which is the
       least surprising default and always writable if the source is. */
    if (current.folderPath.isEmpty() && !srcPaths.isEmpty())
        current.folderPath = QFileInfo(srcPaths.first()).dir().path();

    /* Before buildUi, not after: the sheet changes label and control metrics, and buildUi
       measures captions to line the File naming and Format grids up with each other. A
       stylesheet set on the dialog still reaches children created later, so nothing is
       lost by applying it first. */
    setStyleSheet(G::css);

    /* COLLAPSED BY DEFAULT (CollapsibleSections::restore): a first open shows every
       section closed, because on a small screen the expanded form runs off the bottom
       -- with the Expand All / Collapse All buttons under it. After that each section
       opens as the user last left it. */
    sections = new CollapsibleSections(this, "ExportDlg/collapsed");
    sections->onChanged = [this]() {
        syncSectionButtons();
        fitToContents();
    };
    buildUi();
    sections->restore();
    syncSectionButtons();
    /* Reopen as the last close left it: the selected preset (the form holds readLast,
       which is that preset's values plus any edits, so the preset is selected without
       being re-applied) and its modified state. A preset since deleted or renamed
       elsewhere simply is not found, leaving "(none)". */
    QString lastPreset;
    bool lastModified = false;
    if (presets) {
        lastPreset = presets->lastPreset(&lastModified);
        if (!presets->contains(lastPreset)) lastPreset.clear();
    }
    presetDirty = !lastPreset.isEmpty() && lastModified;
    reloadPresetCombo(lastPreset);
    /* The scope, when there is a choice to make. populating: restoring it is not an edit
       of the preset. */
    if (presets && srcPaths.count() > 1 && presets->lastCurrentOnly()) {
        populating = true;
        currentOnlyRadio->setChecked(true);
        populating = false;
    }
    settingsToUi();
    updateEnabledStates();
    updateExample();

    #ifdef Q_OS_WIN
        Win::setTitleBarColor(winId(), G::backgroundColor);
    #endif
    fitToContents();
}

void ExportDlg::fitToContents()
{
/*
    The dialog is a fixed-size form. Every field is either a fixed width or sized by the
    grid, so there is nothing a wider or taller window would show more of -- dragging it
    about would only pool space under the last section.

    The WIDTH is the design number (kDialogWidth). The HEIGHT is asked of the layout: the
    sizeHint is the height at which the trailing stretch contributes nothing, so the scope
    row keeps the same gap below it (to the footer rule) as above it. It also tracks what
    actually varies -- the mode, the font size, and what G::css adds to the controls.

    Which is why it is recomputed rather than set once in the constructor: the mode decides
    which sections exist. (Changing FORMAT does not change the height -- every control the
    format hides shares a row with one it cannot hide.) The height constraint has to be
    released before measuring, or the layout hands back the height already in force instead
    of the one the contents now want.

    COLLAPSIBLE SECTIONS AND SHORT SCREENS. The sections sit in formScroll, which is made
    exactly as tall as they want, so it normally shows no scroll bar and the dialog is
    measured as before. Opening or closing a section re-runs this. Only when the result
    is taller than the screen's usable height (1080p at 150% is ~690 logical px) is the
    scroll area shortened by the excess: the sections then scroll and the scope row and
    the Export button stay on screen. ScreenFit cannot do that for a fixed-height dialog,
    since it never shrinks a window below its minimum.

    ROOM FOR THE SCROLL BAR. When the sections do scroll, the dialog widens by the bar
    plus a gap, and the form keeps its design width beside it: the bar never sits on the
    group boxes' right edges. A transient (overlay) bar takes no viewport width, so there
    the form's right margin has to clear it instead.
*/
    setMinimumHeight(0);
    setMaximumHeight(QWIDGETSIZE_MAX);
    formScroll->setVerticalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    formBody->layout()->setContentsMargins(0, 0, 0, 0);
    setFixedWidth(kDialogWidth);

    ensurePolished();                    // the stylesheet's metrics, before measuring
    refreshLayoutHints(formBody);
    const int bodyH = formBody->sizeHint().height();
    formScroll->setFixedHeight(bodyH);
    layout()->activate();
    int h = qMax(sizeHint().height(), minimumSizeHint().height());

    /* The usable height, less an allowance for the window frame and title bar, which
       the dialog's own height does not include. */
    constexpr int kFrameAllowance = 40;
    const QScreen *scr = screen();
    const int avail = scr ? scr->availableGeometry().height() - kFrameAllowance : h;
    if (h > avail) {
        constexpr int kScrollGap = 10;
        QScrollBar *bar = formScroll->verticalScrollBar();
        const int barW = bar->sizeHint().width();
        const bool overlay = bar->style()->styleHint(QStyle::SH_ScrollBar_Transient,
                                                     nullptr, bar);
        formBody->layout()->setContentsMargins(0, 0, kScrollGap + (overlay ? barW : 0), 0);
        formScroll->setVerticalScrollBarPolicy(Qt::ScrollBarAlwaysOn);
        setFixedWidth(kDialogWidth + barW + kScrollGap);
        formScroll->setFixedHeight(qMax(120, bodyH - (h - avail)));
        layout()->activate();
        h = qMax(sizeHint().height(), minimumSizeHint().height());
    }
    if (G::isLogger)
        G::log("ExportDlg::fitToContents", QString("bodyH %1  h %2  avail %3")
                   .arg(bodyH).arg(h).arg(avail));
    setFixedHeight(h);
}

void ExportDlg::done(int r)
{
    if (presets) {
        presets->writeLastPreset(selectedPreset(), presetDirty);
        /* Only when the choice was offered: a one-image export says nothing about what
           the user wants for the next multi-image one. */
        if (srcPaths.count() > 1)
            presets->writeLastCurrentOnly(currentOnlyRadio->isChecked());
        presets->writeLast(current);     // last: it flushes all of the above to disk
    }
    QDialog::done(r);
}

void ExportDlg::showEvent(QShowEvent *event)
{
/*
    The constructor's fit ran before the dialog had a screen of its own (a parent on a
    second monitor) and before Qt polished it. showEvent precedes the window appearing,
    so re-fitting here is never seen as a jump.
*/
    fitToContents();
    QDialog::showEvent(event);
}

QVBoxLayout *ExportDlg::addSection(QVBoxLayout *lay, const QString &title,
                                   const QString &key)
{
    /*
        IngestDlg groups its settings in QGroupBoxes whose title font is two points up on
        the body text (it hardcodes 14 against a 12pt default; taking the delta instead
        keeps this right when the user changes Winnow's font size).

        The title font is set on the BOX, and a widget's font propagates to its children,
        so the controls would inherit the enlarged title size. The inner `body` widget
        resets to the dialog font to stop that.
    */
    QGroupBox *gb = new QGroupBox(title, this);
    QFont tf = gb->font();
    tf.setPointSize(font().pointSize() + 2);
    gb->setFont(tf);

    /* The title straddles the box's top border (widgetcss QGroupBox::title raises it by
       half a font size), so the first control needs clearance below the title text or it
       reads as crowding it. Scale the gap with the title font rather than hardcoding a
       pixel count, so it holds up when the user changes Winnow's font size. */
    const int topGap = tf.pointSize() + 6;

    QVBoxLayout *outer = new QVBoxLayout(gb);
    outer->setContentsMargins(10, topGap, 10, 10);
    QWidget *body = new QWidget(gb);
    body->setFont(font());               // undo the title size for the controls
    QVBoxLayout *inner = new QVBoxLayout(body);
    inner->setContentsMargins(0, 0, 0, 0);
    outer->addWidget(body);

    lay->addWidget(gb);
    if (key.isEmpty()) return inner;

    sections->add(gb, lay, key, [this, key]() { return summaryOf(key); });
    return inner;
}

void ExportDlg::syncSectionButtons()
{
    if (!expandAllBtn || !collapseAllBtn) return;
    const bool anyOpen = sections->anyOpen();
    const bool anyClosed = sections->anyClosed();
    expandAllBtn->setEnabled(anyClosed);
    collapseAllBtn->setEnabled(anyOpen);
    expandAllBtn->setToolTip(anyClosed ? tr("Open every section")
                                       : tr("Every section is already open"));
    collapseAllBtn->setToolTip(anyOpen ? tr("Close every section to a one-line summary")
                                       : tr("Every section is already closed"));
}

QString ExportDlg::summaryOf(const QString &key) const
{
/*
    What a closed section holds, in a line, from shown(): with an Embellish template the
    rows it decides say so rather than echo values the user cannot change here.
*/
    const ExportSettings v = shown();
    const bool embel   = !v.embellish.isEmpty();
    const bool tmplOut = embel && v.embellishUseTemplateOutput;
    const QString fromTemplate = tr("from template %1").arg(v.embellish);
    const QString sep = QString(" ") + QChar(0x00B7) + " ";    // a middle dot

    if (key == "Preset") {
        const QString name = selectedPreset();
        if (name.isEmpty()) return tr("(none)");
        return presetDirty ? name + sep + tr("modified") : name;
    }
    if (key == "Source")
        return v.source == ExportSettings::CameraPreview ? tr("Camera preview")
                                                         : tr("Original, with edits");
    if (key == "Embellish") {
        if (!embel) return tr("None");
        return v.embellish + (tmplOut ? sep + tr("template's export settings") : "");
    }
    if (key == "Destination") {
        QString d = v.dest == ExportSettings::SourceFolder ? tr("Source folder")
                  : v.dest == ExportSettings::SubfolderOfSource
                        ? tr("Source subfolder \"%1\"").arg(v.subfolderName)
                        : v.folderPath;
        return tmplOut ? d + sep + fromTemplate : d;
    }
    if (key == "Name") {
        const QStringList targets = targetPaths();
        QString n = exporter && !targets.isEmpty()
            ? QFileInfo(exporter->previewDestination(targets.first(), v)).fileName()
            : QString();
        return tmplOut ? n + sep + fromTemplate : n;
    }
    if (key == "Format") {
        const ExportFormat f = ExportFormats::find(v.format);
        QStringList parts{f.label};
        if (v.wantsLossless()) parts << tr("lossless");
        else if (f.hasQuality) parts << tr("quality %1").arg(v.quality);
        if (f.depth16 && mode == Mode::Develop) parts << tr("%1-bit").arg(v.bitDepth);
        if (spaceCombo) {
            const int idx = spaceCombo->findData(int(v.space));
            if (idx >= 0) parts << spaceCombo->itemText(idx);
        }
        if (v.copyMetadata) parts << tr("copy metadata");
        if (tmplOut) parts << fromTemplate;
        return parts.join(sep);
    }
    if (key == "Size") {
        if (embel) return tr("Set by template %1").arg(v.embellish);
        QString sz = v.sizing == ExportSettings::LongEdge
                         ? tr("Long edge %1 px").arg(v.longEdgePx)
                   : v.sizing == ExportSettings::FitInside
                         ? tr("Fit inside %1 x %2 px").arg(v.longEdgePx).arg(v.shortEdgePx)
                   : v.sizing == ExportSettings::Percent ? tr("%1 %").arg(v.percent)
                                                         : tr("Full size");
        if (v.sizing != ExportSettings::FullSize && v.dontEnlarge)
            sz += sep + tr("don't enlarge");
        return sz;
    }
    return QString();
}

void ExportDlg::buildUi()
{
    /* The sections scroll; the scope row and the footer below them do not. The scroll
       area is normally exactly as tall as the sections (fitToContents), so it shows no
       bar; it scrolls only when even the collapsed form is taller than the screen, so
       the Export button can never end up off the bottom of it. */
    QVBoxLayout *outerLay = new QVBoxLayout(this);
    formScroll = new QScrollArea(this);
    formScroll->setFrameShape(QFrame::NoFrame);
    formScroll->setWidgetResizable(true);
    formScroll->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    formScroll->setStyleSheet("QScrollArea { background: transparent; border: none; }");
    formScroll->viewport()->setAutoFillBackground(false);
    formBody = new QWidget;
    formBody->setAutoFillBackground(false);
    QVBoxLayout *lay = new QVBoxLayout(formBody);
    lay->setContentsMargins(0, 0, 0, 0);
    formScroll->setWidget(formBody);
    outerLay->addWidget(formScroll);

    /* ---- Preset section ---------------------------------------------------------------
       The preset controls act ON the rest of the dialog (they load and store the whole
       form) rather than being one of its settings, but they still get a group box like
       every other section -- its title names them, so no inline caption is needed. One
       row: the name and the four actions on it, with the name taking whatever width the
       actions leave. */
    QVBoxLayout *presetLay = addSection(lay, tr("Preset"), "Preset");

    QHBoxLayout *presetRow = new QHBoxLayout;
    presetRow->setSpacing(6);        // the four buttons read as one block of actions
    presetCombo = new QComboBox(this);
    /* Sized to what is left of the row once the state label and the four buttons have had
       theirs -- the preset NAME is the variable-length thing here, so it gets the slack.
       AdjustToContents would shrink it back to the longest name instead and is
       deliberately not used; an Expanding policy plus the layout stretch does it. */
    presetCombo->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
    presetCombo->setMinimumWidth(220);
    presetRow->addWidget(presetCombo, 1);
    /* "modified" appears when the form has been edited away from the selected preset.
       The combo keeps naming the preset (Update writes back to it), so this label is the
       only thing distinguishing "these are its settings" from "these started as its
       settings". */
    presetStateLab = new QLabel(tr("modified"), this);
    presetStateLab->setStyleSheet("QLabel { color:" + G::disabledColor.name() + ";"
                                  "font-style: italic; border: none; }");
    presetStateLab->setVisible(false);
    presetRow->addWidget(presetStateLab);   // trails the combo, before its buttons

    /* The actions sit on the SAME row as the name they act on: four short verbs against
       one combo read as one control, and the panel costs one line instead of two. */
    presetNewBtn    = new QPushButton(tr("New"), this);
    presetUpdateBtn = new QPushButton(tr("Update"), this);
    presetRenameBtn = new QPushButton(tr("Rename"), this);
    presetDeleteBtn = new QPushButton(tr("Delete"), this);
    for (QPushButton *b : {presetNewBtn, presetUpdateBtn, presetRenameBtn, presetDeleteBtn}) {
        sizeButton(b, /*noFocus*/true, /*fitText*/false, kPresetBtnWidth);
        presetRow->addWidget(b);
    }
    presetLay->addLayout(presetRow);

    presetNewBtn->setToolTip(tr("Save these settings as a new named export preset"));

    /* ---- Source ----
       Which pixels go out: the develop render, or a raw's embedded camera preview. Only
       a Develop export has the choice -- Save Preview as already IS the preview. The
       radios start on the field column like the Size group (see there for why a
       stand-in widget holds column 0 open); its width is only known once the captions
       below have been measured, so the alignment pass sets it. */
    QWidget *sourceCapCol = nullptr;
    QGridLayout *sourceGrid = nullptr;
    if (mode == Mode::Develop) {
        QVBoxLayout *sourceLay = addSection(lay, tr("Source"), "Source");
        developedRadio = new QRadioButton(tr("Original, with edits"), this);
        developedRadio->setToolTip(tr("Export each image, decoded at full size, with "
                                      "your edits applied"));
        cameraPreviewRadio = new QRadioButton(tr("Camera preview"), this);
        cameraPreviewRadio->setToolTip(tr("Export a raw file's embedded preview: the "
                                          "camera's own JPEG rendering, without your "
                                          "edits.\nRaw files only; other images "
                                          "export with edits."));
        sourceNoteLab = new QLabel(this);
        sourceNoteLab->setStyleSheet("QLabel { color:" + G::disabledColor.name() + "; }");
        QHBoxLayout *sourceRow = new QHBoxLayout;
        sourceRow->addWidget(developedRadio);
        sourceRow->addWidget(cameraPreviewRadio);
        sourceRow->addSpacing(12);
        sourceRow->addWidget(sourceNoteLab);
        sourceRow->addStretch(1);
        sourceCapCol = new QWidget(this);
        sourceGrid = new QGridLayout;
        sourceGrid->setContentsMargins(0, 0, 0, 0);
        sourceGrid->setColumnStretch(0, 0);
        sourceGrid->setColumnStretch(1, 1);
        sourceGrid->addWidget(sourceCapCol, 0, 0);
        sourceGrid->addLayout(sourceRow, 0, 1);
        sourceLay->addLayout(sourceGrid);
    }

    /* ---- Embellish ----
       Compose each image into an Embellish template (borders, texts, graphics) on its
       way out, from whatever the Source gives. On the field column like Source. The
       template sizes the image; its own Export settings are the default output, and the
       rows they decide are greyed with the reason in embelNoteLab. */
    QVBoxLayout *embelLay = addSection(lay, tr("Embellish"), "Embellish");
    embelCombo = new QComboBox(this);
    embelCombo->addItem(tr("None"), QString());
    const QStringList embelTemplates = presets ? presets->embellishTemplates()
                                               : QStringList();
    for (const QString &t : embelTemplates) embelCombo->addItem(t, t);
    embelCombo->setFixedWidth(kTemplateWidth);
    embelCombo->setToolTip(tr("Embellish each exported image with this template.\n"
                              "Templates are made in the Embellish editor."));
    embelUseOutputChk = new QCheckBox(tr("Use the template's export settings"), this);
    embelUseOutputChk->setToolTip(tr("Take the file type, quality, destination, suffix "
                                     "and metadata\nfrom the template's Export settings "
                                     "in the Embellish editor"));
    embelNoteLab = new QLabel(this);
    embelNoteLab->setStyleSheet("QLabel { color:" + G::disabledColor.name() + "; }");
    embelNoteLab->setWordWrap(true);
    QHBoxLayout *embelRow = new QHBoxLayout;
    embelRow->addWidget(embelCombo);
    embelRow->addSpacing(12);
    embelRow->addWidget(embelUseOutputChk);
    embelRow->addStretch(1);
    QWidget *embelCapCol = new QWidget(this);
    QGridLayout *embelGrid = new QGridLayout;
    embelGrid->setContentsMargins(0, 0, 0, 0);
    embelGrid->setColumnStretch(0, 0);
    embelGrid->setColumnStretch(1, 1);
    embelGrid->addWidget(embelCapCol, 0, 0, 2, 1);
    embelGrid->addLayout(embelRow, 0, 1);
    embelGrid->addWidget(embelNoteLab, 1, 1);
    embelLay->addLayout(embelGrid);

    /* ---- Destination ---- */
    QVBoxLayout *destLay = addSection(lay, tr("Destination"), "Destination");
    QGridLayout *dest = new QGridLayout;
    /* Widest to narrowest scope: the source folder itself, a subfolder of it, then
       somewhere else entirely. Only the last two need a field beside them. */
    sourceFolderRadio = new QRadioButton(tr("Source folder"), this);
    sourceFolderRadio->setToolTip(tr("Write beside the original files, in the folder they "
                                     "came from"));
    subfolderRadio = new QRadioButton(tr("Source subfolder"), this);
    subfolderRadio->setToolTip(tr("Write to a subfolder of the folder each image came "
                                  "from, created if it does not exist"));
    folderRadio    = new QRadioButton(tr("Folder"), this);
    subfolderEdit  = new QLineEdit(this);
    folderEdit     = new QLineEdit(this);
    selectFolderBtn = new QPushButton(tr("Select..."), this);
    sizeButton(selectFolderBtn);
    dest->addWidget(sourceFolderRadio, 0, 0);
    dest->addWidget(subfolderRadio, 1, 0);
    dest->addWidget(subfolderEdit,  1, 1);
    dest->addWidget(folderRadio,    2, 0);
    dest->addWidget(folderEdit,     2, 1);
    dest->addWidget(selectFolderBtn, 2, 2);
    dest->setColumnStretch(1, 1);
    destLay->addLayout(dest);
    /* Tooltip and enabled state both depend on the destination, so updateEnabledStates
       owns them -- it runs once from the constructor and on every edit. */
    addToViewChk = new QCheckBox(tr("Insert exported images without rescanning the folder"),
                                 this);
    destLay->addWidget(addToViewChk);

    /* ---- File naming ----
       This grid and the Format grid below share the same (caption, field, caption, field)
       shape, and the captions are collected as they are made so the two can be given
       matching column widths once both exist -- see the alignment pass after Format. */
    QVector<QLabel *> capCol0, capCol2;
    auto cap = [&](const QString &text, QVector<QLabel *> &into) {
        QLabel *l = new QLabel(text, this);
        /* RIGHT-aligned, because the caption column is pinned to the widest caption in
           either grid: left-aligned, every shorter caption ends somewhere different and
           leaves a ragged gap before its field. Flush right puts every caption the same
           small distance from the control it names, which is what ties the two
           together. */
        l->setAlignment(Qt::AlignRight | Qt::AlignVCenter);
        into.append(l);
        return l;
    };

    QVBoxLayout *nameLay = addSection(lay, tr("Name"), "Name");
    QGridLayout *name = new QGridLayout;
    /* Template and Suffix share one row on the Format group's four-column pattern
       (label, field, label, field) -- both name the output file, and neither needs the
       full width. */
    name->addWidget(cap(tr("Template:"), capCol0), 0, 0);
    templateCombo = new QComboBox(this);
    /* Exactly the templates, in the same order the token editor lists them -- the combo
       and the editor are two views of MW's one map and must not disagree. There is no
       synthetic "no template" entry: Ingest and Rename do not offer one either, and the
       one this dialog used to add ("Original file name") sat one space away from the
       real "Original filename" template that means the same thing. Keeping the original
       name IS that template. */
    if (filenameTemplates.isEmpty()) {        // same seed as IngestDlg and RenameFileDlg
        filenameTemplates["YYYY-MM-DD_XXXX"] = "{YYYY}-{MM}-{DD}_{XXXX}";
        filenameTemplates["Original filename"] = "{ORIGINAL FILENAME}";
    }
    for (auto it = filenameTemplates.cbegin(); it != filenameTemplates.cend(); ++it)
        templateCombo->addItem(it.key(), it.value());
    templateCombo->setFixedWidth(kTemplateWidth);
    name->addWidget(templateCombo, 0, 1);
    name->addWidget(cap(tr("Suffix:"), capCol2), 0, 2);
    suffixEdit = new QLineEdit(this);
    /* A suffix is a handful of characters ("_dev"), so it is sized to that rather than
       taking column 3's full share the way the combos in the Format grid below do. */
    suffixEdit->setFixedWidth(kSuffixWidth);
    name->addWidget(suffixEdit, 0, 3);
    name->addWidget(cap(tr("If the file exists:"), capCol0), 1, 0);
    QHBoxLayout *existsRow = new QHBoxLayout;
    overwriteRadio = new QRadioButton(tr("Overwrite"), this);
    uniqueRadio    = new QRadioButton(tr("Unique name"), this);
    skipRadio      = new QRadioButton(tr("Skip"), this);
    existsRow->addWidget(overwriteRadio);
    existsRow->addWidget(uniqueRadio);
    existsRow->addWidget(skipRadio);
    existsRow->addStretch(1);
    /* Through the trailing slack column (see the alignment pass): these two rows use the
       full width of the group, not just as far as the Suffix field. */
    name->addLayout(existsRow, 1, 1, 1, 4);
    /* The example and the editor that changes it share the last row: the example grows
       from the left, the button is pushed to the right edge of the group, where the
       Destination group's Select button also sits. */
    exampleLab = new QLabel(this);
    exampleLab->setStyleSheet("QLabel { color:" + G::disabledColor.name() + "; }");
    templateEditorBtn = new QPushButton(tr("Template editor"), this);
    sizeButton(templateEditorBtn, /*noFocus*/true, /*fitText*/true);
    QHBoxLayout *exampleRow = new QHBoxLayout;
    exampleRow->addWidget(exampleLab);
    exampleRow->addStretch(1);
    exampleRow->addWidget(templateEditorBtn);
    name->addLayout(exampleRow, 2, 1, 1, 4);
    nameLay->addLayout(name);

    /* ---- Format ---- */
    QVBoxLayout *fmtLay = addSection(lay, tr("Format"), "Format");
    QGridLayout *fmt = new QGridLayout;
    fmt->addWidget(cap(tr("Type:"), capCol0), 0, 0);
    typeCombo = new QComboBox(this);
    fmt->addWidget(typeCombo, 0, 1);
    depthCapLab = cap(tr("Depth:"), capCol2);
    fmt->addWidget(depthCapLab, 0, 2);
    depthCombo = new QComboBox(this);
    depthCombo->addItem(tr("8-bit"), 8);
    depthCombo->addItem(tr("16-bit"), 16);
    fmt->addWidget(depthCombo, 0, 3);
    fmt->addWidget(cap(tr("Space:"), capCol0), 1, 0);
    spaceCombo = new QComboBox(this);
    /* sRGB first: it is the safe default for anything shared or printed by a lab, and the
       wider two only pay off where the whole chain is managed. */
    spaceCombo->addItem("sRGB", int(OutputSpace::sRGB));
    spaceCombo->addItem("Display P3", int(OutputSpace::DisplayP3));
    spaceCombo->addItem("Adobe RGB", int(OutputSpace::AdobeRGB));
    spaceCombo->setToolTip(tr("sRGB is safest for the web and print labs. Display P3 and "
                              "Adobe RGB hold more color; use 16-bit with them."));
    fmt->addWidget(spaceCombo, 1, 1);
    compressionCapLab = cap(tr("Compression:"), capCol2);
    fmt->addWidget(compressionCapLab, 1, 2);
    compressionCombo = new QComboBox(this);
    compressionCombo->addItem(tr("LZW"), 1);
    compressionCombo->addItem(tr("None"), 0);
    fmt->addWidget(compressionCombo, 1, 3);
    /* One width per COLUMN, not one width for all four: two combos of a width read as a
       column, four different widths read as an accident. The column-1 pair is the wider
       one because that is where the long values live ("Display P3", "Adobe RGB").

       Getting either number to stick takes two things, because G::css gives EVERY
       QComboBox "min-width: 6em" and Qt applies a stylesheet min-width by writing it onto
       the widget's minimumWidth at polish -- always last, after anything set here, which
       is what floors an unguarded combo at about 130.

       (1) Clear that floor in the combo's OWN sheet, so the re-polish writes 0 instead.
       On its own that would leave the combo at its text width, since nothing is left to
       hold it open. (2) The pinned grid column supplies the width instead: the column is
       exactly kTypeWidth / kFormatWidth, the combo is Expanding, and setFixedWidth caps
       it there -- a maximum, unlike a minimum, is not something the stylesheet touches.

       The buttons cannot do this (no column to pin), so sizeButton states its width in
       the sheet itself. Note that 130 is only what the floor HAPPENS to be at the dev
       font and DPI -- 6em is not 130px anywhere else. */
    for (QComboBox *c : {typeCombo, spaceCombo}) {
        c->setStyleSheet("QComboBox { min-width: 0px; }");
        c->setFixedWidth(kTypeWidth);
    }
    for (QComboBox *c : {depthCombo, compressionCombo}) {
        c->setStyleSheet("QComboBox { min-width: 0px; }");
        c->setFixedWidth(kFormatWidth);
    }
    /* Quality shares the Type row with Depth, in the same cells: quality is the lossy
       formats' setting (JPEG, HEIC) and depth the lossless ones' (PNG, TIFF) -- see the
       table in Export/exportsettings.h -- so the group is two rows for every format
       instead of three with a hole in it, and the slider gets the width Depth's 100px
       combo would waste. A format with BOTH (JPEG XL: 16-bit and lossy) keeps Quality
       there and moves Depth down beside Space, into Compression's cells (TIFF's alone),
       with Lossless after it (placeDepth, from updateEnabledStates):

           Type:  [JPEG XL ]   Quality: slider-------------
           Space: [sRGB    ]     Depth: [16-bit]  [] Lossless */
    losslessChk = new QCheckBox(tr("Lossless"), this);
    fmt->addWidget(losslessChk, 1, 4);
    qualityCapLab = cap(tr("Quality:"), capCol2);
    qualitySlider = new QSlider(Qt::Horizontal, this);
    qualitySlider->setRange(1, 100);
    qualityLab = new QLabel(this);
    qualityLab->setMinimumWidth(30);
    /* Slider and its value travel together, from the field column out through the slack
       column to the right edge of the group. */
    QHBoxLayout *qualityBox = new QHBoxLayout;
    qualityBox->addWidget(qualitySlider, 1);
    qualityBox->addWidget(qualityLab);
    fmt->addWidget(qualityCapLab, 0, 2);
    fmt->addLayout(qualityBox, 0, 3, 1, 2);
    formatGrid = fmt;
    depthRow = 0;
    fmtLay->addLayout(fmt);

    /* ---- Align the File naming and Format grids --------------------------------------
       They are separate layouts in separate group boxes, so nothing lines their columns
       up by itself. Both are (caption, field, caption, field), and both boxes are the
       same width with the same margins, so every column is pinned to a width shared by
       both grids and ALL the leftover is parked in one column both grids can spare.

       WHICH COLUMN TAKES THE SLACK IS THE WHOLE TRICK, and it must not be one of the four.
       Stretch on the field columns 1 and 3 does not work, however equal: the fields are
       fixed-width, so a stretchy field column cannot use the space it is handed, and
       QGridLayout passes the leftover on to whatever CAN grow -- the caption columns. The
       two grids have different field widths (290 + 165 against 130 + 100), so they had
       different leftovers to pass on and their caption columns came out different widths.
       That is what put Type and Space right of Template even with both caption columns
       pinned to the same minimum. Stretching the middle caption column instead has the
       same failing in reverse: it pushes the second pair out to the right edge, leaving a
       chasm between the two pairs that grows with the dialog.

       So the slack goes in a FIFTH column, empty, past the last field. Columns 0 to 3 then
       sit at exactly their pinned widths: column 0 is the shared caption width, so Type
       and Space start on the same x as Template, and each second pair follows its OWN
       first field -- Suffix after the 290px template combo, Depth and Compression after
       the 130px type combo -- rather than being flung to the right edge. The two rows that
       are meant to use the whole width (the exists radios, the example + editor button)
       span into the slack column to keep it. */
    /* ensurePolished before measuring: a caption's size hint is not final until the style
       and the stylesheet have been applied to it, and that otherwise happens later, on
       the first layout pass -- leaving this measurement short and every width derived
       from it wrong by the difference. */
    auto widestCap = [](const QVector<QLabel *> &labs) {
        int w = 0;
        for (QLabel *l : labs) {
            l->ensurePolished();
            w = qMax(w, l->sizeHint().width());
        }
        return w;
    };
    const int capW0 = widestCap(capCol0);
    const int capW2 = widestCap(capCol2);
    /* Fix every caption AT that width, rather than only pinning the column minimum to it.
       A minimum is a floor, so the column could still come out wider than capW0 if some
       caption asked for more, and then anything that lines up by arithmetic instead of by
       being in the grid (the Size group below) would be out by the difference. Fixed
       captions make the column exactly capW0 in every grid. None is clipped: capW0 is the
       widest of them. */
    for (QLabel *l : capCol0) l->setFixedWidth(capW0);
    for (QLabel *l : capCol2) l->setFixedWidth(capW2);
    /* Fixing the width means the label no longer fills its cell, and a layout item that
       cannot fill its cell sits at the LEFT of it unless told otherwise -- parking the
       caption at the far side of any column wider than the caption (the Format group's
       column wider than the caption) instead of against the field it names.
       Aligning the ITEM right puts the label back on the field; the label's own
       right-aligned text then has nowhere left to go. setAlignment ignores a widget that
       is not in that layout, so both grids can be offered every caption. */
    for (QGridLayout *g : {name, fmt})
        for (const QVector<QLabel *> &caps : {capCol0, capCol2})
            for (QLabel *l : caps) g->setAlignment(l, Qt::AlignRight | Qt::AlignVCenter);
    /* Whatever gap the style gave the first grid, both grids use -- a caption column of
       the same width still puts the fields on different x if the gap after it differs. */
    const int colGap = name->horizontalSpacing();
    for (QGridLayout *g : {name, fmt}) {
        g->setContentsMargins(0, 0, 0, 0);
        g->setHorizontalSpacing(colGap);
        g->setColumnMinimumWidth(0, capW0);
        g->setColumnMinimumWidth(2, capW2);
        for (int c = 0; c < 4; ++c) g->setColumnStretch(c, 0);
        g->setColumnStretch(4, 1);          // the empty column that takes the slack
    }
    /* The field columns are pinned to the field, not left to its size hint: the
       stylesheet has a say in that hint (see the combo widths above), and a column
       narrower than its field would shrink the field with it. */
    name->setColumnMinimumWidth(1, kTemplateWidth);
    name->setColumnMinimumWidth(3, kSuffixWidth);
    fmt->setColumnMinimumWidth(1, kTypeWidth);
    fmt->setColumnMinimumWidth(3, kFormatWidth);
    /* The gap between the sets widens column 2; its captions are right-aligned in it
       (the alignment pass above, and placeDepth), so it lands before "Compression:", not
       between a caption and its control. */
    fmt->setColumnMinimumWidth(2, capW2 + kFormatPairGap);

    /* ---- One vertical rhythm across all three settings grids -------------------------
       A grid row is as tall as the tallest thing in it, so left alone the rows step
       about: Destination's first row holds only a radio (short), its last holds the
       Select button (tall), while File naming and Format are all combos and fields.
       Different row HEIGHTS read as different spacing even though the gap between
       rows is the same everywhere.

       The FIELDS set that height -- a line edit or a combo, which is what File naming and
       Format are made of and what already looked right. Deliberately NOT the tallest
       control in the dialog: sizeButton() gives Select a fixed 32 in Ingest style, and
       pinning every row to that stretches all three groups out. The button is refitted to
       the row instead, so it stops driving the geometry.

       (A fixed height does not show up in sizeHint(), which is what left the Select row
       taller than the two above it even after the rows were pinned -- hence measuring the
       larger of the hint and the enforced minimum.)

       Grids only, deliberately. The checkbox rows sit in the group boxes' own vertical
       layouts, where the standard gap already reads right against a pinned row. */
    auto effectiveH = [](QWidget *w) {
        return qMax(w->sizeHint().height(), w->minimumHeight());
    };
    int rowH = 0;
    for (QWidget *w : {static_cast<QWidget*>(subfolderEdit),
                       static_cast<QWidget*>(templateCombo),
                       static_cast<QWidget*>(typeCombo)})
        rowH = qMax(rowH, effectiveH(w));
    selectFolderBtn->setFixedHeight(rowH);      // fit the row, do not define it
    templateEditorBtn->setFixedHeight(rowH);    // ditto: keep the Example row's height
    for (QGridLayout *g : {dest, name, fmt})
        for (int r = 0; r < g->rowCount(); ++r)
            g->setRowMinimumHeight(r, rowH);
    copyMetadataChk = new QCheckBox(tr("Copy metadata from the original"), this);
    copyMetadataChk->setToolTip(tr("Copy the camera and caption information into the "
                                   "exported file. Slows export a little."));
    embedThumbChk = new QCheckBox(tr("Embed thumbnail"), this);
    QHBoxLayout *metaRow = new QHBoxLayout;
    metaRow->addWidget(copyMetadataChk);
    metaRow->addWidget(embedThumbChk);
    metaRow->addStretch(1);
    /* In the grid, on the field column, so these two line up with the combos above them:
       they are settings like the combos, not a heading for the group. Placed in the GRID
       rather than indented by hand in the section layout -- an indent of "caption column
       plus gap" is arithmetic that has to agree with what the style and stylesheet
       actually did to the caption, and it came out a few pixels short. Let the grid put
       the row where its own column 1 is.

       Added AFTER the row-height pass above deliberately: that pass pinned the rows the
       grid had then, so this one keeps its natural height instead of a field's. */
    fmt->addLayout(metaRow, 2, 1, 1, 4);

    /* ---- Image sizing ---- */
    QVBoxLayout *sizeLay = addSection(lay, tr("Size"), "Size");
    QHBoxLayout *size = new QHBoxLayout;
    /* A dropdown of modes, then the chosen mode's parameters on the same row. The item
       order is the menu's, not the enum's: FitInside was appended to the persisted enum
       but reads best beside Fit long edge. */
    sizeCombo = new QComboBox(this);
    sizeCombo->addItem(tr("Full size"), int(ExportSettings::FullSize));
    sizeCombo->addItem(tr("Fit long edge"), int(ExportSettings::LongEdge));
    sizeCombo->addItem(tr("Fit inside"), int(ExportSettings::FitInside));
    sizeCombo->addItem(tr("Percent"), int(ExportSettings::Percent));
    sizeCombo->setItemData(0, tr("Write the image at its own size"), Qt::ToolTipRole);
    sizeCombo->setItemData(1, tr("Scale so the long side is the size given"),
                           Qt::ToolTipRole);
    sizeCombo->setItemData(2, tr("Scale to fit inside a long edge x short edge box, "
                                 "turned to the image's orientation, so neither side "
                                 "is larger than its limit"), Qt::ToolTipRole);
    sizeCombo->setItemData(3, tr("Scale both sides by a percentage"), Qt::ToolTipRole);
    longEdgeLab = new QLabel(tr("Long edge"), this);
    longEdgeSpin = new QSpinBox(this);
    longEdgeSpin->setRange(16, 60000);
    longEdgeSpin->setSuffix(" px");
    shortEdgeLab = new QLabel(tr("Short edge"), this);
    shortEdgeSpin = new QSpinBox(this);
    shortEdgeSpin->setRange(16, 60000);
    shortEdgeSpin->setSuffix(" px");
    percentSpin = new QSpinBox(this);
    percentSpin->setRange(1, 100);
    percentSpin->setSuffix(" %");
    /* The spins share one width so the row does not jump as modes change. */
    const int sizeSpinW = qMax(longEdgeSpin->sizeHint().width(),
                               percentSpin->sizeHint().width());
    for (QSpinBox *sp : {longEdgeSpin, shortEdgeSpin, percentSpin})
        sp->setFixedWidth(sizeSpinW);
    size->addWidget(sizeCombo);
    size->addSpacing(colGap);
    size->addWidget(longEdgeLab);
    size->addWidget(longEdgeSpin);
    size->addSpacing(colGap);
    size->addWidget(shortEdgeLab);
    size->addWidget(shortEdgeSpin);
    size->addWidget(percentSpin);
    size->addStretch(1);
    dontEnlargeChk = new QCheckBox(tr("Don't enlarge"), this);
    dontEnlargeChk->setToolTip(tr("Never scale an image UP to reach the target size"));
    /* Both rows start on the field column, like the Format group's checkboxes, so the
       whole dialog has one left edge for controls and one for captions. This group has no
       captions of its own, so it borrows the geometry: a column 0 of exactly the caption
       width (the captions are fixed to it -- see the alignment pass) and the same column
       gap.

       That column is held open by a WIDGET, not by a column minimum alone. QGridLayout
       puts its column spacing between columns that hold something, so a column 0 that is
       merely wide starts column 1 a whole gap to the left of where the other groups start
       theirs -- which is exactly how far out this group was. A stand-in widget makes the
       column occupied, and the gap lands like everywhere else. */
    QWidget *sizeCapCol = new QWidget(this);
    sizeCapCol->setFixedWidth(capW0);
    QGridLayout *sizeGrid = new QGridLayout;
    sizeGrid->setContentsMargins(0, 0, 0, 0);
    sizeGrid->setHorizontalSpacing(colGap);
    sizeGrid->setColumnMinimumWidth(0, capW0);
    sizeGrid->setColumnStretch(0, 0);
    sizeGrid->setColumnStretch(1, 1);
    sizeGrid->addWidget(sizeCapCol, 0, 0, 2, 1);
    sizeGrid->addLayout(size, 0, 1);
    sizeGrid->addWidget(dontEnlargeChk, 1, 1);
    sizeLay->addLayout(sizeGrid);
    if (sourceGrid) {                    // the Source group, on the same geometry
        sourceCapCol->setFixedWidth(capW0);
        sourceGrid->setHorizontalSpacing(colGap);
        sourceGrid->setColumnMinimumWidth(0, capW0);
    }
    embelCapCol->setFixedWidth(capW0);   // and the Embellish group
    embelGrid->setHorizontalSpacing(colGap);
    embelGrid->setColumnMinimumWidth(0, capW0);

    /* ---- Scope ----
       What gets exported, not how, so it sits outside the settings group boxes -- last,
       just above the footer, where it reads as part of the decision to press Export
       rather than as another setting the preset would carry. */
    QHBoxLayout *scopeRow = new QHBoxLayout;
    countLab = new QLabel(this);
    scopeRow->addWidget(countLab);
    scopeRow->addStretch(1);
    allSelectedRadio = new QRadioButton(tr("All selected"), this);
    currentOnlyRadio = new QRadioButton(tr("Current image only"), this);
    allSelectedRadio->setChecked(true);
    scopeRow->addWidget(allSelectedRadio);
    scopeRow->addWidget(currentOnlyRadio);
    /* After the export: a standing choice of the dialog's, not part of a preset, so it
       sits outside the sections and toggling it never marks a preset modified. Saved at
       once in G::settings; MW::onExportFinished acts on it. */
    openFolderChk = new QCheckBox(tr("Open export folder when finished"), this);
    openFolderChk->setToolTip(tr("When the export finishes, Winnow goes to the export "
                                 "folder: Folders, Browse, that folder loaded. Not saved "
                                 "with presets: it applies to every export."));
    openFolderChk->setChecked(G::settings &&
        G::settings->value(ExportSettings::kOpenFolderKey, false).toBool());
    connect(openFolderChk, &QCheckBox::toggled, this, [](bool on) {
        if (G::settings) G::settings->setValue(ExportSettings::kOpenFolderKey, on);
    });
    scopeRow->addSpacing(20);
    scopeRow->addWidget(openFolderChk);
    outerLay->addSpacing(6);          // detach the row from the Image sizing box above
    outerLay->addLayout(scopeRow);
    /* One image selected: the choice is meaningless, so do not offer it. */
    const bool oneOnly = srcPaths.count() < 2;
    allSelectedRadio->setVisible(!oneOnly);
    currentOnlyRadio->setVisible(!oneOnly);
    countLab->setText(oneOnly ? tr("1 image")
                              : tr("%1 selected images").arg(srcPaths.count()));

    outerLay->addStretch(1);

    /* ---- Footer: buttons ----
       Closed off from the settings above by its own rule, so the action row reads as the
       end of the dialog rather than as a continuation of the scope row. IngestDlg does the
       same (its full-width Line above the Cancel / OK pair). The group boxes already close
       themselves, but the rule still separates the settings from the actions. */
    outerLay->addSpacing(6);
    outerLay->addWidget(separatorLine(this));
    outerLay->addSpacing(6);

    QHBoxLayout *foot = new QHBoxLayout;
    exportBtn = new QPushButton(tr("Export"), this);
    exportBtn->setDefault(true);
    closeBtn  = new QPushButton(tr("Cancel"), this);
    /* Export keeps its focus (it is the default button); Cancel does not need it. */
    sizeButton(exportBtn, /*noFocus*/false);
    sizeButton(closeBtn);
    exportBtn->setToolTip(tr("Export the images with these settings. The dialog closes "
                             "and progress shows in the status bar."));
    closeBtn->setToolTip(tr("Close without exporting"));
    expandAllBtn   = new QPushButton(tr("Expand All"), this);
    collapseAllBtn = new QPushButton(tr("Collapse All"), this);
    sizeButton(expandAllBtn);
    sizeButton(collapseAllBtn);
    connect(expandAllBtn, &QPushButton::clicked, this, [this]() { sections->setAllOpen(true); });
    connect(collapseAllBtn, &QPushButton::clicked, this,
            [this]() { sections->setAllOpen(false); });
    foot->addWidget(expandAllBtn);
    foot->addWidget(collapseAllBtn);
    foot->addStretch(1);
    foot->addWidget(closeBtn);
    foot->addWidget(exportBtn);
    outerLay->addLayout(foot);

    loadFormats();

    /* ---- Connections ---- */
    connect(selectFolderBtn, &QPushButton::clicked, this, &ExportDlg::onSelectFolder);
    connect(templateEditorBtn, &QPushButton::clicked, this, &ExportDlg::onTemplateEditor);
    connect(exportBtn, &QPushButton::clicked, this, &ExportDlg::onExportClicked);
    connect(closeBtn,  &QPushButton::clicked, this, &QDialog::reject);

    connect(presetCombo, &QComboBox::currentIndexChanged, this, &ExportDlg::onPresetChosen);
    connect(presetNewBtn,    &QPushButton::clicked, this, &ExportDlg::onPresetNew);
    connect(presetUpdateBtn, &QPushButton::clicked, this, &ExportDlg::onPresetUpdate);
    connect(presetRenameBtn, &QPushButton::clicked, this, &ExportDlg::onPresetRename);
    connect(presetDeleteBtn, &QPushButton::clicked, this, &ExportDlg::onPresetDelete);

    /* Every setting control funnels through one handler: pull the UI into `current`,
       re-evaluate what the format allows, refresh the example, and mark the preset
       modified.

       The selection is deliberately KEPT. Clearing the combo back to "(none)" here would
       destroy the only record of which preset Update should write to, making Update
       unreachable in the exact situation it exists for -- you can only want it after
       editing, and editing is what would have cleared it. */
    auto onEdited = [this]() {
        if (populating) return;
        uiToSettings();
        updateEnabledStates();
        updateExample();
        setPresetDirty(true);
    };
    for (QRadioButton *r : {sourceFolderRadio, subfolderRadio, folderRadio,
                            overwriteRadio, uniqueRadio,
                            skipRadio,
                            allSelectedRadio, currentOnlyRadio})
        connect(r, &QRadioButton::toggled, this, onEdited);
    if (mode == Mode::Develop)
        for (QRadioButton *r : {developedRadio, cameraPreviewRadio})
            connect(r, &QRadioButton::toggled, this, onEdited);
    for (QLineEdit *e : {subfolderEdit, folderEdit, suffixEdit})
        connect(e, &QLineEdit::textChanged, this, onEdited);
    for (QCheckBox *c : {addToViewChk, copyMetadataChk, embedThumbChk, dontEnlargeChk,
                         losslessChk})
        connect(c, &QCheckBox::toggled, this, onEdited);
    for (QComboBox *c : {templateCombo, typeCombo, depthCombo, spaceCombo, compressionCombo,
                         sizeCombo})
        connect(c, &QComboBox::currentIndexChanged, this, onEdited);
    for (QSpinBox *sp : {longEdgeSpin, shortEdgeSpin, percentSpin})
        connect(sp, &QSpinBox::valueChanged, this, onEdited);
    connect(qualitySlider, &QSlider::valueChanged, this, [this, onEdited](int v) {
        qualityLab->setText(QString::number(v));
        onEdited();
    });
    connect(embelCombo, &QComboBox::currentIndexChanged, this,
            &ExportDlg::onEmbellishEdited);
    connect(embelUseOutputChk, &QCheckBox::toggled, this, &ExportDlg::onEmbellishEdited);
}

ExportSettings ExportDlg::shown() const
{
    return presets ? presets->effective(current) : current;
}

void ExportDlg::onEmbellishEdited()
{
/*
    The template or its checkbox changes which rows show the user's own values and which
    the template's, so the whole form is re-shown, not just re-read.
*/
    if (populating) return;
    uiToSettings();
    settingsToUi();
    updateEnabledStates();
    updateExample();
    setPresetDirty(true);
    fitToContents();                     // the note below the template comes and goes
}

void ExportDlg::loadFormats()
{
    QSignalBlocker block(typeCombo);
    typeCombo->clear();
    const QVector<ExportFormat> fmts = ExportFormats::available();
    for (const ExportFormat &f : fmts) typeCombo->addItem(f.label, f.key);
    if (typeCombo->count() == 0)          // no writer plugins at all: should not happen
        typeCombo->addItem("JPEG", "jpg");
}

void ExportDlg::settingsToUi()
{
    populating = true;
    /* The rows show what will be exported, so with an Embellish template the template's
       values; `current` keeps the user's own underneath (see uiToSettings). */
    /* A remembered template deleted since in the editor reads as None, and is None. */
    int eIdx = embelCombo->findData(current.embellish);
    if (eIdx < 0) { current.embellish.clear(); eIdx = 0; }
    const ExportSettings v = shown();

    embelCombo->setCurrentIndex(eIdx);
    embelUseOutputChk->setChecked(current.embellishUseTemplateOutput);

    if (mode == Mode::Develop) {
        developedRadio->setChecked(v.source == ExportSettings::Developed);
        cameraPreviewRadio->setChecked(v.source == ExportSettings::CameraPreview);
    }

    sourceFolderRadio->setChecked(v.dest == ExportSettings::SourceFolder);
    subfolderRadio->setChecked(v.dest == ExportSettings::SubfolderOfSource);
    folderRadio->setChecked(v.dest == ExportSettings::ChosenFolder);
    subfolderEdit->setText(v.subfolderName);
    folderEdit->setText(v.folderPath);
    addToViewChk->setChecked(v.addToFolderView);

    /* The template combo stores the token string as item data. A stored template that no
       longer exists -- deleted since the preset was saved -- and the empty one that older
       settings used for "no template" both fall back to whichever template keeps the
       original name, and failing that to the first one there is. */
    int tIdx = templateCombo->findData(v.tokenTemplate);
    if (tIdx < 0) tIdx = templateCombo->findData(QString("{ORIGINAL FILENAME}"));
    templateCombo->setCurrentIndex(qMax(0, tIdx));
    suffixEdit->setText(v.suffix);
    overwriteRadio->setChecked(v.exists == ExportSettings::Overwrite);
    uniqueRadio->setChecked(v.exists == ExportSettings::UniqueName);
    skipRadio->setChecked(v.exists == ExportSettings::Skip);

    int fIdx = typeCombo->findData(v.format);
    if (fIdx < 0) fIdx = 0;                       // stored format not writable here
    typeCombo->setCurrentIndex(fIdx);
    depthCombo->setCurrentIndex(v.bitDepth == 16 ? 1 : 0);
    spaceCombo->setCurrentIndex(qMax(0, spaceCombo->findData(int(v.space))));
    compressionCombo->setCurrentIndex(v.tiffCompression == 0 ? 1 : 0);
    qualitySlider->setValue(v.quality);
    qualityLab->setText(QString::number(v.quality));
    losslessChk->setChecked(v.lossless);
    copyMetadataChk->setChecked(v.copyMetadata);
    embedThumbChk->setChecked(v.embedThumbnail);

    sizeCombo->setCurrentIndex(qMax(0, sizeCombo->findData(int(v.sizing))));
    longEdgeSpin->setValue(v.longEdgePx);
    shortEdgeSpin->setValue(v.shortEdgePx);
    percentSpin->setValue(v.percent);
    dontEnlargeChk->setChecked(v.dontEnlarge);

    populating = false;
}

void ExportDlg::uiToSettings()
{
    /* Rows showing the Embellish template's values (settingsToUi) are not the user's, so
       they are not read back: `current` keeps the user's own for when the template is
       cleared. Decided on the template in force when they were shown, and the Embellish
       controls are read LAST, so a change of template takes effect on the next show. */
    const bool embel   = !current.embellish.isEmpty();
    const bool tmplOut = embel && current.embellishUseTemplateOutput;

    /* Preview mode has no Source group: whatever was stored is carried through
       untouched, so a Save Preview as never rewrites the Develop export's choice. */
    if (mode == Mode::Develop)
        current.source = cameraPreviewRadio->isChecked() ? ExportSettings::CameraPreview
                                                         : ExportSettings::Developed;
    current.addToFolderView = addToViewChk->isChecked();
    current.tiffCompression = compressionCombo->currentData().toInt();

    if (!tmplOut) {
        current.dest = sourceFolderRadio->isChecked() ? ExportSettings::SourceFolder
                     : subfolderRadio->isChecked()    ? ExportSettings::SubfolderOfSource
                                                      : ExportSettings::ChosenFolder;
        current.subfolderName = subfolderEdit->text();
        current.folderPath = folderEdit->text();

        /* Empty when there are no templates at all (every one deleted in the editor),
           which the engine already reads as "keep the original base name". */
        current.tokenTemplate = templateCombo->currentData().toString();
        current.suffix = suffixEdit->text();
        current.exists = overwriteRadio->isChecked() ? ExportSettings::Overwrite
                       : skipRadio->isChecked()      ? ExportSettings::Skip
                                                     : ExportSettings::UniqueName;

        current.format = typeCombo->currentData().toString();
        current.quality = qualitySlider->value();
        current.lossless = losslessChk->isChecked();
        current.copyMetadata = copyMetadataChk->isChecked();
        current.embedThumbnail = embedThumbChk->isChecked();
    }

    if (!embel) {
        current.bitDepth = depthCombo->currentData().toInt();
        current.space = OutputSpace(spaceCombo->currentData().toInt());
        current.sizing = ExportSettings::Size(sizeCombo->currentData().toInt());
        current.longEdgePx = longEdgeSpin->value();
        current.shortEdgePx = shortEdgeSpin->value();
        current.percent = percentSpin->value();
        current.dontEnlarge = dontEnlargeChk->isChecked();
    }

    current.embellish = embelCombo->currentData().toString();
    current.embellishUseTemplateOutput = embelUseOutputChk->isChecked();
}

void ExportDlg::placeDepth(int row)
{
    if (!formatGrid || row == depthRow) return;
    formatGrid->removeWidget(depthCapLab);
    formatGrid->removeWidget(depthCombo);
    /* re-adding drops the alignment the alignment pass gave the caption: without it
       the caption sits at the left of its cell and stretches to the row's height */
    formatGrid->addWidget(depthCapLab, row, 2, Qt::AlignRight | Qt::AlignVCenter);
    formatGrid->addWidget(depthCombo, row, 3);
    depthRow = row;
}

void ExportDlg::updateEnabledStates()
{
    const ExportSettings v = shown();
    const ExportFormat f = ExportFormats::find(v.format);

    /* Only what the format can actually do is SHOWN -- caption and control both. A greyed
       row still reads as something that could be switched on, and a format that simply
       has no such setting (JPEG has no compression choice, PNG no quality) has nothing
       to turn on. Nothing here names a format: the table in Export/exportsettings.h
       says what each one supports.

       Bit depth is also a develop-render property: the preview pixel source hands over an
       8-bit browse image, so offering 16-bit there would be a lie. */
    const bool showDepth   = f.depth16 && mode == Mode::Develop;
    const bool showQuality = f.hasQuality;
    const bool showComp    = f.hasTiffComp;
    depthCapLab->setVisible(showDepth);
    depthCombo->setVisible(showDepth);
    compressionCapLab->setVisible(showComp);
    compressionCombo->setVisible(showComp);
    if (showDepth) placeDepth(showQuality ? 1 : 0);
    losslessChk->setVisible(f.hasLossless);
    qualityCapLab->setVisible(showQuality);
    qualitySlider->setVisible(showQuality);
    qualityLab->setVisible(showQuality);
    /* No re-measure needed: every one of these shares a row with Type or Space, which
       never hide, so hiding or moving them cannot change the form's height. */
    spaceCombo->setEnabled(spaceCombo->count() > 1);

    /* Camera preview means something only for a raw. With none in the export it is
       greyed, the CHECKED state left alone like addToViewChk's below, and the note says
       why; with some, the note says how many will be developed regardless. Counted on
       targetPaths because the scope radios change what is exported. */
    if (mode == Mode::Develop) {
        const QStringList targets = targetPaths();
        int raws = 0;
        if (exporter)
            for (const QString &p : targets)
                if (exporter->isRaw(p)) ++raws;
        cameraPreviewRadio->setEnabled(raws > 0);
        QString note;
        if (raws == 0)
            note = targets.count() == 1 ? tr("Camera preview is for raw files only")
                                        : tr("No raw files: camera preview is for raw "
                                             "files only");
        else if (current.source == ExportSettings::CameraPreview && raws < targets.count())
            note = tr("%1 of %2 are not raw and will export with edits")
                       .arg(targets.count() - raws).arg(targets.count());
        sourceNoteLab->setText(note);
    }

    subfolderEdit->setEnabled(subfolderRadio->isChecked());
    folderEdit->setEnabled(folderRadio->isChecked());
    selectFolderBtn->setEnabled(folderRadio->isChecked());

    /* This choice only means anything when the export lands in a folder Winnow already
       has open -- either way the new files END UP visible, so what it really picks is
       insert-in-place vs a folder rescan. The CHECKED state is left alone while disabled:
       it is the destination that made it irrelevant, and pointing at a loaded folder
       again should restore the user's choice rather than silently having cleared it. */
    /* In the Library an export inside the catalog scope always joins the loaded set
       (MW::onExportFinished), so there is no insert-or-rescan choice to make. */
    const bool library = G::scope == G::Scope::Catalog;
    const bool destLoaded = !library &&
        exporter && exporter->willTouchLoadedFolder(targetPaths(), v);
    addToViewChk->setEnabled(destLoaded);
    addToViewChk->setToolTip(
        library ? tr("In the Library, exported images inside the catalog scope are always "
                     "added and the current filter is applied to them")
        : destLoaded ? tr("Show the exported files right away, keeping your place.\n"
                          "Unticked, the folder is reloaded instead.")
                     : tr("The destination folder is not open in Winnow, so there is "
                          "nothing to insert into"));

    /* Only the shown size mode's parameters are on the row. Read from the COMBO, not
       current.sizing: with an Embellish template the combo shows the template's Full
       size (shown()) while current keeps the user's own choice. */
    const auto sizeMode = ExportSettings::Size(sizeCombo->currentData().toInt());
    const bool byEdge = sizeMode == ExportSettings::LongEdge ||
                        sizeMode == ExportSettings::FitInside;
    longEdgeLab->setVisible(byEdge);
    longEdgeSpin->setVisible(byEdge);
    shortEdgeLab->setVisible(sizeMode == ExportSettings::FitInside);
    shortEdgeSpin->setVisible(sizeMode == ExportSettings::FitInside);
    percentSpin->setVisible(sizeMode == ExportSettings::Percent);
    dontEnlargeChk->setEnabled(sizeMode != ExportSettings::FullSize);
    dontEnlargeChk->setToolTip(sizeMode == ExportSettings::FullSize
        ? tr("Full size never scales an image, so there is nothing to enlarge")
        : tr("Never scale an image UP to reach the target size"));

    /* Embellish: the template sizes the image and Embel draws 8-bit sRGB, so those rows
       are greyed whenever a template is chosen; with "Use the template's export
       settings" so are the rows its Export section decides. The rows show the template's
       values (settingsToUi) and embelNoteLab says why they cannot be changed. */
    const bool embel   = !current.embellish.isEmpty();
    const bool tmplOut = embel && current.embellishUseTemplateOutput;
    embelUseOutputChk->setEnabled(embel);
    /* Nothing above enables these three, so they are set either way; the rest keep the
       state given above unless a template overrides it. */
    for (QWidget *w : std::initializer_list<QWidget *>{
             depthCombo, sizeCombo})
        w->setEnabled(!embel);
    for (QWidget *w : std::initializer_list<QWidget *>{
             spaceCombo, longEdgeSpin, shortEdgeSpin, percentSpin, dontEnlargeChk})
        if (embel) w->setEnabled(false);
    for (QWidget *w : std::initializer_list<QWidget *>{
             sourceFolderRadio, subfolderRadio, folderRadio, subfolderEdit, folderEdit,
             selectFolderBtn, templateCombo, templateEditorBtn, suffixEdit,
             overwriteRadio, uniqueRadio, skipRadio, typeCombo, qualitySlider,
             copyMetadataChk, embedThumbChk, losslessChk})
        w->setEnabled(!tmplOut && (w != subfolderEdit || subfolderRadio->isChecked())
                      && (w != folderEdit || folderRadio->isChecked())
                      && (w != selectFolderBtn || folderRadio->isChecked()));
    const QString byTemplate = tr("Set by the embellish template's Export settings");
    /* Lossless keeps every pixel, so there is no quality to choose: the slider is greyed
       (keeping its value for when Lossless is turned off) and says why. */
    const bool lossless = shown().wantsLossless();
    if (lossless) {
        qualitySlider->setEnabled(false);
        qualityLab->setEnabled(false);
    }
    else {
        qualityLab->setEnabled(qualitySlider->isEnabled());
    }
    qualitySlider->setToolTip(lossless ? tr("Lossless keeps every pixel exactly, so "
                                            "quality does not apply. Untick Lossless to "
                                            "set a quality.")
                                       : QString());
    losslessChk->setToolTip(tmplOut ? byTemplate
                                    : tr("Keep every pixel exactly, in a larger file. "
                                         "Unticked, JPEG XL is lossy, like JPEG but "
                                         "smaller at the same quality."));
    selectFolderBtn->setToolTip(
        tmplOut ? byTemplate
        : folderRadio->isChecked() ? tr("Choose the folder to export to")
                                   : tr("Choose Folder above to pick a destination folder"));
    templateEditorBtn->setToolTip(
        tmplOut ? byTemplate
                : tr("Create, rename or edit the filename templates. "
                     "The templates are shared with Ingest and Rename."));
    if (!embel)
        embelNoteLab->clear();
    else if (tmplOut)
        embelNoteLab->setText(tr("Size, bit depth and color space are set by the "
                                 "template, and so are the destination, name, file type "
                                 "and metadata (its Export settings in the Embellish "
                                 "editor)."));
    else
        embelNoteLab->setText(tr("Size, bit depth and color space are set by the "
                                 "template."));
    embelNoteLab->setVisible(embel);
}

void ExportDlg::updateExample()
{
    /* Every edit comes through here, so the closed sections' summaries are kept current
       here too. */
    sections->updateSummaries();
    if (!exporter) return;
    const QStringList targets = targetPaths();
    if (targets.isEmpty()) { exampleLab->clear(); return; }
    const QString dst = exporter->previewDestination(targets.first(), shown());
    exampleLab->setText(tr("Example: %1").arg(QFileInfo(dst).fileName()));
}

QStringList ExportDlg::targetPaths() const
{
    if (currentOnlyRadio->isVisible() && currentOnlyRadio->isChecked()
        && !currentPath.isEmpty())
        return QStringList() << currentPath;
    return srcPaths;
}

void ExportDlg::onTemplateEditor()
{
/*
    Open the shared token editor (Dialogs/tokendlg.h) on the filename templates, the same
    editor Ingest and Rename use. It edits filenameTemplates -- MW's one map -- in place,
    so a template added or renamed here appears in those dialogs too, and MW persists it.

    TokenDlg holds its arguments BY REFERENCE for its lifetime, so the token list, the
    example map and the index/key it reports back are locals of this (blocking) call.
*/
    /* The title also filters warnings -- see TokenDlg::updateUniqueFileNameWarning -- so
       it is not free text. */
    QString title = "Token Editor - Export file name";
    QMap<QString, QString> usingTokenMap;              // dummy: only Ingest tracks these
    QStringList tokens = TokenFileName::tokens();
    QMap<QString, QString> exampleMap = TokenFileName::exampleMap();
    /* TokenDlg indexes the same map the combo lists, so the index is the combo's. */
    int index = qMax(0, templateCombo->currentIndex());
    QString currentKey = templateCombo->currentText();

    TokenDlg tokenDlg(tokens, exampleMap, filenameTemplates, usingTokenMap,
                      index, currentKey, title, this);
    tokenDlg.exec();

    /* Rebuild the list and land back on the same template for continuity. Renaming is
       what makes this more than a refresh: the key moves while the token string does
       not, so a lost key falls back to matching the token string, and only then to the
       first template there is (which is what a deleted one must land on).

       Signals are blocked because a rebuild is not an edit -- the preset only becomes
       dirty if the template the dialog will export with actually changed. */
    const QString wasTemplate = current.tokenTemplate;
    {
        QSignalBlocker block(templateCombo);
        templateCombo->clear();
        for (auto it = filenameTemplates.cbegin(); it != filenameTemplates.cend(); ++it)
            templateCombo->addItem(it.key(), it.value());
        int idx = currentKey.isEmpty() ? -1 : templateCombo->findText(currentKey);
        if (idx < 0) idx = templateCombo->findData(wasTemplate);
        templateCombo->setCurrentIndex(qMax(0, idx));
    }
    uiToSettings();
    updateExample();
    if (current.tokenTemplate != wasTemplate) setPresetDirty(true);
}

void ExportDlg::onSelectFolder()
{
    const QString start = folderEdit->text().isEmpty()
                              ? QDir::homePath() : folderEdit->text();
    const QString dir = QFileDialog::getExistingDirectory(
        this, tr("Select the export folder"), start,
        QFileDialog::ShowDirsOnly | QFileDialog::DontResolveSymlinks);
    if (dir.isEmpty()) return;
    folderEdit->setText(dir);
    folderRadio->setChecked(true);
}

ExportSettings ExportDlg::settings() const
{
    ExportSettings s = current;
    s.openFolderWhenDone = openFolderChk && openFolderChk->isChecked();
    return s;
}

void ExportDlg::onExportClicked()
{
    uiToSettings();

    const ExportSettings v = shown();
    const bool tmplOut = !current.embellish.isEmpty() && current.embellishUseTemplateOutput;
    const bool noFolder = v.dest == ExportSettings::ChosenFolder
                              ? v.folderPath.isEmpty()
                              : tmplOut && v.dest == ExportSettings::SubfolderOfSource
                                    && v.subfolderName.isEmpty();
    if (noFolder) {
        MsgBox::warning(this, tr("Export"),
            tmplOut
                ? tr("The Embellish template \"%1\" has no export folder. Set one in "
                     "the Embellish editor, or turn off \"Use the template's export "
                     "settings\".").arg(current.embellish)
                : tr("Please choose a destination folder."));
        return;
    }
    const QStringList targets = targetPaths();
    if (targets.isEmpty()) {
        MsgBox::warning(this, tr("Export"), tr("There is nothing to export."));
        return;
    }
    if (!exporter) return;

    /* Writing back over the originals. Only possible when the destination resolves to the
       source folder AND nothing distinguishes the name -- no suffix, no template, and a
       format whose extension matches the source. That was already reachable by pointing
       "Folder" at the source folder; the Source folder option puts it one click away, so
       it is worth a confirmation. Only Overwrite actually destroys anything: Unique name
       and Skip already handle the collision. */
    if (v.exists == ExportSettings::Overwrite) {
        int clashes = 0;
        for (const QString &src : targets) {
            const QString dst = exporter->previewDestination(src, v);
            if (QFileInfo(dst).absoluteFilePath() == QFileInfo(src).absoluteFilePath())
                ++clashes;
        }
        if (clashes > 0) {
            const auto answer = MsgBox::warning(
                this, tr("Export"),
                tr("%1 of the %2 images would be written back over the original file, "
                   "replacing it.\n\n"
                   "Add a suffix, choose a file name template, or set \"If the file "
                   "exists\" to Unique name to keep the originals.")
                    .arg(clashes).arg(targets.count()),
                QMessageBox::Cancel | QMessageBox::Ok, QMessageBox::Cancel);
            if (answer != QMessageBox::Ok) return;
        }
    }

    accept();                            // the caller runs it; progress in the status bar
}

QString ExportDlg::selectedPreset() const
{
    /* Index 0 is the "(none)" placeholder, not a preset. */
    return presetCombo->currentIndex() > 0 ? presetCombo->currentText() : QString();
}

void ExportDlg::setPresetDirty(bool dirty)
{
/*
    Show whether the settings still match the selected preset, and keep the three preset
    buttons honest about it. The combo goes on naming the preset while it is modified (it
    is the target of Update), so without the label there would be nothing on screen
    distinguishing "these ARE Web 2048's settings" from "these started as Web 2048".
*/
    presetDirty = dirty;
    const bool hasSel = !selectedPreset().isEmpty();

    presetStateLab->setVisible(hasSel && dirty);
    presetUpdateBtn->setEnabled(hasSel && dirty);
    /* Rename and Delete act on the STORED preset, so they do not care whether the form
       has been edited -- only that one is selected. */
    presetRenameBtn->setEnabled(hasSel);
    presetDeleteBtn->setEnabled(hasSel);

    presetUpdateBtn->setToolTip(
        hasSel ? (dirty ? tr("Overwrite \"%1\" with these settings").arg(selectedPreset())
                        : tr("These settings already match \"%1\"").arg(selectedPreset()))
               : tr("Select a preset to update, or use New"));
    presetRenameBtn->setToolTip(hasSel ? tr("Rename \"%1\"").arg(selectedPreset())
                                       : tr("Select a preset to rename"));
    presetDeleteBtn->setToolTip(hasSel ? tr("Delete \"%1\"").arg(selectedPreset())
                                       : tr("Select a preset to delete"));
    sections->updateSummaries();                       // the closed Preset row says "modified"
}

void ExportDlg::reloadPresetCombo(const QString &select)
{
    {
        QSignalBlocker block(presetCombo);
        presetCombo->clear();
        presetCombo->addItem(tr("(none)"));
        if (presets) presetCombo->addItems(presets->names());
        if (!select.isEmpty()) {
            const int i = presetCombo->findText(select);
            if (i > 0) presetCombo->setCurrentIndex(i);
        }
    }
    /* Refresh the buttons for the new selection WITHOUT deciding the modified state --
       only the caller knows whether the form now matches what is stored. Rebuilding after
       a Rename, for instance, leaves an edited form still modified. */
    setPresetDirty(presetDirty);
}

void ExportDlg::onPresetChosen(int index)
{
    if (index <= 0 || !presets) {          // "(none)": keep the settings, drop the link
        setPresetDirty(false);
        return;
    }
    current = presets->read(presetCombo->itemText(index));
    settingsToUi();
    updateEnabledStates();
    updateExample();
    setPresetDirty(false);                 // the form now IS the preset
    /* A preset with a template opens Embellish, so what the template decides is not
       hidden in a closed section. Not remembered: the user's own choice is. */
    if (!current.embellish.isEmpty()) {
        const int e = sections->indexOf("Embellish");
        if (!sections->isOpen(e)) sections->setOpen(e, true, /*save*/false);
        syncSectionButtons();
    }
    fitToContents();                       // its Embellish note may differ
}

void ExportDlg::onPresetNew()
{
    if (!presets) return;
    bool ok = false;
    const QString name = InputBox::getText(this, tr("New Export Preset"),
                                               tr("Preset name:"), QLineEdit::Normal,
                                               QString(), &ok).trimmed();
    if (!ok || name.isEmpty()) return;
    if (presets->contains(name)) {
        if (MsgBox::question(this, tr("New Export Preset"),
                tr("\"%1\" already exists. Replace it?").arg(name))
            != QMessageBox::Yes) return;
    }
    uiToSettings();
    presets->write(name, current);
    reloadPresetCombo(name);               // select the preset just created
    setPresetDirty(false);                 // the form now matches what is stored
}

void ExportDlg::onPresetUpdate()
{
    const QString name = selectedPreset();
    if (!presets || name.isEmpty()) return;
    uiToSettings();
    presets->write(name, current);
    reloadPresetCombo(name);
    setPresetDirty(false);                 // the form now matches what is stored
}

void ExportDlg::onPresetRename()
{
    if (!presets || selectedPreset().isEmpty()) return;
    const QString from = presetCombo->currentText();
    bool ok = false;
    const QString to = InputBox::getText(this, tr("Rename Export Preset"),
                                             tr("New name:"), QLineEdit::Normal,
                                             from, &ok).trimmed();
    if (!ok || to.isEmpty() || to == from) return;
    if (!presets->rename(from, to)) {
        MsgBox::warning(this, tr("Rename Export Preset"),
                             tr("\"%1\" already exists.").arg(to));
        return;
    }
    reloadPresetCombo(to);
}

void ExportDlg::onPresetDelete()
{
    const QString name = selectedPreset();
    if (!presets || name.isEmpty()) return;
    if (MsgBox::question(this, tr("Delete Export Preset"),
                              tr("Delete the preset \"%1\"?").arg(name))
        != QMessageBox::Yes) return;
    presets->remove(name);
    /* The settings stay on the form -- deleting a preset should not disturb the export
       the user is set up to run. There is just no preset backing them any more. */
    reloadPresetCombo();
    setPresetDirty(false);
}
