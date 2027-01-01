#include "Views/infoview.h"
#include "Utilities/editprogress.h"
#include <optional>
#include "Metadata/keywordpaths.h"
#include "Utilities/versionkey.h"
#include "Main/global.h"
#include "Utilities/htmlwindow.h"
#include "Metadata/xmpembed.h"
#include "Cache/catalog.h"
#include "Datamodel/rowselection.h"
#include "Utilities/cloudroots.h"
#include "Utilities/fileops.h"
#include "Metadata/createddate.h"

InfoDelegate::InfoDelegate(QObject *parent) : QStyledItemDelegate(parent) {}

QSize InfoDelegate::sizeHint(const QStyleOptionViewItem &option, const QModelIndex &index) const
{
    index.isValid();          // suppress compiler warning
    int height = qRound(G::strFontSize.toInt() * 1.7 * G::ptToPx);
    return QSize(option.rect.width(), height);
}

void InfoDelegate::updateEditorGeometry(QWidget *editor, const QStyleOptionViewItem &option, const QModelIndex &index) const
{
    /*  THE RIGHT EDGE IS THE CELL'S. It used to be pushed 19 px past the cell and pulled
        back by the stylesheet's margin-right: 20px (InfoView::mousePressEvent) -- but the
        value column already runs to the viewport's edge, so the 19 px were clipped and
        only the margin survived: the edit box stopped ~20 px short of the cell. Left and
        vertical offsets still pair with the stylesheet so the text does not jump. */
    int leftOffset = 4;
    int topOffset = 1;
    QPoint topLeft(option.rect.left() - leftOffset, option.rect.top() + topOffset);
    QPoint bottomRight(option.rect.right(), option.rect.bottom());
    QRect editRect(topLeft, bottomRight);
    editor->setGeometry(editRect);
}

QWidget *InfoDelegate::createEditor(QWidget *parent, const QStyleOptionViewItem &option,
                                    const QModelIndex &index) const
{
/*
    A blank Created* shows its format as a gray template, YYYY-MM-DD HH:MM:SS, which the
    user types over (QLineEdit placeholder: gone at the first keystroke). The popup
    saying only the year is needed is InfoView::mousePressEvent's.
*/
    QWidget *editor = QStyledItemDelegate::createEditor(parent, option, index);
    auto *lineEdit = qobject_cast<QLineEdit *>(editor);
    if (lineEdit && index.column() == 1
        && index.siblingAtColumn(0).data().toString() == "Created*") {
        lineEdit->setPlaceholderText("YYYY-MM-DD HH:MM:SS");
        QPalette pal = lineEdit->palette();
        pal.setColor(QPalette::PlaceholderText, G::disabledColor);
        lineEdit->setPalette(pal);
        /*  And in the style sheet, which the view's QLineEdit sheet (mousePressEvent)
            would otherwise win over the palette with. Merges with that sheet. */
        lineEdit->setStyleSheet("QLineEdit { placeholder-text-color: "
                                + G::disabledColor.name() + "; }");
    }
    return editor;
}

void InfoDelegate::setTextColor(const QColor &color)
{
    textColor = color;
}

void InfoDelegate::paint(QPainter *painter, const QStyleOptionViewItem &option, const QModelIndex &index) const
{
    painter->save();

    int y1 = option.rect.top();
    int y2 = option.rect.bottom();


    QLinearGradient categoryBackground;
    categoryBackground.setStart(0, y1);
    categoryBackground.setFinalStop(0, y2);
    categoryBackground.setColorAt(0, G::headerGradientTop);
    categoryBackground.setColorAt(1, G::headerGradientBottom);

    int hOffset = 11;
    int vOffset = 1;
    QPoint topLeft(option.rect.left() + hOffset, option.rect.top() - vOffset);
    QPoint bottomRight(option.rect.bottomRight());
    QRect textRect(topLeft, bottomRight);

    if (index.parent() == QModelIndex() && index.column() == 0) {
        painter->fillRect(option.rect, categoryBackground);
        QPen catPen(Qt::white);
        painter->setPen(catPen);
        /* Expand/collapse arrow left of the category title (File:, Camera:, ...), the
           same pixmaps the Preferences and Develop panels draw. The view has no
           indentation, so the native branch indicator is never shown. */
        constexpr int decoSize = 9;
        constexpr int decoLeft = 5;
        const bool isExpanded = option.state.testFlag(QStyle::State_Open);
        static const QPixmap branchClosed(":/images/branch-closed-winnow.png");
        static const QPixmap branchOpen(":/images/branch-open-winnow.png");
        const int x = option.rect.left() + decoLeft;
        const int y = option.rect.top() + (option.rect.height() - decoSize) / 2;
        painter->drawPixmap(x, y, decoSize, decoSize, isExpanded ? branchOpen : branchClosed);
        textRect.setLeft(x + decoSize + G::decorationTitleGap);
    }
    QString text = index.data().toString();
    QFont font = painter->font();
    font.setPointSize(G::strFontSize.toInt());
    painter->setFont(font);

    QString elidedText;
    if (index.column() == 0)
        elidedText = text;
    else
        elidedText = painter->fontMetrics().elidedText(text, Qt::ElideMiddle, textRect.width());

    // painter->setPen(QColor(G::textShade,G::textShade,G::textShade));
    painter->setPen(textColor);
    /*  An edited value's '*' in G::darkRed (Created*): the name, then its star. */
    if (index.column() == 0 && elidedText.endsWith('*')
        && index.data(EditedRole).toBool()) {
        const QString name = elidedText.chopped(1);
        painter->drawText(textRect, Qt::AlignVCenter|Qt::TextSingleLine, name);
        QRect starRect = textRect;
        starRect.setLeft(textRect.left() + painter->fontMetrics().horizontalAdvance(name));
        painter->setPen(G::darkRed);
        painter->drawText(starRect, Qt::AlignVCenter|Qt::TextSingleLine, "*");
    }
    else {
        painter->drawText(textRect, Qt::AlignVCenter|Qt::TextSingleLine, elidedText);
    }

    painter->setPen(QColor(75,75,75));
    painter->drawRect(option.rect);

    painter->restore();
}




/*
    This class shows information in a two column table.

    Column 0 = Item Description
    Column 1 = Item Value
    Column 2 = Flag to show or hide row (hidden)

    It is used to show some file, image and application state information.
*/

InfoView::InfoView(QWidget *parent, DataModel *dm, Metadata *metadata, IconView *thumbView, Filters *filters, BuildFilters *buildFilters)
    : QTreeView(parent)
{
    if (G::isLogger) G::log("InfoView::InfoView");    this->dm = dm;
    this->metadata = metadata;
    this->thumbView = thumbView;        // req'd to update metadata in dm for selections
    this->filters = filters;
    this->buildFilters = buildFilters;

    ok = new QStandardItemModel(this);
    setupOk();
    setModel(ok);

    setRootIsDecorated(true);
    setIndentation(0);
    setExpandsOnDoubleClick(false);
    setHeaderHidden(true);
    setAlternatingRowColors(true);
    setEditTriggers(QAbstractItemView::SelectedClicked);
    // setup headers
    setFirstColumnSpanned(0, QModelIndex(), true);  // File:
    setFirstColumnSpanned(1, QModelIndex(), true);  // Camera:
    setFirstColumnSpanned(2, QModelIndex(), true);  // Tags:
    setFirstColumnSpanned(3, QModelIndex(), true);  // Status:
    expandAll();
    hideColumn(2);
    setColumn0Width();
    setTabKeyNavigation(false);

    infoDelegate = new InfoDelegate(this);
    setItemDelegate(infoDelegate);

    // setStyleSheet - see InfoView::mousePressEvent also for editing style
    // otherwise see custon delegate InfoDelegate

    // InfoView menu
	infoMenu = new QMenu("");
    copyInfoAction = new QAction(tr("Copy item"), this);

    // metadata fields that can be edited
    editFields << "Created*" << "Title*" << "Creator*" << "Copyright*" << "Email*" << "Url*";

    connect(this, &InfoView::setValDm, dm, &DataModel::setValDm);

    connect(this, SIGNAL(customContextMenuRequested(QPoint)),
            SLOT(showInfoViewMenu(QPoint)));

    connect(ok, &QStandardItemModel::dataChanged, this, &InfoView::dataChanged);

    /* The Tags header says where an edit to the SELECTION is saved, so it follows the
       selection set, not only the current image. Coalesced: a rubber band emits
       selectionChanged for every row it crosses. */
    saveNoteTimer = new QTimer(this);
    saveNoteTimer->setSingleShot(true);
    saveNoteTimer->setInterval(150);
    connect(saveNoteTimer, &QTimer::timeout, this, &InfoView::updateSaveNote);
    connect(dm->selectionModel, &QItemSelectionModel::selectionChanged,
            saveNoteTimer, qOverload<>(&QTimer::start));
    /*
    connect(itemDelegate(), &QStyledItemDelegate::closeEditor, this, &InfoView::editorClosed);
    connect(selectionModel(), &QItemSelectionModel::selectionChanged, this, &InfoView::selChanged);
    connect(this, &QAbstractItemView::activated, this, &InfoView::styleBackground);
    //*/
}

void InfoView::enable(bool isEnable)
{
    QColor textColor = isEnable ? G::textColor : G::disabledColor;
    infoDelegate->setTextColor(textColor);
    update();
    setEnabled(isEnable);
}

void InfoView::dataChanged(const QModelIndex &idx1, const QModelIndex&, const QVector<int> &roles)
{
/*
    Updates the datamodel for info items that can be edited: title, creator, copyright,
    email and url (at present). This is used in Embel (ie image title) and "Show shooting
    data".

    dataChanged is triggered twice for the same edit so count is used to only process
    once.

    The signal dataEdited is emitted, which triggers Embel to update the text fields.
    This will only work if Embel::isRemote == false.

    The signal updateFilter is emitted, which triggers BuildFilters to rebuild category
    items in the filter criterea tree (Filters).
*/
    if (ignoreDataChange || G::isInitializing) return;
    static int count = 0;
    QString src = "InfoView::dataChanged";
    if (count == 0) {
        bool isEditable = ok->itemFromIndex(idx1)->isEditable();
        QString field;
        /*  The status bar row for a write that runs past a second (EditProgress). Held
            out here so it stays up through the filter update below. */
        std::optional<EditProgress> editProgress;
        // dm->sf->suspend(true,  "InfoView::dataChanged count = 0");
        if (isEditable) {
            QModelIndexList selection = RowSelection::Rows(thumbView->selectionModel());
            int n = selection.count();

            // copy selection to list of dm rows (proxy filter changes during iteration when change datamodel)
            QList<int> rows;
            for (int i = 0; i < n; ++i) {
                int dmRow = dm->modelRowFromProxyRow(selection.at(i).row());
                rows.append(dmRow);
            }

            QModelIndex idx0 = ok->index(idx1.row(), 0, idx1.parent());
            field = idx0.data().toString();

            /*  The capture date is not text: parsed, written as exif:DateTimeOriginal,
                and it moves Year, Month and Day. See editCreated. */
            if (field == "Created*") {
                editCreated(idx1.data().toString(), rows);
                count++;
                if (count > 1) count = 0;
                return;
            }

            editProgress.emplace(field.chopped(field.endsWith('*') ? 1 : 0), n);

            /*  Title, creator, copyright, email and url are the FILE's, shared by a
                master and its versions: an edit on a version row is made on its master's
                row and file (written once per file), then copied to the whole group
                (DataModel::syncSharedToVersions). */
            QSet<QString> filesWritten;
            PathValues before, after;           // per file, for Edit > Undo
            static const QHash<QString, int> fieldColumn = {
                {"Title*", G::TitleColumn}, {"Creator*", G::CreatorColumn},
                {"Copyright*", G::CopyrightColumn}, {"Email*", G::EmailColumn},
                {"Url*", G::UrlColumn}};
            const int editedColumn = fieldColumn.value(field, -1);
            for (int i = 0; i < n; i++) {
                /*  rows, NOT selection.at(i).row(). That is a PROXY row, and using it
                    as a datamodel row named a different image whenever the two differ
                    (a sort, a filter, a multi-folder or catalog set): the edit and its
                    write went to that image. With "Permit image file modification" on,
                    a title typed for one JPEG was written INTO another image's file. */
                int dmRow = rows.at(i);
                QString fPath = dm->index(dmRow, G::PathColumn).data(G::KeyRole).toString();
                if (VersionKey::isVersion(fPath)) {
                    fPath = VersionKey::sourceOf(fPath);
                    dmRow = dm->rowFromKey(fPath);
                    if (dmRow < 0) continue;
                }
                if (filesWritten.contains(fPath)) continue;     // a master and its version
                filesWritten.insert(fPath);
                if (editedColumn >= 0) {
                    before.append({fPath, dm->index(dmRow, editedColumn).data(Qt::EditRole)
                                              .toString()});
                    after.append({fPath, idx1.data().toString()});
                }
                if (field == "Title*") {
                    QString s = idx1.data().toString();
                    emit setValDm(dmRow, G::TitleColumn, s, dm->instance, src, Qt::EditRole);
                    emit setValDm(dmRow, G::TitleColumn, s, dm->instance, src, Qt::ToolTipRole);
                }
                if (field == "Creator*") {
                    QString s = idx1.data().toString();
                    emit setValDm(dmRow, G::CreatorColumn, s, dm->instance, src, Qt::EditRole);
                    emit setValDm(dmRow, G::CreatorColumn, s, dm->instance, src, Qt::ToolTipRole);
                }
                if (field == "Copyright*") {
                    QString s = idx1.data().toString();
                    emit setValDm(dmRow, G::CopyrightColumn, s, dm->instance, src, Qt::EditRole);
                    emit setValDm(dmRow, G::CopyrightColumn, s, dm->instance, src, Qt::ToolTipRole);
                }
                if (field == "Email*") {
                    QString s = idx1.data().toString();
                    emit setValDm(dmRow, G::EmailColumn, s, dm->instance, src, Qt::EditRole);
                    emit setValDm(dmRow, G::EmailColumn, s, dm->instance, src, Qt::ToolTipRole);
                }
                if (field == "Url*") {
                    QString s = idx1.data().toString();
                    emit setValDm(dmRow, G::UrlColumn, s, dm->instance, src, Qt::EditRole);
                    emit setValDm(dmRow, G::UrlColumn, s, dm->instance, src, Qt::ToolTipRole);
                }

                // write to sidecar
                // qDebug() << "InfoView::dataChanged  field =" << field << "srcFuntion =" << srcFunction;
                dm->imMetadata(fPath, true);    // true = update metadata->m struct for image
                metadata->writeXMP(fPath, "InfoView::dataChanged");
                dm->syncSharedToVersions(fPath);
                editProgress->step(i + 1);
            }

            // Update embellished text fields - Embel::refreshTexts
            emit dataEdited();
            pruneUnchanged(before, after);
            if (!before.isEmpty()) emit fieldEdited(field, before, after);

            /*  NO POPUP RESET HERE. This branch used to open the popup's progress bar
                and reset() the popup after, which never showed anything (nothing
                painted it) but could dismiss an unrelated popup such as the
                focus-stack "completed" message. EditProgress resets the popup only when
                it put it up itself. */
            editProgress->phase("updating the filters");
        }
        dm->sf->suspend(false, "InfoView::dataChanged count = 0");

        /* update filters
        must execute in order:
        - suspend proxy updates
        - update filter category
        - if cat checked clear selection
        - update proxy (filterChange) */

        if (field == "Title*") {
            dm->sf->suspend(true, "InfoView::dataChanged Title");
            /*  runSync: filterChange follows, and an async category rebuild racing it is
                a use-after-free -- see the contract in BuildFilters::updateCategory. */
            buildFilters->updateCategory(BuildFilters::TitleEdit,
                                         BuildFilters::NoAfterAction, /*runSync*/ true);
            //emit updateFilter(BuildFilters::TitleEdit, BuildFilters::NoAfterAction);
            if (filters->isAnyCatItemChecked(filters->titles))
                thumbView->selectionModel()->clear();
            emit filterChange("InfoView::dataChanged");
        }
        if (field == "Creator*") {
            dm->sf->suspend(true, "InfoView::dataChanged Creator");
            // runSync: filterChange follows -- see the Title branch above.
            buildFilters->updateCategory(BuildFilters::CreatorEdit,
                                         BuildFilters::NoAfterAction, /*runSync*/ true);
            //emit updateFilter(BuildFilters::CreatorEdit, BuildFilters::NoAfterAction);
            if (filters->isAnyCatItemChecked(filters->creators))
                thumbView->selectionModel()->clear();
            emit filterChange("InfoView::dataChanged");
        }
    }
    count++;
    if (count > 1) count = 0;
}

void InfoView::refreshCurrent()
{
/*
    Show the current image again after an edit. The CURRENT INDEX of the thumbnail view,
    not dm->currentSfRow: in a Library set that read 0 while the current image was
    12440, and the panel showed row 0's image -- another file -- after a Created* edit.
*/
    const QModelIndex cur = thumbView->selectionModel()->currentIndex();
    const int sfRow = cur.isValid() ? cur.row() : dm->currentSfRow;
    if (sfRow >= 0 && sfRow < dm->sf->rowCount()) updateInfo(sfRow);
}

void InfoView::editCreated(const QString &text, const QList<int> &rows)
{
/*
    The Metadata panel's Created* edit, on every selected image (rows are datamodel rows).

    The user types the capture date as YYYY-MM-DD HH:mm:ss, or any leading part of it,
    which is the START of the period it names: "1997-10" is 1997-10-01 00:00:00
    (CreatedDate::fromUserText). Text that is not a date is refused and said so, and the
    date shown goes back to what it was.

    Like the text fields, the date is the FILE's: a version row's edit is made on its
    master's file, once per file, and DataModel::setCreatedDate carries it to the
    versions. The model takes it first (with Year, Month and Day), then writeXMP writes
    exif:DateTimeOriginal -- into the image or its sidecar, as for a title. The date the
    image itself records is never changed; Created*'s '*' turns G::darkRed while the two
    differ, and entering the image's own date again clears it.
*/
    if (G::isLogger) G::log("InfoView::editCreated", text);
    const QString src = "InfoView::editCreated";
    const QDateTime dt = CreatedDate::fromUserText(text);
    if (!dt.isValid()) {
        G::popup->showPopup("\"" + text.toHtmlEscaped() + "\" is not a date. Enter the "
                            "capture date as " + G::keyHtml("YYYY-MM-DD HH:mm:ss") +
                            ", or the start of it: 1997-10 is 1997-10-01 00:00:00.",
                            5000);
        refreshCurrent();     // put the date back
        return;
    }
    const QString newText = CreatedDate::toText(dt);

    /*  THE OLD SPOT: the image beside the current one, not itself being edited. When the
        grid is sorted by Created the edit moves the edited images to their new dates;
        Previous in the filter history comes back here (MW::recordResortHistory). Taken
        before the edit, while the proxy still has the old order. */
    QString oldSpotKey;
    {
        QItemSelectionModel *sel = thumbView->selectionModel();
        const QModelIndex cur = sel->currentIndex();
        const int n = dm->sf->rowCount();
        if (cur.isValid()) {
            for (int step : {1, -1}) {
                for (int r = cur.row() + step; r >= 0 && r < n; r += step) {
                    if (sel->isRowSelected(r, QModelIndex())) continue;
                    oldSpotKey = dm->sf->index(r, G::PathColumn).data(G::KeyRole).toString();
                    break;
                }
                if (!oldSpotKey.isEmpty()) break;
            }
        }
    }

    EditProgress editProgress("Created", rows.size());
    QSet<QString> filesWritten;
    PathValues before, after;               // per file, for Edit > Undo
    int failed = 0;
    for (int i = 0; i < rows.size(); ++i) {
        int dmRow = rows.at(i);
        QString fPath = dm->index(dmRow, G::PathColumn).data(G::KeyRole).toString();
        if (VersionKey::isVersion(fPath)) {
            fPath = VersionKey::sourceOf(fPath);
            dmRow = dm->rowFromKey(fPath);
            if (dmRow < 0) continue;
        }
        if (filesWritten.contains(fPath)) continue;     // a master and its version
        filesWritten.insert(fPath);
        const QString oldText =
            CreatedDate::toText(dm->index(dmRow, G::CreatedColumn).data().toDateTime());
        if (oldText == newText) continue;
        before.append({fPath, oldText});
        after.append({fPath, newText});

        dm->setCreatedDate(dmRow, dt);
        dm->imMetadata(fPath, true);        // true = update metadata->m struct for image
        metadata->m.createdDateWrite = true;
        if (!metadata->writeXMP(fPath, src)) ++failed;
        metadata->m.createdDateWrite = false;
        editProgress.step(i + 1);
    }

    if (!before.isEmpty()) {
        emit fieldEdited("Created*", before, after);
        emit createdEdited(oldSpotKey);
    }
    emit dataEdited();                      // Embel texts and the loupe's info overlay
    refreshCurrent();
    if (failed) {
        G::popup->showPopup(QString("The new capture date could not be saved for %1 of "
                                    "%2 images. It is shown until the folder is "
                                    "reloaded. See Help > Logs > View session issues.")
                                .arg(failed).arg(before.size()), 5000);
    }
}

void InfoView::refreshLayout()
{
    if (G::isLogger) G::log("InfoView::refreshLayout");
    setColumn0Width();
    scheduleDelayedItemsLayout();
}

void InfoView::showInfoViewMenu(QPoint pt)
{
    if (G::isLogger) G::log("InfoView::showInfoViewMenu");    selectedEntry = indexAt(pt);
	if (selectedEntry.isValid())
    	infoMenu->popup(viewport()->mapToGlobal(pt));
}

void InfoView::setColumn0Width()
{
    if (G::isLogger) G::log("InfoView::setColumn0Width");
    QFont ft = this->font();
    ft.setPixelSize(static_cast<int>(G::strFontSize.toInt() * 1.333/* * G::ptToPx*/));
    QFontMetrics fm(ft);
    #ifdef Q_OS_MAC
    setColumnWidth(0, fm.boundingRect("Shutter speed").width());
    #else
    setColumnWidth(0, fm.boundingRect("---Shutter speed---").width());
    #endif
}

void InfoView::setupOk()
{
/*
    The datamodel called (ok) holds all metadata items shown in the InfoView
    QTableView. It contains three columns:

        (0) The name of the information item
        (1) The value of the information item
        (2) A boolean flag to show or hide a row of the table

    The information items are metadata about the file, such as name or path;
    information about the image, such as aperture or dimensions; and application
    status information, such as number of items picked or current item selected.

    If any of the editable fields change then MW::metadataChanged is triggered.
*/
    if (G::isLogger) G::log("InfoView::setupOk");
    srcFunction = "setupOk";
    ok->setHorizontalHeaderItem(0, new QStandardItem(QString("Field")));
    ok->setHorizontalHeaderItem(1, new QStandardItem(QString("Value")));
    ok->setHorizontalHeaderItem(2, new QStandardItem(QString("Show")));

    // create all the category rows req'd using global enum categories
    ok->insertRows(0, categoriesEnd);

    ok->setData(ok->index(fileInfoCat, 0), "File:");
    ok->setData(ok->index(imageInfoCat, 0), "Camera:");
    ok->setData(ok->index(tagInfoCat, 0), "Tags: *editable");
    ok->setData(ok->index(statusInfoCat, 0), "Status:");

    fileInfoIdx = ok->index(fileInfoCat, 0, QModelIndex());
    imageInfoIdx = ok->index(imageInfoCat, 0);
    tagInfoIdx = ok->index(tagInfoCat, 0);
    statusInfoIdx = ok->index(statusInfoCat, 0);

    // create the data rows for each category
    ok->insertRows(0, fileInfoRowsEnd, fileInfoIdx);
    ok->insertColumns(0, 3, fileInfoIdx);

    ok->insertRows(0, imageInfoRowsEnd, imageInfoIdx);
    ok->insertColumns(0, imageInfoRowsEnd, imageInfoIdx);

    ok->insertRows(0, tagInfoRowsEnd, tagInfoIdx);
    ok->insertColumns(0, tagInfoRowsEnd, tagInfoIdx);

    ok->insertRows(0, statusInfoRowsEnd, statusInfoIdx);
    ok->insertColumns(0, statusInfoRowsEnd, statusInfoIdx);

    // Set field description
    ok->setData(ok->index(FolderRow, 0, fileInfoIdx), "Folder");
    ok->setData(ok->index(FileNameRow, 0, fileInfoIdx), "File name");
    ok->setData(ok->index(LocationRow, 0, fileInfoIdx), "Path");
    ok->setData(ok->index(SizeRow, 0, fileInfoIdx), "Size");
    ok->setData(ok->index(CreatedRow, 0, fileInfoIdx), "Created*");
    ok->setData(ok->index(ModifiedRow, 0, fileInfoIdx), "Modified");
    ok->setData(ok->index(DimensionsRow, 0, fileInfoIdx), "Dimensions");
    ok->setData(ok->index(PreviewDimensionsRow, 0, fileInfoIdx), "Preview dim");
    ok->setData(ok->index(CroppedDimensionsRow, 0, fileInfoIdx), "Cropped dim");
    ok->setData(ok->index(MegaPixelsRow, 0, fileInfoIdx), "Megapixels");
    ok->setData(ok->index(ModelRow, 0, imageInfoIdx), "Model");
    ok->setData(ok->index(LensRow, 0, imageInfoIdx), "Lens");
    ok->setData(ok->index(ShutterSpeedRow, 0, imageInfoIdx), "Shutter speed");
    ok->setData(ok->index(ApertureRow, 0, imageInfoIdx), "Aperture");
    ok->setData(ok->index(ISORow, 0, imageInfoIdx), "ISO");
    ok->setData(ok->index(ExposureCompensationRow, 0, imageInfoIdx), "EC");
    ok->setData(ok->index(FocalLengthRow, 0, imageInfoIdx), "Focal length");
    ok->setData(ok->index(TitleRow, 0, tagInfoIdx), "Title*");
    ok->setData(ok->index(CreatorRow, 0, tagInfoIdx), "Creator*");
    ok->setData(ok->index(CopyrightRow, 0, tagInfoIdx), "Copyright*");
    ok->setData(ok->index(EmailRow, 0, tagInfoIdx), "Email*");
    ok->setData(ok->index(UrlRow, 0, tagInfoIdx), "Url*");
    ok->setData(ok->index(GPSCoordRow, 0, tagInfoIdx), "GPS");
    ok->setData(ok->index(KeywordRow, 0, tagInfoIdx), "Keywords");
    ok->setData(ok->index(PositionRow, 0, statusInfoIdx), "Position");
    ok->setData(ok->index(ZoomRow, 0, statusInfoIdx), "Zoom");
    ok->setData(ok->index(SelectedRow, 0, statusInfoIdx), "Selected");
    ok->setData(ok->index(PickedRow, 0, statusInfoIdx), "Picked");
    ok->setData(ok->index(CacheRow, 0, statusInfoIdx), "Cache");
    ok->setData(ok->index(FreeMemRow, 0, statusInfoIdx), "Free Memory");
    ok->setData(ok->index(MonitorRow, 0, statusInfoIdx), "Monitor");

    // tooltip for EC
    ok->setData(ok->index(ExposureCompensationRow, 0, imageInfoIdx), "Exposure Compensation", Qt::ToolTipRole);
    ok->setData(ok->index(CreatedRow, 0, fileInfoIdx),
                "The capture date. Click the value to change it: YYYY-MM-DD HH:mm:ss, or "
                "the start of it (1997-10 is 1997-10-01 00:00:00). A red * means it has "
                "been changed from the date the image records.", Qt::ToolTipRole);

    // set default to show all rows - overridden in preferences
    // set all items not editable
    for(int row = 0; row < ok->rowCount(); row++) {
        ok->setData(ok->index(row, 2), true);
        ok->itemFromIndex(ok->index(row, 0))->setEditable(false);
        ok->itemFromIndex(ok->index(row, 1))->setEditable(false);
        for (int childRow = 0; childRow < ok->rowCount(ok->index(row, 0)); childRow++) {
            ok->setData(ok->index(childRow, 2, ok->index(row, 0)), true);
            ok->itemFromIndex(ok->index(childRow, 0, ok->index(row, 0)))->setEditable(false);
            ok->itemFromIndex(ok->index(childRow, 1, ok->index(row, 0)))->setEditable(false);
        }
    }

    // set editable fields
//    ok->itemFromIndex(ok->index(ModelRow, 1, imageInfoIdx))->setEditable(true);
    ok->itemFromIndex(ok->index(CreatedRow, 1, fileInfoIdx))->setEditable(true);
    ok->itemFromIndex(ok->index(TitleRow, 1, tagInfoIdx))->setEditable(true);
    ok->itemFromIndex(ok->index(CreatorRow, 1, tagInfoIdx))->setEditable(true);
    ok->itemFromIndex(ok->index(CopyrightRow, 1, tagInfoIdx))->setEditable(true);
    ok->itemFromIndex(ok->index(EmailRow, 1, tagInfoIdx))->setEditable(true);
    ok->itemFromIndex(ok->index(UrlRow, 1, tagInfoIdx))->setEditable(true);

    connect(ok, SIGNAL(dataChanged(QModelIndex,QModelIndex,QVector<int>)),
            this, SLOT(showOrHide()));
    srcFunction = "";
}

void InfoView::showOrHide()
{
/*
    Shows or hides each metadata item in the metadata panel based on the boolean
    flag in the datamodel ok.  The show/hide is set in the prefdlg, which is in
    sync with ok.

    When called, the function iterates through all the metadata items in ok and
    looks for the field in ok. It then shows or hides the table row based on the ok
    show flag.
*/
    if (G::isLogger) G::log("InfoView::showOrHide");
    bool okToShow;
    for(int row = 0; row < ok->rowCount(); row++) {
        QModelIndex parentIdx = ok->index(row, 0);
        okToShow = ok->index(row, 2).data().toBool();
        setRowHidden(row, QModelIndex(), !okToShow);
        for (int childRow = 0; childRow < ok->rowCount(parentIdx); childRow++) {
            okToShow = ok->index(childRow, 2, parentIdx).data().toBool();
            setRowHidden(childRow, parentIdx, !okToShow);
        }
    }
}

void InfoView::clearInfo()
{
/*
    Clear all the values but leave the keys and flags alone
*/
    if (G::isLogger) G::log("InfoView::clearInfo");
    srcFunction = "clearInfo";
    ignoreDataChange = true;
    for(int row = 0; row < ok->rowCount(); row++) {
        QModelIndex parentIdx = ok->index(row, 0);
        for (int childRow = 0; childRow < ok->rowCount(parentIdx); childRow++) {
            ok->setData(ok->index(childRow, 1, parentIdx), "");
        }
    }
    ok->setData(ok->index(CreatedRow, 0, fileInfoIdx), false, InfoDelegate::EditedRole);
    /* Clearing the values blanks the display but leaves ToolTipRole holding the
       previous image's values; refresh tooltips so cleared cells show none. */
    updateTooltips();
    ignoreDataChange = false;
    srcFunction = "";
}

void InfoView::copyEntry()
{
    if (G::isLogger) G::log("InfoView::copyEntry");
//    qDebug() << "InfoView::copyEntry"
//             << "\nselectedEntry =" << selectedEntry
//             << "\nok->itemFromIndex(selectedEntry)->toolTip() =" << ok->itemFromIndex(selectedEntry)->toolTip()
//                ;
    if (selectedEntry.isValid()) {
        QModelIndex idx = ok->index(selectedEntry.row(), 1, selectedEntry.parent());
        QString text = idx.data().toString().trimmed();
        qDebug() << "InfoView::copyEntry"
                 << "\nselectedEntry =" << selectedEntry
                 << "\ntext =" << text
                    ;
        QApplication::clipboard()->setText(text);
//        QApplication::clipboard()->setText(ok->itemFromIndex(selectedEntry)->toolTip());
    }
}

int InfoView::saveTarget(const QString &path, bool inCloud)
{
/*
    Where Metadata::writeXMP puts an edit to this file: the same test it makes. A cloud
    placeholder (inCloud) is never written into, as that would download it first.
*/
    if (G::modifySourceFiles && !inCloud && XmpEmbed::canEmbed(path)) return InFile;
    return FileOps::usesFullNameSidecar(path) ? WinnowSidecar : SharedSidecar;
}

int InfoView::selectionSaveTargets() const
{
/*
    The SaveTarget bits of every selected image, as an edit applies to all of them. Stops
    once the answer cannot change the note. Reads only the datamodel, never the disk: the
    selection can be the whole Library, on a network drive.
*/
    int targets = 0;
    const int inCloud = int(Catalog::Availability::InCloud);
    const QModelIndexList rows = RowSelection::Rows(dm->selectionModel);
    for (const QModelIndex &idx : rows) {
        const int row = idx.row();
        const QString path = dm->sf->index(row, G::PathColumn)
                                 .data(G::SourcePathRole).toString();
        if (path.isEmpty()) continue;
        targets |= saveTarget(path, dm->sf->index(row, G::AvailabilityColumn)
                                            .data().toInt() == inCloud);
        const bool sidecar = targets & (WinnowSidecar | SharedSidecar);
        if (sidecar && (targets & InFile)) break;
        if (!G::modifySourceFiles && targets == (WinnowSidecar | SharedSidecar)) break;
    }
    return targets;
}

void InfoView::updateSaveNote()
{
/*
    Where an edit goes. It depends on the format, on "Permit image file modification" and
    on whether the file is on this computer, and only some of the answers are visible to
    Lightroom -- which for JPEG, TIFF, PNG and DNG reads the file and ignores any sidecar.
    Said on the Tags header, in view while the user edits, rather than only in the
    preference. With several images selected it speaks for all of them, since the edit
    goes to all of them.
*/
    if (G::isLogger) G::log("InfoView::updateSaveNote");
    const QModelIndex tags = ok->index(tagInfoCat, 0);
    QString where;
    QString tip = "Click category to expand/collapse";
    const QString toggle = "Permit image file modification (Preferences > General, or "
                           "the status bar delta button)";
    const bool several = RowSelection::Count(dm->selectionModel) > 1;
    const bool embeds = XmpEmbed::canEmbed(fPath);
    /* asked of the disk only when it matters: one stat, for the current image */
    const bool inCloud = !several && embeds && G::modifySourceFiles
                         && CloudRoots::isDataless(fPath);
    int targets = 0;
    if (!fPath.isEmpty())
        targets = several ? selectionSaveTargets() : saveTarget(fPath, inCloud);

    if (targets == 0) {
    }
    else if (targets == InFile) {
        where = several ? "saved in the image files" : "saved in the image file";
        tip = "Edits are written into the image file itself, where Lightroom reads them. "
              "Turn off " + toggle + " to leave image files untouched.";
    }
    else if (targets & InFile) {
        where = "saved in the image file or a sidecar";
        tip = "The selected images are saved in different places. JPEG, TIFF, PNG and DNG "
              "edits are written into the image file. Edits to other formats, and to "
              "files in the cloud that are not on this computer, are saved to an .xmp "
              "sidecar beside the image.";
    }
    else if (targets == SharedSidecar) {
        where = several ? "saved to sidecars" : "saved to sidecar";
        tip = "Edits to raw and HEIC files are saved to an .xmp sidecar beside the image, "
              "which is also where Lightroom reads them.";
    }
    else if (targets == (WinnowSidecar | SharedSidecar)) {
        where = "saved to sidecars";
        tip = "Edits are saved to an .xmp sidecar beside each image. Lightroom reads the "
              "sidecars of raw and HEIC files, but not those of the other formats.";
    }
    else if (several) {
        where = "saved to Winnow sidecars";
        tip = "Edits are saved to an .xmp sidecar beside each image, named like "
              "photo.jpg.xmp. Lightroom does not read these sidecars, so it will not see "
              "the edits.";
        if (!G::modifySourceFiles)
            tip += " To write into JPEG, TIFF, PNG and DNG files, turn on " + toggle + ".";
    }
    else {
        where = "saved to a Winnow sidecar";
        const QString sidecar = QFileInfo(fPath).fileName() + ".xmp";
        if (!embeds)
            tip = "Winnow does not write into JPEG XL files, so edits are saved to "
                  + sidecar + ". Lightroom does not read this sidecar, so it will not see "
                  "these edits.";
        else if (inCloud)
            tip = "This image is in the cloud and not on this computer, so edits are "
                  "saved to " + sidecar + ". Lightroom does not read this sidecar, so it "
                  "will not see these edits. Open the image to download it, and later "
                  "edits are written into the file.";
        else
            tip = "Image files are never modified, so edits are saved to " + sidecar +
                  ". Lightroom does not read sidecars for JPEG, TIFF, PNG or DNG files, "
                  "so it will not see these edits. To write them into the file, turn on "
                  + toggle + ".";
    }

    /* Not an edit: keep dataChanged and MW::infoViewChanged out of it. */
    const bool wasIgnoring = ignoreDataChange;
    ignoreDataChange = true;
    ok->setData(tags, where.isEmpty() ? QString("Tags: *editable")
                                      : "Tags: *editable, " + where);
    ok->setData(tags, tip, Qt::ToolTipRole);
    ignoreDataChange = wasIgnoring;
    viewport()->update();       // dataChanged repaints nothing: see updateInfo
}

void InfoView::updateTooltips()
{
    // set tooltips
    for (int row = 0; row < ok->rowCount(); row++) {
        QModelIndex parentIdx = ok->index(row, 0);
        ok->setData(parentIdx, "Click category to expand/collapse", Qt::ToolTipRole);
        for (int childRow = 0; childRow < ok->rowCount(parentIdx); childRow++) {
            QModelIndex idx = ok->index(childRow, 1, parentIdx);
            QString value;
            if (dm->sf->rowCount()) {
                value = qvariant_cast<QString>(idx.data());
            }
            /* Clear the role with an invalid QVariant (not an empty string) when
               the value is blank: an empty QString is still a valid ToolTipRole
               value and produces a tooltip, whereas an invalid QVariant means
               "no tooltip". */
            ok->setData(idx, value.isEmpty() ? QVariant() : QVariant(value), Qt::ToolTipRole);
        }
    }
}

QString InfoView::shutterText(const QVariant &value)
{
    /*  GUARD THE DOUBLE, NOT THE QVARIANT.

        updateInfo tested `value == 0`, which compares a QVariant against QVariant(int 0) -- and
        an INVALID QVariant is not equal to 0. A row whose metadata has not landed yet
        (the info panel updates on every selection, including during a load or a re-sort)
        therefore fell into the else branch with toDouble() == 0.0, and 1 / 0.0 is +inf.
        Qt 6.9 made qRound's conversion checked, so that is now an abort --
        qCheckedFPConversionToInteger -> qRound -> InfoView::updateInfo, caught by the
        --selftest stress pass. In a release build it was a garbage shutter speed instead.

        An empty QString in that column reaches the same place by the same route. */
    const double shutter = value.toDouble();
    if (shutter <= 0.0) return "";
    QString s;
    if (shutter < 1.0) {
        double recip = 1 / shutter;
        if (recip >= 2) s = "1/" + QString::number(qRound(recip));
        else s = QString::number(shutter, 'g', 2);
    } else {
        s = QString::number(value.toInt());
    }
    return s + " sec";
}

QString InfoView::apertureText(const QVariant &value)
{
    const double f = value.toDouble();
    if (f <= 0.0) return "";
    return "f/" + QString::number(f, 'f', 1);
}

QString InfoView::isoText(const QVariant &value)
{
    QString s = value.toString();
    if (s == "0") s = "";
    return s;
}

void InfoView::updateInfo(const int &row)
{
    if (G::isLogger) G::log("InfoView::updateInfo", "row =" + QString::number(row));
//    qDebug() << "InfoView::" << row;
    srcFunction = "updateInfo";

    // flag updates so itemChanged will be ignored in MW::metadataChanged
    ignoreDataChange = true;

    QString fPath = dm->sf->index(row, G::PathColumn).data(G::SourcePathRole).toString();
    QFileInfo imageInfo = QFileInfo(fPath);

    /*  An image on an unplugged drive: the row's metadata came from the catalog, and
        reading the file can only fail (and log a parse error per field). */
    const bool fileThere = imageInfo.exists();

    // make sure there is metadata for this image
    if (fileThere
        && dm->sf->index(row, G::MetadataStatusColumn).data().toInt() != G::MetaLoaded) {
        metadata->loadImageMetadata(imageInfo, row, dm->instance, true, true, false, true, "InfoView::");
        // int row = dm->rowFromKey(fPath);
        if (row == -1) return;
        // metadata->m.row = row;
        // metadata->m.instance = dm->instance;

        if (!dm->addMetadataForItem(metadata->m, "InfoView::updateInfo")) return;

//        if (G::useImageCache) {
//            emit addToImageCache(metadata->m);
//            //emit setCurrentPosition(fPath, "InfoView::updateInfo");
//        }
    }

    QString s;

    // update items

    ok->setData(ok->index(FolderRow, 1, fileInfoIdx), imageInfo.dir().dirName());
    ok->setData(ok->index(FileNameRow, 1, fileInfoIdx), imageInfo.fileName());
    ok->setData(ok->index(LocationRow, 1, fileInfoIdx), imageInfo.path());
    //  the catalog's size when the file is away: a missing file stats as 0 bytes
    const qint64 bytes = fileThere ? imageInfo.size()
                         : dm->sf->index(row, G::ByteSizeColumn).data().toLongLong();
    ok->setData(ok->index(SizeRow, 1, fileInfoIdx),
                QString::number(bytes / 1024000.0, 'f', 2) + " MB");
    {
        const QDateTime created = dm->sf->index(row, G::CreatedColumn).data().toDateTime();
        const QDateTime original = dm->sf->index(row, G::_CreatedColumn).data().toDateTime();
        ok->setData(ok->index(CreatedRow, 1, fileInfoIdx), CreatedDate::toText(created));
        /*  Edited when it differs from the date the image records (Metadata/
            createddate.h). No original known (a row indexed before it was kept) reads
            as unedited. */
        /*  A blank Created (an image with no date, from the index) is not an edit, even
            though its original falls back to the file's birth time. */
        const bool edited = created.isValid() && original.isValid()
                            && CreatedDate::differs(created, original);
        ok->setData(ok->index(CreatedRow, 0, fileInfoIdx), edited,
                    InfoDelegate::EditedRole);
    }
    s = dm->sf->index(row, G::ModifiedColumn).data().toString();
    ok->setData(ok->index(ModifiedRow, 1, fileInfoIdx), s);

    s = dm->sf->index(row, G::DimensionsColumn).data().toString();
    ok->setData(ok->index(DimensionsRow, 1, fileInfoIdx), s);
    /* The embedded preview's dimensions are decode geometry, not persisted: a row
       hydrated from the local index has neither column until a decode reads the
       header (ImageDecoder::ensureDecodeGeometry), and the row read a bare "x".
       Read the header now and publish both, so the next visit skips the read. A
       file with no embedded preview reports 0x0, shown blank. */
    QVariant previewW = dm->sf->index(row, G::WidthOrigPreviewColumn).data();
    QVariant previewH = dm->sf->index(row, G::HeightOrigPreviewColumn).data();
    if ((!previewW.isValid() || !previewH.isValid()) &&
        metadata->loadImageMetadata(imageInfo, row, dm->instance, true, true, false, false,
                                    "InfoView::updateInfo previewDim", true)) {
        previewW = metadata->m.widthOrigPreview;
        previewH = metadata->m.heightOrigPreview;
        dm->setValSf(row, G::WidthOrigPreviewColumn, previewW, dm->instance, "InfoView");
        dm->setValSf(row, G::HeightOrigPreviewColumn, previewH, dm->instance, "InfoView");
    }
    if (previewW.toInt() > 0 && previewH.toInt() > 0)
        s = previewW.toString() + "x" + previewH.toString();
    else
        s = "";
    ok->setData(ok->index(PreviewDimensionsRow, 1, fileInfoIdx), s);
    /* After the develop geometry (crop/straighten/perspective). An undeveloped image
       is uncropped, so it reports the file's dimensions. */
    if (dm->sf->index(row, G::DevelopColumn).data().toBool())
        s = dm->sf->index(row, G::CroppedDimensionsColumn).data().toString();
    else
        s = dm->sf->index(row, G::DimensionsColumn).data().toString();
    ok->setData(ok->index(CroppedDimensionsRow, 1, fileInfoIdx), s);
    s = dm->sf->index(row, G::MegaPixelsColumn).data().toString();
    ok->setData(ok->index(MegaPixelsRow, 1, fileInfoIdx), s);
    s = dm->sf->index(row, G::CameraModelColumn).data().toString();
    ok->setData(ok->index(ModelRow, 1, imageInfoIdx), s);
    s = dm->sf->index(row, G::LensColumn).data().toString();
    ok->setData(ok->index(LensRow, 1, imageInfoIdx), s);

    s = shutterText(dm->sf->index(row, G::ShutterspeedColumn).data());
    ok->setData(ok->index(ShutterSpeedRow, 1, imageInfoIdx), s);

    s = apertureText(dm->sf->index(row, G::ApertureColumn).data());
    ok->setData(ok->index(ApertureRow, 1, imageInfoIdx), s);

    s = isoText(dm->sf->index(row, G::ISOColumn).data());
    ok->setData(ok->index(ISORow, 1, imageInfoIdx), s);
    s = dm->sf->index(row, G::ExposureCompensationColumn).data().toString();
    if (!s.isEmpty() && !s.endsWith("EV")) s += " EV";
    ok->setData(ok->index(ExposureCompensationRow, 1, imageInfoIdx), s);
    s = dm->sf->index(row, G::FocalLengthColumn).data().toString() + "mm";
    if (s == "0mm") s = "";
    ok->setData(ok->index(FocalLengthRow, 1, imageInfoIdx), s);

    s = dm->sf->index(row, G::TitleColumn).data().toString();
    ok->setData(ok->index(TitleRow, 1, tagInfoIdx), s);
    s = dm->sf->index(row, G::CreatorColumn).data().toString();
    ok->setData(ok->index(CreatorRow, 1, tagInfoIdx), s);
    s = dm->sf->index(row, G::CopyrightColumn).data().toString();
    ok->setData(ok->index(CopyrightRow, 1, tagInfoIdx), s);
    s = dm->sf->index(row, G::EmailColumn).data().toString();
    ok->setData(ok->index(EmailRow, 1, tagInfoIdx), s);
    s = dm->sf->index(row, G::UrlColumn).data().toString();
    ok->setData(ok->index(UrlRow, 1, tagInfoIdx), s);
    s = dm->sf->index(row, G::GPSCoordColumn).data().toString();
    ok->setData(ok->index(GPSCoordRow, 1, tagInfoIdx), s);
    /* Nested keywords win: a flat dc:subject entry is shown only when no hierarchical path
       names it (keywordEffectivePaths), the same rule Filters and the catalog use. */
    s = Utilities::stringListToString(keywordEffectivePaths(
            dm->sf->index(row, G::KeywordsColumn).data().toStringList(),
            dm->sf->index(row, G::KeywordPathsColumn).data().toStringList()));
    ok->setData(ok->index(KeywordRow, 1, tagInfoIdx), s);

    this->fPath = fPath;        // not used, convenience value for future use

    // set tooltips
    updateTooltips();
    updateSaveNote();

    if (G::isThreadTrackingOn) qDebug()
        << "ThumbView::updateExifInfo - loaded metadata display info for"
        << row;

    setColumn0Width();
    showOrHide();
    /*  REPAINT. InfoView::dataChanged overrides the view's slot without calling
        QTreeView::dataChanged, so a change to ok repaints nothing by itself. After an
        edit only the edited cell redrew (its editor closing), and Created*'s red '*' --
        a role on the NAME cell -- stayed white until something else repainted. */
    viewport()->update();

    srcFunction = "";
    ignoreDataChange = false;
}

void InfoView::mousePressEvent(QMouseEvent *event)
{
    if (event->button() == Qt::RightButton) {
        selectedEntry = indexAt(event->pos());
    }

    if (event->button() == Qt::LeftButton) {
        QModelIndex idx = indexAt(event->pos());
        // qDebug() << "InfoView::mousePressEvent" << idx.parent() << idx.parent().isValid();

        // check if click on category row. If so, expand or collapse branch
        if (!idx.parent().isValid()) isExpanded(idx) ? collapse(idx) : expand(idx);

        else if (idx.column() == 1) { // column you want to use for one click
            QString name = ok->index(idx.row(), 0, idx.parent()).data().toString();
            QString selectedCount = ok->index(SelectedRow, 1, statusInfoIdx).data().toString();
            selectedCount.remove(selectedCount.indexOf(" "), selectedCount.length() - 1);
            QString msg;
            int msec = 3000;
            if (selectedCount.toInt() > 1 && editFields.contains(name)) {
                msg = G::keyHtml("Note: ") +
                      "Any edits to " + name + " will be applied to all " +
                      selectedCount + " selected images.";
            }
            /*  A blank capture date: the editor shows the full format as a template
                (InfoDelegate::createEditor), so say that only the year is needed. */
            if (name == "Created*" && idx.data().toString().isEmpty()) {
                if (!msg.isEmpty()) msg += "<br><br>";
                msg += "Type the capture date over the template. Only the " +
                       G::keyHtml("year") + " is needed: the rest is filled in with the "
                       "start of the period, so 1997 becomes 1997-01-01 00:00:00 and "
                       "1997-10 becomes 1997-10-01 00:00:00.";
                msec = 6000;
            }
            if (!msg.isEmpty()) G::popup->showPopup(msg, msec);

            // alternating colors
            int row = idx.row();
            int a = G::backgroundShade + 5;
            int b = G::backgroundShade;
            QColor altBackground(b,b,b);
            if (row % 2 != 0) altBackground = QColor(a,a,a);
            // match alternating row background when editing
            setStyleSheet(
                "QLineEdit {"
                    "border: none;"
                    "margin-left: 5px;"
                    "margin-right: 0px;"
                    "margin-bottom: -5px;"
                    "padding-top: -6px;"
                    "padding-left: 8px;"
                "}"
                "QLineEdit:focus {"
                    "background-color:" + altBackground.name() + ";"
                "}"
                ";"
            );
            edit(idx);
        }
    }
    QTreeView::mousePressEvent(event);
}

void InfoView::howThisWorks()
{
    if (G::isLogger) G::log("InfoView::howThisWorks");
    QRect r = QRect(mapToGlobal(QPoint(0, 0)), size());
    new HtmlWindow("Winnow - How the metadata panel works",
                   ":/Docs/metadatahelp.html",
                   QSize(700, 600), r, window());
}
