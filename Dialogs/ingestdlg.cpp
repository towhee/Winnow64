#include "ingestdlg.h"
#ifdef Q_OS_WIN
#include "Utilities/win.h"
#endif
#include "Utilities/msgbox.h"
#include "Utilities/versionkey.h"
#include "Utilities/fileops.h"
#include "ui_ingestdlg.h"
#include "Utilities/htmlwindow.h"
#include "Utilities/tokenfilename.h"
#include <QDebug>

/*
When this dialog is invoked the files that have been picked are copied to a primary
destination folder, and optionally, to a backup location.  This process is known as
ingestion: selecting and copying images from a camera card to a computer.  If background
ingesting is selected then the dialog closes and the user can continue working while the
ingest happens in the background in another thread, using all the IngestDlg settings.

The destination folder can be selected/created manually or automatically.  If
automatic, a root folder is selected/created, a path to the destination folder
is defined using tokens, and the destination folder description defined.  The
picked images can be renamed during this process.

Files are copied to a destination based on building a file path consisting of:

      Root Folder                   (rootFolderPath)
    + Path to base folder           (fromRootToBaseFolder) source pathTemplateString
    + Base Folder Description       (baseFolderDescription)
    + File Name                     (fileBaseName)     source filenameTemplateString
    + File Suffix                   (fileSuffix)

    ie E:/2018/201802/2018-02-08 Rory birthday/2018-02-08_0001.NEF

    rootFolderPath:         ie "E:/" where all the images are located
    fromRootToBaseFolder:   ie "2018/201802/2018-02-08" from the path template
    baseFolderDescription:  ie " Rory birthday" a description appended to the pathToBaseFolder
    fileBaseName:           ie "2018-02-08_0001" from the filename template
    fileSuffix:             ie ".NEF"

    folderPath:             ie "E:/2018/201802/2018-02-08 Rory birthday/"
        = rootFolderPath + fromRootToBaseFolder + baseFolderDescription + "/"
        = the copy to destination

    The strings fromRootToBaseFolder and the fileBaseName can be tokenized in TokenDlg,
    allowing the user to automate the construction of the entire destination file path.
*/

IngestDlg::IngestDlg(QWidget *parent,
                     bool &combineRawJpg,
                     bool &combinedIncludeJpg,
                     bool &autoEjectUsb,
                     bool &integrityCheck,
                     bool &isBackgroundIngest,
                     bool &isBackgroundIngestBeep,
                     bool &ingestIncludeXmpSidecar,
                     bool &isBackup,
                     bool &gotoIngestFolder,
                     int &seqStart,
                     Metadata *metadata,
                     DataModel *dm,
                     QString &ingestRootFolder,
                     QString &ingestRootFolder2,
                     QString &manualFolderPath,
                     QString &manualFolderPath2,
                     QString &folderPath,
                     QString &folderPath2,
                     QString &baseFolderDescription,
                     QMap<QString, QString>& pathTemplates,
                     QMap<QString, QString>& filenameTemplates,
                     int& pathTemplateSelected,
                     int& pathTemplateSelected2,
                     int& filenameTemplateSelected,
                     QStringList& ingestDescriptionCompleter,
                     bool &isAuto,
                     QString css) :

                     QDialog(parent),
                     ui(new Ui::IngestDlg),
                     metadata(metadata),
                     isAuto(isAuto),
                     combineRawJpg(combineRawJpg),
                     combinedIncludeJpg(combinedIncludeJpg),
                     autoEjectUsb(autoEjectUsb),
                     integrityCheck(integrityCheck),
                     isBackgroundIngest(isBackgroundIngest),
                     isBackgroundIngestBeep(isBackgroundIngestBeep),
                     ingestIncludeXmpSidecar(ingestIncludeXmpSidecar),
                     isBackup(isBackup),
                     gotoIngestFolder(gotoIngestFolder),
                     seqStart(seqStart),
                     pathTemplatesMap(pathTemplates),
                     filenameTemplatesMap(filenameTemplates),
                     pathTemplateSelected(pathTemplateSelected),
                     pathTemplateSelected2(pathTemplateSelected2),
                     rootFolderPath(ingestRootFolder),
                     rootFolderPath2(ingestRootFolder2),
                     folderPath(folderPath),
                     folderPath2(folderPath2),
                     baseFolderDescription(baseFolderDescription),
                     ingestDescriptionCompleter(ingestDescriptionCompleter),
                     manualFolderPath(manualFolderPath),
                     manualFolderPath2(manualFolderPath2),
                     filenameTemplateSelected(filenameTemplateSelected)
{
    if (G::isLogger) G::log("IngestDlg::IngestDlg");
    this->dm = dm;
    this->css = css;

    ui->setupUi(this);
    buildSections();

    ui->helpBtn->setStyleSheet("background-color: " + G::helpColor.name() + ";");
    ui->helpBtn->setToolTip(tr("Explain how the automatic destination folder is built"));
    ui->filenameTemplatesBtn->setToolTip(tr("Create, rename or edit the file name "
                                            "templates. The templates are shared with "
                                            "Export and Rename."));
    ui->cancelBtn->setToolTip(tr("Close without ingesting"));
    /* The destination buttons' tooltips depend on Automatic vs Manual, so
       updateEnabledState sets them. okBtn keeps its tooltip from the .ui. */

    ui->pathTemplatesCB->setView(new QListView());      // req'd for setting row height in stylesheet
    ui->filenameTemplatesCB->setView(new QListView());  // req'd for setting row height in stylesheet

    isInitializing = true;

    // populate the pick list
    getPicks();

    if (!combineRawJpg) {
        Utilities::setOpacity(ui->combinedIncludeJpgChk, 0.5);
        ui->combinedIncludeJpgChk->setDisabled(true);
    }
    ui->rootFolderLabel->setText(rootFolderPath);
    ui->rootFolderLabel->setToolTip(ui->rootFolderLabel->text());
    ui->rootFolderLabel_2->setText(rootFolderPath2);
    ui->rootFolderLabel_2->setToolTip(ui->rootFolderLabel_2->text());
    ui->manualFolderLabel->setText(manualFolderPath);
    ui->manualFolderLabel->setToolTip(ui->manualFolderLabel->text());
    ui->manualFolderLabel_2->setText(manualFolderPath2);
    ui->manualFolderLabel_2->setToolTip(ui->manualFolderLabel_2->text());

    /* ui->descriptionLineEdit->setStyleSheet not working
    ui->descriptionLineEdit->setStyleSheet(
        "QLineEdit {"
            "margin-left: 15px;"
            "padding-left: 15px;"
        "};"
    );
    //*/
    ui->descriptionLineEdit->setText(baseFolderDescription);

    // initialize templates and tokens
    initTokenList();
    initExampleMap();
    QMap<QString, QString>::iterator i;
    if (pathTemplatesMap.count() == 0) {
        pathTemplatesMap["YYYY̸YYMM̸YYYY-MM-DD"] = "{YYYY}/{YYYY}{MM}/{YYYY}-{MM}-{DD}";
        pathTemplatesMap["YYYY-MM-DD"] = "{YYYY}-{MM}-{DD}";
    }
    for (i = pathTemplatesMap.begin(); i != pathTemplatesMap.end(); ++i) {
        ui->pathTemplatesCB->addItem(i.key());
        ui->pathTemplatesCB_2->addItem(i.key());
    }
    ui->pathTemplatesCB->setCurrentIndex(pathTemplateSelected);
    ui->pathTemplatesCB_2->setCurrentIndex(pathTemplateSelected2);

    if (filenameTemplatesMap.count() == 0) {
        filenameTemplatesMap["YYYY-MM-DD_XXXX"] = "{YYYY}-{MM}-{DD}_{XXXX}";
        filenameTemplatesMap["Original filename"] = "{ORIGINAL FILENAME}";
    }
    for (i = filenameTemplatesMap.begin(); i != filenameTemplatesMap.end(); ++i)
        ui->filenameTemplatesCB->addItem(i.key());
    ui->filenameTemplatesCB->setCurrentIndex(filenameTemplateSelected);

    // isAuto uses tokens, else use manual dest folder choice
    if (isAuto) {
        ui->descriptionLineEdit->setFocus();
        ui->autoRadio->setChecked(true);
    }
    else {
        ui->selectFolderBtn->setFocus();
        ui->manualRadio->setChecked(true);
    }
    if (baseFolderDescription.length() > 0) {
        ui->okBtn->setDefault(true);
        ui->okBtn->setFocus();
    }
    updateEnabledState();

    // assign completer to description
    ingestDescriptionListModel = new QStringListModel(this->ingestDescriptionCompleter);
    QCompleter *completer = new QCompleter(ingestDescriptionListModel, this);
    completer->setCaseSensitivity(Qt::CaseInsensitive);
    ui->descriptionLineEdit->setCompleter(completer);
    ui->descriptionLineEdit_2->setCompleter(completer);

    // initialize autoEjectUsb
    ui->ejectChk->setChecked(autoEjectUsb);
    // initialize integrityCheck
    ui->integrityChk->setChecked(integrityCheck);
    // initialize backgroundIngestCheck
    ui->backgroundIngestChk->setChecked(isBackgroundIngest);
    // initialize backgroundIngestCheckBeep
    ui->beepChk->setChecked(isBackgroundIngestBeep);
    // initialize use backup as well as primary ingest
    ui->backupChk->setChecked(isBackup);
    // initialize open ingest folder after ingest
    ui->openIngestFolderChk->setChecked(gotoIngestFolder);

    ui->progressBar->setVisible(false);
    ui->autoIngestTab->tabBar()->setCurrentIndex(0);
    isInitializing = false;

    updateFolderPaths();

    /* Every summary control is set by now. Collapsed by default (see buildSections). */
    sections->restore();
    fitToContents();

    #ifdef Q_OS_WIN
        Win::setTitleBarColor(winId(), G::backgroundColor);
    #endif
}

void IngestDlg::buildSections()
{
/*
    The .ui places every widget at fixed coordinates in scrollAreaWidgetContents, with no
    layouts, so a closed section could not give its space back. This stacks the three
    group boxes and a new Settings box in a QVBoxLayout. The boxes keep their hand-placed
    contents and their .ui height. The checkboxes that floated under the boxes are
    gathered into Settings, and the footer (file count, drive space, progress bar,
    Cancel / Ingest) moves out of the scroll area to sit below it, at the offsets it had,
    so it is never scrolled away.

    The on_..._stateChanged slots survive the reparenting: setupUi connected them by
    name already.
*/
    QWidget *content = ui->scrollAreaWidgetContents;

    /* ---- Footer ---- */
    constexpr int kFooterTop = 795;              // just above the .ui's separator line
    footer = new QWidget(this);
    int footerH = 0;
    for (QWidget *w : std::initializer_list<QWidget *>{
             ui->line, ui->statsLabel, ui->label, ui->drive, ui->drive_2, ui->gbsLabel,
             ui->progressBar, ui->layoutWidget}) {
        const QRect g = w->geometry();
        const bool hidden = w->isHidden();
        w->setParent(footer);
        w->move(g.x(), g.y() - kFooterTop);
        w->setVisible(!hidden);
        footerH = qMax(footerH, g.bottom() + 1 - kFooterTop);
    }
    footer->setFixedHeight(footerH + 6);
    footer->setMinimumWidth(content->width());
    ui->verticalLayout_2->addWidget(footer);

    /* ---- Settings ---- the two columns they had under the boxes. */
    settingsBox = new QGroupBox(tr("Settings"), content);
    QGridLayout *grid = new QGridLayout(settingsBox);
    const int titleH = settingsBox->fontMetrics().height();
    grid->setContentsMargins(10, titleH + 12, 10, 10);
    grid->addWidget(ui->backupChk,             0, 0);
    grid->addWidget(ui->openIngestFolderChk,   0, 1);
    grid->addWidget(ui->integrityChk,          1, 0);
    grid->addWidget(ui->ejectChk,              1, 1);
    grid->addWidget(ui->combinedIncludeJpgChk, 2, 0);
    grid->addWidget(ui->backgroundIngestChk,   3, 0);
    grid->addWidget(ui->beepChk,               3, 1);

    /* ---- The stack ----
       The .ui gives the content a 860 x 854 minimum, the size of the old hand-placed
       form; kept, it would force scroll bars on any shorter (collapsed) form. The
       layout's own minimum replaces it. The bottom margin is the gap between the last
       section and the footer's separator line. */
    content->setMinimumSize(0, 0);
    QVBoxLayout *v = new QVBoxLayout(content);
    v->setContentsMargins(10, 0, content->width() - 841, 18);
    v->setSpacing(12);
    for (QGroupBox *b : {ui->ingestToGroupBox, ui->filenameGroupBox, ui->seqGroupBox}) {
        b->setFixedHeight(b->height());          // contents placed by hand: the .ui's
        b->setMinimumWidth(b->width());
        v->addWidget(b);
    }
    v->addWidget(settingsBox);
    v->addStretch(1);

    sections = new CollapsibleSections(this, "IngestDlg/collapsed");
    for (const auto &[box, key] : std::initializer_list<std::pair<QGroupBox *, QString>>{
             {ui->ingestToGroupBox, "Destination"}, {ui->filenameGroupBox, "Naming"},
             {ui->seqGroupBox, "Example"}, {settingsBox, "Settings"}})
        sections->add(box, v, key, [this, k = key]() { return sectionSummary(k); });
    sections->onChanged = [this]() { fitToContents(); };

    /* Changes that do not pass through updateFolderPaths / buildFileNameSequence. */
    for (QAbstractButton *b : std::initializer_list<QAbstractButton *>{
             ui->autoRadio, ui->manualRadio, ui->backupChk, ui->openIngestFolderChk,
             ui->integrityChk, ui->ejectChk, ui->combinedIncludeJpgChk,
             ui->backgroundIngestChk, ui->beepChk})
        connect(b, &QAbstractButton::toggled, this, [this]() { scheduleSummaries(); });
}

QString IngestDlg::sectionSummary(const QString &key) const
{
    const QString sep = QString(" ") + QChar(0x00B7) + " ";    // a middle dot
    const bool autoDest = ui->autoRadio->isChecked();
    if (key == "Destination") {
        QString d = (autoDest ? ui->folderLabel : ui->manualFolderLabel)->text();
        if (ui->backupChk->isChecked())
            d += sep + tr("backup to %1")
                           .arg((autoDest ? ui->folderLabel_2 : ui->manualFolderLabel_2)
                                    ->text());
        return d;
    }
    if (key == "Naming")
        return ui->filenameTemplatesCB->currentText() + sep +
               tr("start %1").arg(ui->spinBoxStartNumber->value());
    if (key == "Example")
        return ui->folderPathLabel->text();
    if (key == "Settings") {
        QStringList on;
        if (ui->backupChk->isChecked()) on << tr("Backup");
        if (ui->integrityChk->isChecked()) on << tr("Integrity check");
        if (ui->combinedIncludeJpgChk->isEnabled() && ui->combinedIncludeJpgChk->isChecked())
            on << tr("Raw+JPG copies JPG");
        if (ui->backgroundIngestChk->isChecked()) on << tr("Background");
        if (ui->beepChk->isEnabled() && ui->beepChk->isChecked()) on << tr("Beep");
        if (ui->openIngestFolderChk->isEnabled() && ui->openIngestFolderChk->isChecked())
            on << tr("Open folder after");
        if (ui->ejectChk->isEnabled() && ui->ejectChk->isChecked()) on << tr("Eject");
        return on.isEmpty() ? tr("None") : on.join(sep);
    }
    return QString();
}

void IngestDlg::scheduleSummaries()
{
    if (!sections) return;
    QTimer::singleShot(0, this, [this]() { sections->updateSummaries(); });
}

void IngestDlg::fitToContents()
{
/*
    The scroll area is made exactly as tall as the open sections, so it shows no bar and
    the dialog fits them. Only when that is taller than the screen's usable height (less
    an allowance for the title bar, which the dialog's height does not include) is the
    scroll area shortened by the excess, keeping the footer -- and the Ingest button --
    on screen.
*/
    QWidget *content = ui->scrollAreaWidgetContents;
    content->layout()->activate();
    const QSize contentSize = content->sizeHint();
    setMinimumHeight(0);
    setMaximumHeight(QWIDGETSIZE_MAX);
    /* NO SCROLL BARS while the form fits, as in ExportDlg: the scroll area is exactly
       the content's size, so its bars are switched off rather than left to appear for
       a pixel of rounding. Wide enough for the content too, so there is never a
       horizontal bar. */
    ui->scrollArea->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    ui->scrollArea->setVerticalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    ui->scrollArea->setMinimumSize(contentSize.width(), 0);
    ui->scrollArea->setFixedHeight(contentSize.height());
    layout()->activate();
    int h = sizeHint().height();

    constexpr int kFrameAllowance = 40;
    const QScreen *scr = screen();
    const int avail = scr ? scr->availableGeometry().height() - kFrameAllowance : h;
    if (h > avail) {
        /* Taller than the screen: only now do the sections scroll. */
        ui->scrollArea->setVerticalScrollBarPolicy(Qt::ScrollBarAsNeeded);
        ui->scrollArea->setFixedHeight(qMax(120, contentSize.height() - (h - avail)));
        layout()->activate();
        h = sizeHint().height();
    }
    setFixedHeight(h);
    if (width() < sizeHint().width()) resize(sizeHint().width(), h);
}

IngestDlg::~IngestDlg()
{
    delete ui;
}

void IngestDlg::renameIfExists(QString &destination,
                               QString &baseName,
                               QString dotSuffix)
{
    if (G::isLogger) G::log("IngestDlg::renameIfExists");
    int count = 0;
    bool fileAlreadyExists = true;
    QString newBaseName = baseName + "_";
    do {
        QFile testFile(destination);
        if (testFile.exists()) {
            destination = folderPath + newBaseName + QString::number(++count) + dotSuffix;
            baseName = newBaseName;
        }
        else fileAlreadyExists = false;
    } while (fileAlreadyExists);
}

void IngestDlg::getPicks()
{
/*
    This function generates a list of picked images to ingest from the datamodel. The
    datamodel dm, not the proxy dm->sf, is used, as the user may have filtered and/or
    sorted the view, and we need the original datamodel dm order to efficiently deal with
    the combined raw/jpg scenario.

    The datamodel is sorted by file path, so a raw file precedes the jpg that
    shares its base name. Both halves of a pair are marked, on column 0:

    Row 0  P4020001.ORF   DupHideRawRole = true   DupOtherIdxRole = 1
    Row 1  P4020001.JPG   DupIsJpgRole   = true   DupOtherIdxRole = 0
    Row 2  P4020002.ORF   DupHideRawRole = true   DupOtherIdxRole = 3
    Row 3  P4020002.JPG   DupIsJpgRole   = true   DupOtherIdxRole = 2

    Read them through DataModel::isDupJpg / isDupHiddenRaw / dupOtherRow rather
    than data(G::Dup...Role): the roles are on column 0 only, so reading any
    other column returns an invalid QVariant that looks like "not a pair".
*/
    if (G::isLogger) G::log("IngestDlg::getPicks");
//    combinedIncludeJpg = ui->combinedIncludeJpgChk->isChecked();
//    bool inclDupJpg = ui->combinedIncludeJpgChk->isChecked();
    QString fPath;
    pickList.clear();
    /*  VERSIONS (virtual copies): each source FILE once, and a version hidden only by a
        collapsed group counts as in view when its master is -- see Ingest::getPicks. */
    QSet<QString> seenFiles;
    auto append = [&](const QString &path) {
        if (path.isEmpty() || seenFiles.contains(path)) return;
        seenFiles.insert(path);
        pickList.append(QFileInfo(path));
    };
    for (int row = 0; row < dm->rowCount(); ++row) {
        QModelIndex pickIdx = dm->index(row, G::PickColumn);
        // only picks
        if (pickIdx.data(Qt::EditRole).toString() == "Picked") {
            QModelIndex idx = dm->index(row, 0);
            bool inView = dm->sf->mapFromSource(idx).isValid();
            const QString key = idx.data(G::KeyRole).toString();
            if (!inView && VersionKey::isVersion(key))
                inView = dm->proxyRowFromKey(VersionKey::sourceOf(key)) >= 0;
            // only filtered
            if (inView) {
                // if raw+jpg files have been combined
                if (combineRawJpg) {
                    // append the jpg if combineRawJpg and include combined jpgs
                    if (combinedIncludeJpg && idx.data(G::DupIsJpgRole).toBool()) {
                        fPath = idx.data(G::SourcePathRole).toString();
                        append(fPath);
//                        qDebug() << "IngestDlg::" << "appending" << fPath;
                    }
                    // append combined raw file
                    if (dm->isDupJpg(row)) {
                        int rawRow = dm->dupOtherRow(row);
                        if (rawRow >= 0) idx = dm->index(rawRow, 0);
                    }
                }
                fPath = idx.data(G::SourcePathRole).toString();
                append(fPath);
//                qDebug() << "IngestDlg::" << "appending" << fPath;
            }
        }
    }

    // seqDate set to the created date of the first pick
    if (pickList.count()) {
        seqDate = pickList.at(0).birthTime().date();
        /*
        qDebug() << "IngestDlg::"
                 << pickList.at(0).absoluteFilePath()
                 << seqDate
                 << G::ingestLastSeqDate
                    ;
                    //*/
    }

    // stats
    fileCount = static_cast<int>(pickList.count());
    fileMB = 0;

    qulonglong bytes = 0;
    foreach(QFileInfo info, pickList) bytes += static_cast<qulonglong>(info.size());
    picksMB = bytes / 1024 / 1024;
    QString s1 = QString::number(fileCount);
    QString s2 = fileCount == 1 ? " file " : " files ";
    QString s3 = Utilities::formatMemory(bytes);
    QString s4 = "";
    if (combinedIncludeJpg) s4 = " including duplicate jpg";
    ui->statsLabel->setText(s1 + s2 + s3 + s4);
    ui->gbsLabel->setText("");
}

void IngestDlg::quitIfNotEnoughSpace()
{
    if (G::isLogger) G::log("IngestDlg::quitIfNotEnoughSpace");

    // check if room on destination drives for images
    bool isFull = picksMB > availableMB;
    bool isFull2 = picksMB > availableMB2 && isBackup;
    if (isFull || isFull2) {
        QString s;
        if (isFull) s = drive + " does ";
        if (isFull2) s = drive2;
        if (isFull && isFull2) s = drive + " and " + drive2 + " do ";
        QString title = "Insufficient drive space";
        QString msg =
            s + "not have sufficient space available to copy the ingesting images.  No images "
            "will be ingested.  Please resolve the disk space issue and try again.";

        QMessageBox msgBox;
        int msgBoxWidth = 300;
        msgBox.setWindowTitle(title);
        msgBox.setText(msg);
        msgBox.setStandardButtons(QMessageBox::Ok);
        msgBox.setDefaultButton(QMessageBox::Ok);
        msgBox.setIcon(QMessageBox::Warning);
        msgBox.setStyleSheet(css);
        QSpacerItem* horizontalSpacer = new QSpacerItem(msgBoxWidth, 0, QSizePolicy::Minimum, QSizePolicy::Expanding);
        QGridLayout* layout = static_cast<QGridLayout*>(msgBox.layout());
        layout->addItem(horizontalSpacer, layout->rowCount(), 0, 1, layout->columnCount());
#ifdef Q_OS_WIN
        Win::setTitleBarColor(msgBox.winId(), G::backgroundColor);
#endif
        msgBox.exec();
        // quit ingest dialog
        reject();
    }
}


void IngestDlg::ingest()
{
/*
    The files in pickList are renamed and ingested (copied) from the source folder to the
    destination folder.

    The destination folder path is appended to the ingest folder history (in the file menu).

    The description, if not "" is appended to the description completer list to facilitate
    future ingests.

    Each picked image is copied from the source to the destination.

    The destination file base name is based on the file name template selected. ie
    YYYY-MM-DD_xxxx would rename the source file test.jpg to 2019-01-20_0001.jpg if the seqNum
    = 1. The seqNum is incremented with each image in the pickList. This does not happen if
    the file name template does not include the sequence numbering ie use original file.

    If the destination folder already has a file with the same name then _# is appended to the
    destination base file name.

    If there is edited metadata it is written to a sidecar xmp file.

    Finally the source file is copied to the renamed destination.
*/

    if (G::isLogger) G::log("IngestDlg::on_okBtn_clicked");

    QString key = ui->filenameTemplatesCB->currentText();
    QString tokenString  = filenameTemplatesMap[key];

    // copy cycles req'd: 1 if no backup, 2 if backup
    int n;
    isBackup ? n = 2 : n = 1;

    // copy picked images
    ui->progressBar->setVisible(true);
    seqNum =  ui->spinBoxStartNumber->value();
    QElapsedTimer t;
    qint64 bytesWritten = 0;
    t.restart();
    /* Every image this run put on disk, for the catalog -- reported once the loop is
       done, so each one's sidecars have been copied beside it. */
    QStringList created;
    for (int i = 0; i < pickList.size(); ++i) {
        qint64 fileBytesToWrite = 0;
        int progress = (i + 1) * 100 * n / (pickList.size());
        /*
        qDebug() << "IngestDlg::"
                 << "progress =" << progress
                 << "ui->progressBar->minimum() = " << ui->progressBar->minimum()
                 << "ui->progressBar->maximum() = " << ui->progressBar->maximum();
        //*/
        ui->progressBar->setValue(progress);
        emit updateProgress(progress);
        QFileInfo fileInfo = pickList.at(i);
        QString sourcePath = fileInfo.absoluteFilePath();

        // thumb # for user
        QString thumbNum = " Thumbnail " + QString::number(dm->proxyRowFromKey(sourcePath) + 1) + ": ";

        // seqNum is required by parseTokenString
        // increase sequence unless dup (raw + jpg)
        if (i > 0 && pickList.at(i).baseName() != pickList.at(i-1).baseName())
            seqNum++;

        //qDebug() << "Ingest::ingest  pickList =" << pickList;
        // rename destination file based on the file naming template
        QString destBaseName =  parseTokenString(pickList.at(i), tokenString);
        QString suffix = fileInfo.suffix().toLower();
        QString dotSuffix = "." + suffix;
        QString destFileName = destBaseName + dotSuffix;

        // check if image already exists at destination folder
        QString destinationPath = folderPath + destFileName;
        QString backupPath = folderPath2 + destFileName;

        // rename destination and fileName if already exists
        renameIfExists(destinationPath, destBaseName, dotSuffix);


        // set the metadataChangedSourcePath depending on combineRawJpg
        QString metadataChangedSourcePath = sourcePath;
        if (combineRawJpg) {
            // only raw files included if combineRawJpg and there is a rawjpg pair
            int dmRow = dm->rowFromKey(sourcePath.toLower());
            QModelIndex idx = dm->index(dmRow, 0);
            if (idx.isValid()) {
                // check if raw/jpg pair
                if (dm->isDupHiddenRaw(dmRow)) {
                    int jpgRow = dm->dupOtherRow(dmRow);
                    if (jpgRow >= 0) {
                        metadataChangedSourcePath =
                            dm->index(jpgRow, 0).data(G::SourcePathRole).toString();
                    }
                }
            }
        }

        // copy source image to destination
        fileBytesToWrite += fileInfo.size();
        /* A QFile instance, not the static QFile::copy, so a failure can say why
           (destination exists, permission, disk full). */
        QFile sourceFile(sourcePath);
        bool copyOk = sourceFile.copy(destinationPath);
        if (copyOk) created << destinationPath;

        /* for demonstration:
        failedToCopy << thumbNum + sourcePath + " to " + destinationPath;
        integrityFailure << thumbNum + sourcePath + " not same as " + destinationPath;
        // */

        if (!copyOk) {
            G::issueDedup("Error", "Ingest could not copy the image: " +
                          sourceFile.errorString(), "IngestDlg::on_okBtn_clicked", -1, sourcePath);
            failedToCopy << sourcePath + " to " + destinationPath;
        }
        if (copyOk && integrityCheck) {
            if (!Utilities::integrityCheck(sourcePath, destinationPath)) {
                G::issueDedup("Error", "Ingest integrity check: the copy differs from "
                              "the card", "IngestDlg::on_okBtn_clicked", -1, destinationPath);
                integrityFailure << thumbNum +  sourcePath + " not same as " + destinationPath;
            }
        }

        // copy source image to backup
        if(isBackup) {
            fileBytesToWrite += fileInfo.size();
            QFile backupSource(sourcePath);
            bool backupCopyOk = backupSource.copy(backupPath);
            if (backupCopyOk) created << backupPath;
            if (!backupCopyOk) {
                G::issueDedup("Error", "Ingest could not copy the image to the backup "
                              "folder: " + backupSource.errorString(), "IngestDlg::on_okBtn_clicked", -1,
                              sourcePath);
                failedToCopy << thumbNum + sourcePath + " to " + backupPath;
            }
            if (backupCopyOk && integrityCheck) {
                if (!Utilities::integrityCheck(sourcePath, backupPath)) {
                    G::issueDedup("Error", "Ingest integrity check: the backup copy "
                                  "differs from the card", "IngestDlg::on_okBtn_clicked", -1, backupPath);
                    integrityFailure << thumbNum + sourcePath + " not same as " + backupPath;
                }
            }
        }

        /* Copy every companion sidecar, renamed to follow the image's new base name.
           FileOps::companions also finds .txt sidecars and case variants (.XMP), which
           the old hardcoded "<base>.xmp" probe silently left behind on the card.
           Mirrored in Ingest::run -- keep the two in step. */
        foreach (const QString &companion, FileOps::companions(sourcePath)) {
            if (!copyOk) break;   // no image at the destination for it to belong to

            /* companionDest keeps a full-name sidecar full-name: DSC_1.JPG.xmp becomes
               <dest>.JPG.xmp, not <dest>.xmp -- the raw's name in a raw+JPEG pair. */
            const QString destSidecarPath =
                FileOps::companionDest(companion, sourcePath, destinationPath);
            const QString backupSidecarPath = FileOps::companionDest(
                companion, sourcePath, folderPath2 + QFileInfo(destinationPath).fileName());

            if (!QFile::copy(companion, destSidecarPath)) {
                QString msg = "Failed to copy " + companion + " to " + destSidecarPath + ".";
                G::issue("Warning", msg, "IngestDlg::on_okBtn_clicked");
                failedToCopy << thumbNum + companion + " to " + destSidecarPath;
                continue;
            }

            /* Only check a sidecar we actually copied. The old code ran this whenever the
               IMAGE copied, reporting a spurious integrity failure for every image that
               simply had no sidecar. */
            if (integrityCheck && !Utilities::integrityCheck(companion, destSidecarPath)) {
                QString msg = "Integrity failure, " + companion +
                              " not same as " + destSidecarPath + ".";
                G::issue("Warning", msg, "IngestDlg::on_okBtn_clicked");
                integrityFailure << thumbNum + companion + " not same as " + destSidecarPath;
            }

            if (!isBackup) continue;
            if (!QFile::copy(destSidecarPath, backupSidecarPath)) {
                /* Reported as a copy failure, not an integrity failure -- the old code
                   filed this under integrity, and against the wrong pair of paths. */
                QString msg = "Failed to copy " + destSidecarPath +
                              " to " + backupSidecarPath + ".";
                G::issue("Warning", msg, "IngestDlg::on_okBtn_clicked");
                failedToCopy << thumbNum + destSidecarPath + " to " + backupSidecarPath;
                continue;
            }
            if (integrityCheck &&
                !Utilities::integrityCheck(destSidecarPath, backupSidecarPath)) {
                QString msg = "Integrity failure, " + destSidecarPath +
                              " not same as " + backupSidecarPath + ".";
                G::issue("Warning", msg, "IngestDlg::on_okBtn_clicked");
                integrityFailure << thumbNum + destSidecarPath +
                                    " not same as " + backupSidecarPath;
            }
        }

        // write to internal xmp (future enhancement?)
        /*
        if (ingestIncludeXmpSidecar && copyOk && metadata->writeMetadata(sourcePath, m, buffer)) {
            if (metadata->internalXmpFormats.contains(suffix)) {
                // write xmp data into image file       rgh needs some work!!!
                QFile newFile(destinationPath);
                fileBytesToCopy += newFile.size();
                newFile.open(QIODevice::WriteOnly);
                qint64 bytesWritten = newFile.write(buffer);
                qDebug() << "IngestDlg::" << bytesWritten << buffer.length();
                newFile.close();
            }
        }
        */

        // stats
        bytesWritten += fileBytesToWrite;
        double MBPerSec = static_cast<double>(bytesWritten) / 1048.576 / static_cast<double>(t.elapsed());
        QString s = QString::number(MBPerSec, 'f', 1) + " MB/sec";
        ui->gbsLabel->setText(s);
    }

    /*
    qDebug() << "IngestDlg::"
             << "bytesCopied =" << bytesCopied
             << "msec =" << t.elapsed()
                ;
                // */

    FileOps::onCreated(created);

    // update ingest count for Winnow session
    G::ingestCount += pickList.size();
    G::ingestLastSeqDate = seqDate;
    //qDebug() << "IngestDlg::on_okBtn_clicked" << seqDate<< G::ingestCount << G::ingestLastSeqDate;

    // show any ingest errors
    if (failedToCopy.length() || integrityFailure.length()) {
        G::issue("Error", QString("Ingest finished with %1 failed copies and %2 integrity "
                 "failures (each is logged above)").arg(failedToCopy.length())
                 .arg(integrityFailure.length()), "IngestDlg::on_okBtn_clicked");
        IngestErrors ingestErrors(failedToCopy, integrityFailure);
        ingestErrors.exec();
    }

    emit updateProgress(-1);
    QDialog::accept();
}

bool IngestDlg::parametersOk()
{
    if (G::isLogger) G::log("IngestDlg::parametersOk");
    QString errStr;
    bool err = false;
    //bool backup = ui->backupChk->isChecked();

    if (isAuto) {
        if (rootFolderPath.length() == 0) {
            err = true;
            errStr = "The primary location root folder is undefined";
        }

        if (isBackup) {
            if(rootFolderPath2.length() == 0) {
                err = true;
                errStr += "\nThe backup location root folder is undefined";
            }

            QDir dir2(folderPath2);
            dir2.setFilter(QDir::Files | QDir::NoDotAndDotDot);
            if (dir2.entryInfoList().size() > 0) {
                err = true;
                qDebug() << dir2.entryInfoList().size() << "files";
                errStr += "\nThe automatically selected folder \"" + folderPath2 + "\" already contains "
                          "files.  Backup folders must be empty.";
            }
        }
    }
    else {
        if (manualFolderPath.length() == 0) {
            err = true;
            errStr = "The primary location folder is undefined";
        }

        if (isBackup) {
            if(manualFolderPath2.length() == 0) {
                err = true;
                errStr += "\nThe backup location folder is undefined";
            }

            // check if already files in backup folder
            QDir dir(manualFolderPath2);
            dir.setFilter(QDir::Files | QDir::NoDotAndDotDot);
            qDebug() << dir.entryInfoList().size() << "files";
            if (dir.entryInfoList().size() > 0) {
                err = true;
                errStr += "\nThe manually selected folder \"" + manualFolderPath2 + "\" already contains "
                         "files.  Backup folders must be empty.";
            }
        }
    }

    if (err) {
        MsgBox::warning(this, tr("Error"), errStr);
        return false;
    }

    return true;
}

void IngestDlg::updateExistingSequence()
{
/*
    The sequence is a part of the file name to make sure the file name is unique, and defined
    in the file name template with XX... (ie dscn0001.jpg).
*/
    if (G::isLogger) G::log("IngestDlg::updateExistingSequence");
    if (isInitializing) return;

    QString tokenKey = ui->filenameTemplatesCB->currentText();
    if(tokenKey.length() == 0) return;

    QString tokenString = filenameTemplatesMap[tokenKey];

    // if not a sequence in the token string then disable and return
    if (!tokenString.contains("XX")) {
        Utilities::setOpacity(ui->startSeqLabel, 0.5);
        Utilities::setOpacity(ui->spinBoxStartNumber, 0.5);
        ui->spinBoxStartNumber->setDisabled(true);
        ui->existingSequenceLabel->setVisible(false);
        return;
    }

    // enable sequencing
    Utilities::setOpacity(ui->startSeqLabel, 1.0);
    Utilities::setOpacity(ui->spinBoxStartNumber, 1.0);
    ui->spinBoxStartNumber->setDisabled(false);
    ui->existingSequenceLabel->setVisible(true);

    QDir dir(folderPath);
    if (dir.exists()) {
        int sequenceNum = getSequenceStart(folderPath);
        if(ui->spinBoxStartNumber->value() < sequenceNum + 1)
            ui->spinBoxStartNumber->setValue(sequenceNum + 1);
        if (sequenceNum > 0)
            ui->existingSequenceLabel->setText("Folder exists and last image sequence found = "
                                               + QString::number(sequenceNum));
        else
            ui->existingSequenceLabel->setText("Folder exists but no sequenced images found");
    }
    else {
        ui->spinBoxStartNumber->setValue(1);
        ui->existingSequenceLabel->setText("");
    }
    buildFileNameSequence();
}

void IngestDlg::on_selectFolderBtn_clicked()
{
/*
    Manually select the primary folder.  Set up file sequencing.  Show renaming example.
*/
    if (G::isLogger) G::log("IngestDlg::on_selectFolderBtn_clicked");
    QString root = QStandardPaths::displayName(QStandardPaths::HomeLocation);
    QString path = ui->manualFolderLabel->text();
    if (path.right(1) == "/") path = path.left(path.length() - 1);
    if (!QDir(path).exists()) path = root;
    QString s;
    s = QFileDialog::getExistingDirectory
        (this, tr("Choose Ingest Primary Folder"), path,
        QFileDialog::ShowDirsOnly | QFileDialog::DontResolveSymlinks);
    if (s.length() > 0) {
        // if(s.right(1) != "/") s += "/";
        folderPath = s;
        manualFolderPath = folderPath;
        ui->manualFolderLabel->setText(folderPath);
        ui->manualFolderLabel->setToolTip( ui->manualFolderLabel->text());
        updateFolderPaths();
    }
}

void IngestDlg::on_selectFolderBtn_2_clicked()
{
    if (G::isLogger) G::log("IngestDlg::on_selectFolderBtn_2_clicked");
    QString root = QStandardPaths::displayName(QStandardPaths::HomeLocation);
    QString path = ui->manualFolderLabel_2->text();
    if (path.right(1) == "/") path = path.left(path.length() - 1);
    if (!QDir(path).exists()) path = root;
    QString s;
    s = QFileDialog::getExistingDirectory
        (this, tr("Choose Ingest Backup Folder"), path,
        QFileDialog::ShowDirsOnly | QFileDialog::DontResolveSymlinks);
    if (s.length() > 0) {
        // if(s.right(1) != "/") s += "/";
        folderPath2 = s;
        manualFolderPath2 = folderPath2;
        ui->manualFolderLabel_2->setText(folderPath2);
        ui->manualFolderLabel_2->setToolTip( ui->manualFolderLabel_2->text());
        updateFolderPaths();
    }
}

void IngestDlg::on_selectRootFolderBtn_clicked()
{
    if (G::isLogger) G::log("IngestDlg::on_selectRootFolderBtn_clicked");
    QString root = QStandardPaths::displayName(QStandardPaths::HomeLocation);
    rootFolderPath = QFileDialog::getExistingDirectory
        (this, tr("Choose Root Folder for Primary Ingest Location"), root,
        QFileDialog::ShowDirsOnly | QFileDialog::DontResolveSymlinks);

    if (rootFolderPath.length() > 0) {
        if(rootFolderPath.right(1) != "/") rootFolderPath += "/";
        ui->rootFolderLabel->setText(rootFolderPath);
        ui->rootFolderLabel->setToolTip(ui->rootFolderLabel->text());
    }

    updateFolderPaths();
}

void IngestDlg::on_selectRootFolderBtn_2_clicked()
{
    if (G::isLogger) G::log("IngestDlg::on_selectRootFolderBtn_2_clicked");
    QString root = QStandardPaths::displayName(QStandardPaths::HomeLocation);
    rootFolderPath2 = QFileDialog::getExistingDirectory
        (this, tr("Choose Root Folder for Backup Location"), root,
        QFileDialog::ShowDirsOnly | QFileDialog::DontResolveSymlinks);

    if (rootFolderPath2.length() > 0) {
        if(rootFolderPath2.right(1) != "/") rootFolderPath2 += "/";
        ui->rootFolderLabel_2->setText(rootFolderPath2);
        ui->rootFolderLabel_2->setToolTip(ui->rootFolderLabel_2->text());
    }

    updateFolderPaths();
}

QString IngestDlg::parseTokenString(QFileInfo info, QString tokenString)
{
/*
    Delegates to the shared token parser (Utilities/tokenfilename.h). The token language
    is common to Ingest, Rename and Export -- this used to be a private copy in each, so
    a token added in one place did not appear in the others.
*/
    if (G::isLogger) G::log("IngestDlg::parseTokenString");
    const QString fPath = info.absoluteFilePath();
    if (fPath == "") return "";
    const ImageMetadata m = dm->imMetadata(fPath);
    return TokenFileName::parse(m, info, tokenString, seqNum);
}

void IngestDlg::updateFolderPaths()
{
    if (G::isLogger) G::log("IngestDlg::updateFolderPaths");
    scheduleSummaries();                         // the destination folder changes here
    QStorageInfo d;

    // Auto folders
    if (isAuto) {
        baseFolderDescription = (ui->descriptionLineEdit->text().length() > 0)
                ? ui->descriptionLineEdit->text() : "";
        folderPath = rootFolderPath + fromRootToBaseFolder + baseFolderDescription;
        if (fromRootToBaseFolder + baseFolderDescription != "")
        folderPath += "/";
        /*
        qDebug() << "IngestDlg::"
                 << "\nrootFolderPath        =" << rootFolderPath
                 << "\nfromRootToBaseFolder  =" << fromRootToBaseFolder
                 << "\nbaseFolderDescription =" << baseFolderDescription
                 << "\nfolderPath            =" << folderPath
                    ;
                 // */
        ui->folderLabel->setText(folderPath);
        ui->folderLabel->setToolTip(ui->folderLabel->text());
        drivePath = Utilities::getDrive(rootFolderPath);
//        qDebug() << "IngestDlg::" << "pathDrive =" << drivePath;
        d.setPath(drivePath);
        autoDriveAvailable = d.isValid();
        autoDriveAvailable ? ui->folderLabel->setStyleSheet("") : ui->folderLabel->setStyleSheet(G::cssError);

        baseFolderDescription2 = (ui->descriptionLineEdit_2->text().length() > 0)
                ? ui->descriptionLineEdit_2->text() : "";
        folderPath2 = rootFolderPath2 + fromRootToBaseFolder2 + baseFolderDescription2 + "/";
        ui->folderLabel_2->setText(folderPath2);
        ui->folderLabel_2->setToolTip(ui->folderLabel_2->text());
        drive2Path = Utilities::getDrive(rootFolderPath2);
//        qDebug() << "IngestDlg::" << "pathDrive2 =" << drive2Path;
        d.setPath(drive2Path);
        autoDrive2Available = d.isValid();
        autoDrive2Available ? ui->folderLabel_2->setStyleSheet("") : ui->folderLabel_2->setStyleSheet(G::cssError);

        // reset formating or disabling does not work
        ui->manualFolderLabel->setStyleSheet(G::css);
        ui->manualFolderLabel_2->setStyleSheet(G::css);

        invalidDrive = (!autoDriveAvailable || !autoDrive2Available);
    }
    // Manual folders
    else {
        folderPath = ui->manualFolderLabel->text() + "/";
        ui->manualFolderLabel->setToolTip(ui->manualFolderLabel->text());
        drivePath = Utilities::getDrive(folderPath);
        d.setPath(drivePath);
        manualDriveAvailable = d.isValid();
        manualDriveAvailable ? ui->manualFolderLabel->setStyleSheet("") : ui->manualFolderLabel->setStyleSheet(G::cssError);

        folderPath2 = ui->manualFolderLabel_2->text() + "/";
        ui->manualFolderLabel_2->setToolTip(ui->manualFolderLabel_2->text());
        drive2Path = Utilities::getDrive(folderPath2);
        d.setPath(drive2Path);
        manualDrive2Available = d.isValid();
        manualDrive2Available ? ui->manualFolderLabel_2->setStyleSheet("") : ui->manualFolderLabel_2->setStyleSheet(G::cssError);

        // reset formating or disabling does not work
        ui->folderLabel->setStyleSheet(G::css);
        ui->folderLabel_2->setStyleSheet(G::css);

        invalidDrive = (!manualDriveAvailable || !manualDrive2Available);
    }

    getAvailableStorageMB();
    updateExistingSequence();
    seqStart += getSequenceStart(folderPath);
    buildFileNameSequence();
    updateExistingSequence();
    updateEnabledState();
}

void IngestDlg::buildFileNameSequence()
{
/*
    This function displays what the ingested file paths will be for the 1st, 2nd and last
    file. If the primary location tab is selected the paths to the primary location are shown.
    If the backup location tab is chosen then the backup location paths are shown.
*/
    if (G::isLogger) G::log("IngestDlg::buildFileNameSequence");
    scheduleSummaries();                         // the example path changes here
    if (isInitializing) return;
    // build filename from tokenString
    QString key = ui->filenameTemplatesCB->currentText();
    QString tokenString;
    if (filenameTemplatesMap.contains(key))
        tokenString = filenameTemplatesMap[key];
    else return;

    // seqNum is required by parseTokenString
    seqStart =  ui->spinBoxStartNumber->value();
    seqNum = seqStart;
    QString ext1 = "." + pickList.at(0).suffix().toUpper();
    QString fileName1 =  parseTokenString(pickList.at(0), tokenString) + ext1;

    QString dirPath;
    // use auto
    if (ui->autoRadio->isChecked()) {
        // folderpath based on primary or backup tab selected
        if(ui->autoIngestTab->tabBar()->currentIndex() == 0) dirPath = folderPath;
        else dirPath = folderPath2;
    }
    else {
        dirPath = folderPath;
    }
    qDebug() << "IngestDlg::buildFileNameSequence"
                "folderPath =" << folderPath
                << "fileName1 =" << fileName1
        ;

    if (fileCount == 1) {
        ui->folderPathLabel->setText(dirPath + fileName1);
        ui->folderPathLabel->setToolTip(dirPath + fileName1);
        ui->folderPathLabel_2->setText("");
        ui->folderPathLabel_2->setToolTip("");
        ui->folderPathLabel_3->setText("");
        ui->folderPathLabel_4->setText("");
        ui->folderPathLabel_4->setToolTip("");
        return;
    }

    seqNum++;
    QString ext2 = "." + pickList.at(1).suffix().toUpper();
    QString fileName2 = parseTokenString(pickList.at(1), tokenString) + ext2;
    if (fileCount == 2) {
        ui->folderPathLabel->setText(dirPath + fileName1);
        ui->folderPathLabel->setToolTip(dirPath + fileName1);
        ui->folderPathLabel_2->setText(dirPath + fileName2);
        ui->folderPathLabel_2->setToolTip(dirPath + fileName2);
        ui->folderPathLabel_3->setText("");
        ui->folderPathLabel_4->setText("");
        ui->folderPathLabel_4->setToolTip("");
        return;
    }

    seqNum = seqStart + fileCount - 1;
    QString extN = "." + pickList.at(fileCount - 1).suffix().toUpper();
    QString fileNameN = parseTokenString(pickList.at(fileCount - 1), tokenString) + extN;
    if (fileCount > 2) {
        ui->folderPathLabel->setText(dirPath + fileName1);
        ui->folderPathLabel->setToolTip(dirPath + fileName1);
        ui->folderPathLabel_2->setText(dirPath + fileName2);
        ui->folderPathLabel_2->setToolTip(dirPath + fileName2);
        ui->folderPathLabel_3->setText("...");
        ui->folderPathLabel_4->setText(dirPath + fileNameN);
        ui->folderPathLabel_4->setToolTip(dirPath + fileNameN);
    }
}

void IngestDlg::on_descriptionLineEdit_textChanged(const QString& arg1)
{
    if (G::isLogger) G::log("IngestDlg::on_descriptionLineEdit_textChanged");
    static QString prevText = "";
    // copy primary description to backup description unless it is already different
    QString desc2 = ui->descriptionLineEdit_2->text();
    if (desc2  == prevText) ui->descriptionLineEdit_2->setText(arg1);
    prevText = arg1;
    updateFolderPaths();
    // add description to completer list (move to after dialog closes)
//    QString desc = ui->descriptionLineEdit->text();
//    if (desc.length() > 0) {
//        if (!ingestDescriptionCompleter.contains(desc))
//            ingestDescriptionCompleter << desc;
//    }
}

void IngestDlg::on_descriptionLineEdit_2_textChanged(const QString/* &arg1*/)
{
    if (G::isLogger) G::log("IngestDlg::on_descriptionLineEdit_2_textChanged");
    // add description to completer list (move to after dialog closes)
//    QString desc = ui->descriptionLineEdit->text();
//    if (desc.length() > 0) {
//        if (!ingestDescriptionCompleter.contains(desc))
//            ingestDescriptionCompleter << desc;
//    }
    updateFolderPaths();
}

void IngestDlg::on_spinBoxStartNumber_textChanged(const QString /* &arg1 */)
{
    if (G::isLogger) G::log("IngestDlg::on_spinBoxStartNumber_textChanged");
    buildFileNameSequence();
}

int IngestDlg::getSequenceStart(const QString &path)
{
    if (G::isLogger) G::log("IngestDlg::getSequenceStart");
    QDir dir(path);
    if (!dir.exists()) return 0;

    // filter on images only
    QStringList fileFilters;
    foreach (const QString &str, metadata->supportedFormats)
            fileFilters.append("*." + str);
    dir.setNameFilters(fileFilters);
    dir.setFilter(QDir::Files);

    QStringList numbers;
    numbers << "0" << "1" << "2" << "3" << "4" << "5" << "6" << "7" << "8" <<"9";
    QString seq;    // existing number in file
    QString ch;     // one character
    int sequence = 0;
    bool foundNumber;
    for (int f = 0; f < dir.entryList().size(); ++f) {
        seq = "";
        QString fName = dir.entryList().at(f);
        int period = fName.indexOf(".", 0);
        if (period < 1) continue;
        foundNumber = false;
        for (int i = period; i > 0; i--) {
            ch = fName.mid(i, 1);
            if (numbers.contains(ch)) {
                foundNumber = true;
                seq.insert(0, ch);
            }
            else {
                if (foundNumber) {
                    if (seq.toInt() > sequence) sequence = seq.toInt();
                    break;
                }
            }
        }
    }

    // check if previous ingest to another folder for the same date
    if (seqDate == G::ingestLastSeqDate) {
        if (sequence < G::ingestCount) {
            sequence = G::ingestCount + 1;
        }
    }

    return sequence;
}

void IngestDlg::getAvailableStorageMB()
{
/*
    Return how many MB available on the drive selected that contains path.  If the drive is
    unavailable change its font to red.

    Each time the destination folder parameters are changed for either auto generation or
    manual, updateFolderPaths() is called, where class variables folderPath, folderPath2,
    pathDrive, pathDrive2, autoDriveAvailable and autoDriveAvailable2 are updated and
    this function is called.
*/
    if (G::isLogger) G::log("IngestDlg::getAvailableStorageMB");

    QStorageInfo info(drivePath);
    /*
    qDebug() << "IngestDlg::"
             << "drivePath =" << drivePath
             << "folderPath =" << folderPath
             << "info.name() =" << info.name()
             << "info.rootPath() =" << info.rootPath()
             << "info.displayName()) =" << info.displayName()
             << "info.device() =" << info.device()
             << "info.fileSystemType() =" << info.fileSystemType()
             << "info.isValid() =" << info.isValid()
             << "\ninfo.mountedVolumes() =" << info.mountedVolumes()
                ;
                //*/

    if (info.isValid() && info.rootPath() != "") {
        #ifdef Q_OS_WIN
            if (info.rootPath() == info.displayName()) drive = drivePath;
            else drive = drivePath + " (" + info.displayName() + ")";
        #endif
        #ifndef Q_OS_WIN
            drive = info.displayName();
        #endif
        qint64 bytes = info.bytesAvailable();
        availableMB = bytes / 1024 / 1024;
        QString s = drive + " " + Utilities::formatMemory(bytes);
        if (picksMB > availableMB) ui->drive->setStyleSheet(G::cssError);
        else ui->drive->setStyleSheet("");
        ui->drive->setText(s);
    }
    else {
        ui->drive->setStyleSheet(G::cssError);
        ui->drive->setText("Primary drive " + drivePath + " is unavailable.");
    }

    // backup drive
    info.setPath(drive2Path);
    /*
    qDebug() << "IngestDlg::"
             << "drive2Path =" << drive2Path
             << "folderPath2 =" << folderPath2
             << "info.name() =" << info.name()
             << "info.rootPath() =" << info.rootPath()
             << "info.displayName()) =" << info.displayName()
             << "info.device() =" << info.device()
             << "info.fileSystemType() =" << info.fileSystemType()
             << "info.isValid() =" << info.isValid()
             << "\ninfo.mountedVolumes() =" << info.mountedVolumes()
                ;
                //*/
    if (info.isValid() && info.rootPath() != "") {
        #ifdef Q_OS_WIN
            if (info.rootPath() == info.displayName()) drive2 = drive2Path;
            else drive2 = drive2Path + " (" + info.displayName() + ")";
        #endif
        #ifndef Q_OS_WIN
            drive2 = info.displayName() + ":";
        #endif
        qint64 bytes = info.bytesAvailable();
        availableMB2 = bytes / 1024 / 1024;
        QString s = drive2 + " " + Utilities::formatMemory(bytes);
        if (picksMB > availableMB2) ui->drive_2->setStyleSheet(G::cssError);
        else ui->drive_2->setStyleSheet("");
        ui->drive_2->setText(s);
    }
    else {
        ui->drive_2->setStyleSheet(G::cssError);
        ui->drive_2->setText("Backup drive " + drive2Path + " is unavailable.");
    }
    ui->drive_2->setVisible(isBackup);
}

void IngestDlg::updateEnabledState()
{
    if (G::isLogger) G::log("IngestDlg::updateEnabledState");
    if (isAuto) {
        // auto widgets
        ui->autoIngestTab->tabBar()->setStyleSheet(G::css);
        ui->selectRootFolderBtn->setEnabled(true);
        ui->selectRootFolderBtn_2->setEnabled(true);
        ui->templateLabel1->setEnabled(true);
        ui->templateLabel1_2->setEnabled(true);
        ui->rootFolderLabel->setEnabled(true);
        ui->rootFolderLabel_2->setEnabled(true);
        ui->pathTemplatesCB->setEnabled(true);
        ui->pathTemplatesCB_2->setEnabled(true);
        ui->pathTemplatesBtn->setEnabled(true);
        ui->pathTemplatesBtn_2->setEnabled(true);
        ui->folderDescription->setEnabled(true);
        ui->folderDescription_2->setEnabled(true);
        ui->descriptionLineEdit->setEnabled(true);
        ui->descriptionLineEdit_2->setEnabled(true);
        ui->editDescriptionListBtn->setEnabled(true);
        ui->editDescriptionListBtn_2->setEnabled(true);
        ui->destinationFolderLabel->setEnabled(true);
        ui->destinationFolderLabel_2->setEnabled(true);
        ui->folderLabel->setEnabled(true);
        ui->folderLabel_2->setEnabled(true);

        // manual widgets
        ui->selectFolderBtn->setEnabled(false);
        ui->selectFolderBtn_2->setEnabled(false);
        ui->manualFolderLabel->setEnabled(false);
        ui->manualFolderLabel_2->setEnabled(false);
    }
    else {
        // auto widgets
        ui->autoIngestTab->tabBar()->setStyleSheet("QTabBar::tab {color:" + G::disabledColor.name() + ";}");
        ui->selectRootFolderBtn->setEnabled(false);
        ui->selectRootFolderBtn_2->setEnabled(false);
        ui->templateLabel1->setEnabled(false);
        ui->templateLabel1_2->setEnabled(false);
        ui->rootFolderLabel->setEnabled(false);
        ui->rootFolderLabel_2->setEnabled(false);
        ui->pathTemplatesCB->setEnabled(false);
        ui->pathTemplatesCB_2->setEnabled(false);
        ui->pathTemplatesBtn->setEnabled(false);
        ui->pathTemplatesBtn_2->setEnabled(false);
        ui->folderDescription->setEnabled(false);
        ui->folderDescription_2->setEnabled(false);
        ui->descriptionLineEdit->setEnabled(false);
        ui->descriptionLineEdit_2->setEnabled(false);
        ui->editDescriptionListBtn->setEnabled(false);
        ui->editDescriptionListBtn_2->setEnabled(false);
        ui->destinationFolderLabel->setEnabled(false);
        ui->destinationFolderLabel_2->setEnabled(false);
        ui->folderLabel->setEnabled(false);
        ui->folderLabel_2->setEnabled(false);

        // manual widgets
        ui->selectFolderBtn->setEnabled(true);
        ui->selectFolderBtn_2->setEnabled(true);
        ui->manualFolderLabel->setEnabled(true);
        ui->manualFolderLabel_2->setEnabled(true);
    }

    /* Tooltips: what each button does when it is enabled, and why it is greyed when it
       is not. The backup tab's buttons do the same as the primary tab's. */
    const QString needAuto = tr("Choose \"Automatically generate destination folder\" "
                                "to use this");
    const QString needManual = tr("Choose \"Manually select destination folder\" "
                                  "to use this");
    ui->selectRootFolderBtn->setToolTip(isAuto
        ? tr("Choose the root folder the primary destination path is built under")
        : needAuto);
    ui->selectRootFolderBtn_2->setToolTip(isAuto
        ? tr("Choose the root folder the backup destination path is built under")
        : needAuto);
    const QString pathTemplatesTip = isAuto
        ? tr("Create, rename or edit the templates that build the path from the root "
             "folder to the destination folder")
        : needAuto;
    ui->pathTemplatesBtn->setToolTip(pathTemplatesTip);
    ui->pathTemplatesBtn_2->setToolTip(pathTemplatesTip);
    const QString descriptionListTip = isAuto
        ? tr("Remove items from the list of descriptions offered as you type")
        : needAuto;
    ui->editDescriptionListBtn->setToolTip(descriptionListTip);
    ui->editDescriptionListBtn_2->setToolTip(descriptionListTip);
    ui->selectFolderBtn->setToolTip(!isAuto
        ? tr("Select and create the primary location for the files to be copied to")
        : needManual);
    ui->selectFolderBtn_2->setToolTip(!isAuto
        ? tr("Select and create the backup location for the files to be copied to")
        : needManual);

    // check boxes
    ui->beepChk->setEnabled(isBackgroundIngest);
}

void IngestDlg::on_autoRadio_toggled(bool checked)
{
    if (G::isLogger) G::log("IngestDlg::on_autoRadio_toggled");
    isAuto = checked;
    updateFolderPaths();
}

void IngestDlg::initTokenList()
{
/*
    The token editor lists tokens in this order. Both the order and the token set come
    from the shared table (Utilities/tokenfilename.h), so Ingest, Rename and Export offer
    exactly the same tokens.
*/
    if (G::isLogger) G::log("IngestDlg::initTokenList");
    tokens = TokenFileName::tokens();
}

void IngestDlg::initExampleMap()
{
/*
    Example values shown beside each token in the editor -- from the shared table, so an
    example cannot drift from what parse() actually produces.
*/
    if (G::isLogger) G::log("IngestDlg::initExampleMap");
    exampleMap = TokenFileName::exampleMap();
}

void IngestDlg::on_pathTemplatesCB_currentTextChanged(const QString &arg1)
{
    if (G::isLogger) G::log("IngestDlg::on_pathTemplatesCB_currentTextChanged");

    // When pathTemplatesCB is cleared, this function is signalled, and arg1 == "".
    // Must ignore, else a null item will be appended to QMap pathTemplates
    if (arg1 == "") return;

    QString tokenString = pathTemplatesMap[arg1];
    fromRootToBaseFolder = parseTokenString(pickList.at(0), tokenString);
    if (!isInitializing) pathTemplateSelected = ui->pathTemplatesCB->currentIndex();
    updateFolderPaths();
    seqStart += getSequenceStart(folderPath);
    updateExistingSequence();
}

void IngestDlg::on_pathTemplatesCB_2_currentTextChanged(const QString &arg1)
{
    if (G::isLogger) G::log("IngestDlg::on_pathTemplatesCB_2_currentTextChanged");
    if (arg1 == "") return;
    QString tokenString = pathTemplatesMap[arg1];
    fromRootToBaseFolder2 = parseTokenString(pickList.at(0), tokenString);
    if (!isInitializing) pathTemplateSelected2 = ui->pathTemplatesCB_2->currentIndex();
    updateFolderPaths();
}

void IngestDlg::on_filenameTemplatesCB_currentTextChanged(const QString &arg1)
{
    if (G::isLogger) G::log("IngestDlg::on_filenameTemplatesCB_currentTextChanged");
    if (arg1 == "") return;
    QString tokenString = filenameTemplatesMap[arg1];
    if (!isInitializing) filenameTemplateSelected = ui->filenameTemplatesCB->currentIndex();
    updateExistingSequence();
}

void IngestDlg::on_pathTemplatesBtn_clicked()
{
/*
    Open the token editot.
*/
    if (G::isLogger) G::log("IngestDlg::on_pathTemplatesBtn_clicked");

    // setup TokenDlg
    QMap<QString,QString> usingTokenMap;
    QString title = "Token Editor - Path from Root to Destination Folder";
    int index = ui->pathTemplatesCB->currentIndex();
    int index_2 = ui->pathTemplatesCB_2->currentIndex();
    QString currentText = ui->pathTemplatesCB->currentText();
    QString currentText_2 = ui->pathTemplatesCB_2->currentText();
    // bool showInLoupeView = false;
    TokenDlg *tokenDlg = new TokenDlg(tokens, exampleMap, pathTemplatesMap, usingTokenMap,
                                      index, currentText, title, this);

    tokenDlg->exec();

    // rebuild template list and set to same item as TokenDlg for user continuity
    ui->pathTemplatesCB->clear();
    ui->pathTemplatesCB_2->clear();
    // for some reason ui->pathTemplatesCB->clear() prepends blank item to pathTemplatesMap
    pathTemplatesMap.remove("");
    QMap<QString, QString>::iterator i;
    int row = 0;
    for (i = pathTemplatesMap.begin(); i != pathTemplatesMap.end(); ++i) {
        if (i.key() == "") {
            continue;
        }
        /*
        qDebug() << "IngestDlg::on_pathTemplatesBtn_clicked"
                 << i.key() << i.value(); //*/
        ui->pathTemplatesCB->addItem(i.key());
        ui->pathTemplatesCB_2->addItem(i.key());
        row++;
    }
    int count = ui->pathTemplatesCB->count();
    if (index >= count) index = count - 1;
    if (index_2 >= count) index_2 = count - 1;

    if (Utilities::comboBoxContainsText(ui->pathTemplatesCB, currentText)) {
        ui->pathTemplatesCB->setCurrentIndex(index);
    }
    if (Utilities::comboBoxContainsText(ui->pathTemplatesCB_2, currentText_2)) {
        ui->pathTemplatesCB_2->setCurrentIndex(index_2);
    }

    // make sure ui is updated to the current template
    on_pathTemplatesCB_currentTextChanged(ui->pathTemplatesCB->currentText());
    on_pathTemplatesCB_2_currentTextChanged(ui->pathTemplatesCB_2->currentText());
}

void IngestDlg::on_pathTemplatesBtn_2_clicked()
{
/*
    Performs same function as button on primary tab - just here for convenience and to
    make the ui more intuitive
*/
    if (G::isLogger) G::log("IngestDlg::on_pathTemplatesBtn_2_clicked");
    on_pathTemplatesBtn_clicked();
}

void IngestDlg::on_filenameTemplatesBtn_clicked()
{
    if (G::isLogger) G::log("IngestDlg::on_filenameTemplatesBtn_clicked");
    // setup TokenDlg
    // title is also used to filter warnings, so if you change it here also change
    // it in TokenDlg::updateUniqueFileNameWarning
    QString title = "Token Editor - Destination File Name";
    QMap<QString,QString> usingTokenMap;    // dummy
    int index = ui->filenameTemplatesCB->currentIndex();
    QString currentKey = ui->filenameTemplatesCB->currentText();
    // bool showInLoupeView = false;
    TokenDlg *tokenDlg = new TokenDlg(tokens, exampleMap, filenameTemplatesMap, usingTokenMap,
                                      index, currentKey, title, this);
    tokenDlg->exec();

    // rebuild template list and set to same item as TokenDlg for user continuity
    ui->filenameTemplatesCB->clear();
    QMap<QString, QString>::iterator i;
    int row = 0;
    for (i = filenameTemplatesMap.begin(); i != filenameTemplatesMap.end(); ++i) {
        ui->filenameTemplatesCB->addItem(i.key());
        if (i.key() == currentKey) index = row;
        row++;
    }
    ui->filenameTemplatesCB->setCurrentIndex(index);
    on_filenameTemplatesCB_currentTextChanged(currentKey);
}

void IngestDlg::on_editDescriptionListBtn_clicked()
{
    if (G::isLogger) G::log("IngestDlg::on_editDescriptionListBtn_clicked");
    EditListDlg listDlg(ingestDescriptionListModel, "Description completer list");
    listDlg.exec();
    ingestDescriptionCompleter = ingestDescriptionListModel->stringList();
}

void IngestDlg::on_editDescriptionListBtn_2_clicked()
{
    if (G::isLogger) G::log("IngestDlg::on_editDescriptionListBtn_2_clicked");
    on_editDescriptionListBtn_clicked();
}

void IngestDlg::on_combinedIncludeJpgChk_clicked()
{
    if (G::isLogger) G::log("IngestDlg::on_combinedIncludeJpgChk_clicked");
    combinedIncludeJpg = ui->combinedIncludeJpgChk->isChecked();
    getPicks();
}

void IngestDlg::on_ejectChk_stateChanged(int /*arg1*/)
{
    if (G::isLogger) G::log("IngestDlg::on_ejectChk_stateChanged");
    autoEjectUsb = ui->ejectChk->isChecked();
}

void IngestDlg::on_integrityChk_stateChanged(int /*arg1*/)
{
    if (G::isLogger) G::log("IngestDlg::on_integrityChk_stateChanged");
    integrityCheck = ui->integrityChk->isChecked();
}

void IngestDlg::on_backgroundIngestChk_stateChanged(int /*arg1*/)
{
    if (G::isLogger) G::log("IngestDlg::on_backgroundIngestChk_stateChanged");
    isBackgroundIngest = ui->backgroundIngestChk->isChecked();
    ui->openIngestFolderChk->setEnabled(!isBackgroundIngest);
    ui->ejectChk->setEnabled(!isBackgroundIngest);
    ui->beepChk->setEnabled(isBackgroundIngest);
    if (isBackgroundIngest) {
        ui->ejectChk->setChecked(false);
    }
}

void IngestDlg::on_beepChk_stateChanged(int /*arg1*/)
{
    if (G::isLogger) G::log("IngestDlg::on_beepChk_stateChanged");
    isBackgroundIngestBeep = ui->beepChk->isChecked();
}

void IngestDlg::on_backupChk_stateChanged(int arg1)
{
    if (G::isLogger) G::log("IngestDlg::on_backupChk_stateChanged");
    isBackup = arg1;
    getAvailableStorageMB();
}

void IngestDlg::on_helpBtn_clicked()
{
    if (G::isLogger) G::log("IngestDlg::on_helpBtn_clicked");
    QRect r = QRect(mapToGlobal(QPoint(0, 0)), size());
    new HtmlWindow("Winnow - Ingest Automatic Path",
                   ":/Docs/ingestautopath.html",
                   QSize(800, 700), r, this);
}

void IngestDlg::on_cancelBtn_clicked()
{
    if (G::isLogger) G::log("IngestDlg::on_cancelBtn_clicked");
    reject();
}

void IngestDlg::on_okBtn_clicked()
{
    if (G::isLogger) G::log("IngestDlg::on_okBtn_clicked");
    // check parameters
    if (!parametersOk()) return;

    // add description to completer list (move to after dialog closes)
    QString desc = ui->descriptionLineEdit->text();
    if (desc.length() > 0) {
        if (!ingestDescriptionCompleter.contains(desc))
            ingestDescriptionCompleter << desc;
    }

    quitIfNotEnoughSpace();

    bool backup = ui->backupChk->isChecked();

    // make sure the destination folder exists
    QDir dir(folderPath);
    if (!dir.exists()) {
        if(!dir.mkpath(folderPath)) {
            G::issue("Warning", "Ingest: the destination folder could not be created",
                     "IngestDlg::on_okBtn_clicked", -1, folderPath);
            MsgBox::critical(nullptr, tr("Error"),
                 "The folder \"" + folderPath + "\" was not created.");
            return;
        }
    }

    // make sure the backup folder has been created
    if (backup) {
        QDir dir2(folderPath2);
        if (!dir2.mkpath(folderPath2)) {
            G::issue("Warning", "Ingest: the backup folder could not be created",
                     "IngestDlg::on_okBtn_clicked", -1, folderPath2);
            MsgBox::warning(nullptr, tr("Error"),
                 "The folder \"" + folderPath2 + "\" was not created.");
            return;
        }
    }

    // make sure there is a file name template selected
    QString key = ui->filenameTemplatesCB->currentText();
    if (!filenameTemplatesMap.contains(key)) {
        MsgBox::warning(nullptr, tr("Error"),
             "A file name template must be selected.");
        return;
    }

    if (ui->backgroundIngestChk->isChecked()) {
        QDialog::accept();
    }
    else {
        ingest();
    }
}

void IngestDlg::on_autoIngestTab_currentChanged(int /*index*/)
{
    if (G::isLogger) G::log("IngestDlg::on_autoIngestTab_currentChanged");
    buildFileNameSequence();
}

void IngestDlg::on_openIngestFolderChk_stateChanged(int arg1)
{
    if (G::isLogger) G::log("IngestDlgon_openIngestFolderChk_stateChanged");
    gotoIngestFolder = arg1;
}

void IngestDlg::fontSize()
{
/*
    The font size is determined by the assigned size G::fontsize in combination with the
    display screen viewing percentage.  This function is called by the resize and move
    events in case the user drags the dialog from one screen to another with different
    settings.
*/
    if (G::isLogger) G::log("IngestDlg::fontSize");
    QScreen *screen = qApp->screenAt(geometry().center());
    if (screen == nullptr) return;
    qreal screenScaling = screen->logicalDotsPerInch() / 96;
    int fontPtSize = static_cast<int>(G::strFontSize.toInt() / screenScaling);
    int fontPxSize = static_cast<int>(fontPtSize * G::ptToPx);
    QString titleShift = QString::number(fontPxSize * screenScaling / 2);

    // Font size propagates to children via Qt font inheritance; no per-widget
    // setStyleSheet needed.
    QFont f = font();
    f.setPointSize(G::strFontSize.toInt());
    setFont(f);

    // Title placement shift is QGroupBox geometry, not font, so it stays as CSS.
    QString titlePlacement =
         "QGroupBox {margin-top: " + titleShift + "px;}"
         "QGroupBox::title {top: -"  + titleShift + "px;}";
    setStyleSheet(titlePlacement);

    // Reapply validation state on the folder labels (setFont above doesn't
    // touch widget stylesheets, but adjustSize/font changes may invalidate
    // the prior state-color application).
    ui->folderLabel->setStyleSheet(autoDriveAvailable ? QString("") : G::cssError);
    ui->folderLabel_2->setStyleSheet(autoDrive2Available ? QString("") : G::cssError);

    adjustSize();
}

void IngestDlg::showEvent(QShowEvent *event)
{
    if (G::isLogger) G::log("IngestDlg::showEvent");
    QDialog::showEvent(event);
    // fix formatting glitch (gap at top of dialog)
    resize(width(), height() - 1);
    updateEnabledState();
}

void IngestDlg::keyPressEvent(QKeyEvent *event)
{
/*
    Intercept keystrokes and shortcut click ingest button if "q" or "Q" pressed.  This
    improves ergonomics when the user opens IngestDlg with a "Q" from MW and immediately
    wants to ingest without changing any of the dialog settings.
*/
    if (G::isLogger) G::log("IngestDlg::keyPressEvent");
    QDialog::keyPressEvent(event);
    if (event->key() == Qt::Key_Q) on_okBtn_clicked();
}

void IngestDlg::test()
{
    if (G::isLogger) G::log("IngestDlg::test");
    //ui->folderLabel->setStyleSheet("QLabel {color:" + G::disabledColor.name() + ";}");
    QString key = ui->filenameTemplatesCB->currentText();
    qDebug() << "IngestDlg::test"
             << "filenameTemplatesMap.contains(key) =" << filenameTemplatesMap.contains(key)
             << "key =" << ui->filenameTemplatesCB->currentText()
             << "filenameTemplatesMap =" << filenameTemplatesMap
                ;
}

