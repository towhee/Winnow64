#include "Views/iconview.h"
#include "Views/thumbsizesteps.h"
#include <cmath>
#include "Utilities/fileops.h"
#include "Utilities/versionkey.h"
#include "Utilities/dragintent.h"
#include "Main/mainwindow.h"
#ifdef Q_OS_MAC
#include "Utilities/mac.h"
#endif

/*  IconView Overview

IconView shows the list of images within a folder and it's children (optional) as
thumbnails/icons. When a list item is selected the image is shown in imageView.

There are two versions of IconView: gridView and thumbView.

    1. The thumbView is inside a QDockWidget which allows it to dock and be moved
       and resized.
    2. The gridView is in the CentralWidget and cannot be moved.

IconView does the following:

    Shows the file list of eligible images, including attributes for selected, picked,
    rating, color class and locked.

    The IconViewDelegate class formats the look of the thumbnails.

    Sorts the list based on date acquired, filename and forward/reverse

    The mouse click location within the thumb is used in ImageView to pan a zoomed image.

DataModel QStandardItemModel roles used:

    1   DecorationRole - holds the thumbnail as an icon
    3   ToolTipRole - the file path
    8   BackgroundRole - the color of the background
   13   SizeHintRole - the QSize of the icon

   User defined roles include:

        KeyRole - the row key (file path, or a version key)
        FileNameRole - the file name xxxxxx.ext

   Datamodel columns:

        G::PickColumn
        G::RatingColumn
        G::LabelColumn

Rows

    Note that a "row" in this class refers to the row in the datamodel, which has one
    thumb per row, not the view in the dock, where there can be many thumbs per row.

Icons

    An icon is a QPixmap reduction of an eligible image in the folder.  The icons are
    stored as QIcons in the datamodel in the first column using the DecorationRole.

    ie  dm->sf->index(row, 0).data(Qt::DecorationRole)
    and dm->sf->index(row, 0).data(Qt::DecorationRole).isNull

Cells

    In IconView, each thumbnail/icon is located inside a cell, which is managed by
    IconViewDelegate (see iconviewdelegate.cpp documentation at top of file).

    Cell container heirarchy

        • cellRect
        • frameRect
        • thumbRect (iconWidth, iconHeight)

Viewport

    The viewport is the entire area available for the IconView and is returned by
    the viewport() function.  Visible cells are the cells currently visible in the
    viewport.

Page

    A page is the logical number of cells the user would expect to jump to view the next
    or previous cells in the viewport. This is calculated as the number of completely
    visible cells. Since the cells are justified (see below), the last cell in a row of
    cells is always completely visible. The last row of cells in the viewport is often
    only partially visible and is not included in the page.

ThumbView behavior in container QDockWidget (thumbDock in MW), changes:

        ● thumb/icon size
        ● thumb padding
        ● thumb spacing
        ● thumb label
        ● if dock is top or bottom
            ● thumb wrapping
            ● vertical title bar visible

    Triggers:

        ● MW thumbDock Signal dockLocationChanged
        ● MW thumbDock Signal topLevelChanged
        ● MW::eventFilter() resize event

    The thumbDock dimensions are controlled by the size of its contents - the thumbView.
    When docked in bottom or top and thumb wrapping is false the maximum height is
    defined by thumbView->setMaximumHeight().

    Icon and ThumbDock size variables

        When icons are loaded they are resized with the long side = G::maxIconSize.
        When icons are displayed in IconView they can be resized by the user.  The
        resized icon best fit dimensions are iconWidth and iconHeight.

        Cells & Icons:
        G::maxIconSize      - set to 256 px
        G::minIconSize      - set to  40 px
        G::iconWMax         - widest icon px
        G::iconHMax         - highest icon px
        bestAspectRatio     - G::iconHMax / G::iconWMax
        iconWidth           - resized best fit icon width  (IconViewDelegate::thumbRect)
        iconHeight          - resized best fit icon height (IconViewDelegate::thumbRect)
        preferredHeight     - height set by user by resizing icons or dragging the
                              ThumbDock splitter when docked top or bottom.

        ThumbDock:
        G::scrollBarThickness    - set to 14 px
        height()                 - height of the IconView viewport
        preferredThumbDockHeight - height set by user by resizing icons or dragging the
                                   ThumbDock splitter when docked top or bottom.

    ThumbDock resize to fit thumbs:

        This only occurs when the thumbDock is located in the top or bottom dock locations and
        wrap thumbs is not checked in prefDlg.

        When a relocation to the top or bottom occurs the height of the thumbDock is
        adjusted to fit the current size of the thumbs plus the scrollbar height. This
        behavior is managed in MW::setThumbDockFeatures.

        When thumbs are resized the height of the thumbDock is adjusted to accomodate
        the new thumb height.

    Thumb resize to fit in dock:

        This also only occurs when the thumbDock is located in the top or bottom dock
        locations and wrap thumbs is not checked in prefDlg. If the thumbDock horizontal
        splitter is dragged to make the thumbDock taller or shorter, within the minimum
        and maximum thumbView heights, the thumb sizes are adjusted to fit.

        This is triggered by MW::eventFilter() and effectuated in thumbsFit().

Loading icons

    The best aspect fit has been eliminated:

    Icons are loaded each time a new folder is selected. Thumb->loadThumb reads the
    thumbnail pixmap into the DataModel as an icon. Thumbnails or icons are a maximum of
    256px and can have various aspect ratios.  The IconViewDelegate is where the icons
    are drawn in IconViewDelegate::paint.

Making icons bigger or smaller

    Icon size can resized in 10% increments with IconView::thumbsEnlarge and IconView::thumbsShrink.
    iconWidth and iconHeight are incremented and IconViewDelegate::setThumbDimensions is called.
    The thumbDock is a container that resizes to fit its contents: the icons.

    If the thumbDock is made taller by dragging the splitter, MW::eventFilter calls
    IconView::thumbsFitTopOrBottom. The thumb size is adjusted to fit the new thumbDock
    height and scrolled to keep the midVisibleThumb in the middle. Other objects visible
    (docks and central widget) are resized.

Justification

    When grid cells are enlarged or shrunk, or when the viewport is resized, keep the
    right hand side margin minimized. This is only when isWrapping() == true.

    The cells can be direcly adjusted using the "[" and "]" keys, and is handled by the
    justify() function.

    When the viewport is resized, the cell size is adjusted by the rejustify() fnction.

Scrolling

    When scrolling occurs the visible icons (cells) change.  The caching processes: ImageCache
    and MetaRead use this to manage their respective caches.

    MW::createThumbView and MW::createGridView connect scrollbar changes to MW::thumbHasScrolled
    and MW::gridHasScrolled respectively.

    IconView::updateVisible determines the firstVisibleCell, midVisibleCell, lastVisibleCell and
    visibleCellCount in the viewport.  Called by:
        • IconView::setThumbSize
        • IconView::justify
        • IconView::rejustify
        • IconView::resizeEvent
        • MW::updateIconRange

    MW::updateIconRange finds the greatest range of visible images in thumbView, gridView and
    tableView; held in MW::firstVisible, MW::midVisible, MW::lastVisible.
*/

// callback to friend class mw as m2
extern MW *m2;
MW *m2;

IconView::IconView(QWidget *parent, DataModel *dm, QString objName)
    : QListView(parent)
{
    this->dm = dm;
    setObjectName(objName);
    //if (isDebug) G::log("IconView::IconView", objectName());

    /* this works because ThumbView is a friend class of MW.  It is used in the
       event filter to access the thumbDock and to access MW::updateIconRange. */
    m2 = qobject_cast<MW*>(parent);
    this->viewport()->setObjectName(objName + "ViewPort");

    setViewMode(QListView::IconMode);
    setTabKeyNavigation(true);              // not working
    setResizeMode(QListView::Adjust);
    // setLayoutMode(QListView::Batched) causes delay that makes scrollTo a headache
    // so do not use!

    // setVerticalScrollMode(QAbstractItemView::ScrollPerItem);

    // Force smooth pixel-by-pixel scrolling instead of item snapping
    setVerticalScrollMode(QAbstractItemView::ScrollPerPixel);
    setHorizontalScrollMode(QAbstractItemView::ScrollPerPixel);
    // Optional but recommended for trackpad smoothness:
    verticalScrollBar()->setSingleStep(1);
    horizontalScrollBar()->setSingleStep(1);

    horizontalScrollBar()->setObjectName("IconViewHorizontalScrollBar");
    verticalScrollBar()->setObjectName("IconViewVerticalScrollBar");
    setWordWrap(true);
    setDragEnabled(true);
    setEditTriggers(QAbstractItemView::NoEditTriggers);
    setSelectionMode(QAbstractItemView::ExtendedSelection);
    setSelectionBehavior(QAbstractItemView::SelectRows);
    setSelectionRectVisible(false);
    setUniformItemSizes(true);
    setMaximumHeight(100000);
    setContentsMargins(0,0,0,0);
    setSpacing(0);
    setLineWidth(0);
    setSizePolicy(QSizePolicy::Preferred, QSizePolicy::Fixed);
    setMouseTracking(true);

    bestAspectRatio = 1;

    setModel(this->dm->sf);

    iconViewDelegate = new IconViewDelegate(this,
                                            m2->isRatingBadgeVisible,
                                            m2->isIconNumberVisible,
                                            dm,
                                            dm->selectionModel
                                            );
    iconViewDelegate->setThumbDimensions(iconWidth, iconHeight, labelFontSize,
                                         showIconLabels, labelChoice,
                                         badgeSize, iconNumberSize);
    iconViewDelegate->objName = objName;
    iconViewDelegate->isGrid = (objName == "Grid");
    setItemDelegate(iconViewDelegate);

    zoomFrame = new QLabel;

    assignedIconWidth = iconWidth;
    prevIdx = model()->index(-1, -1);

    isDebug = false;

    // mouse wheel is spinning
    // wheelTimer.setSingleShot(true);
    // connect(&wheelTimer, &QTimer::timeout, this, &IconView::wheelStopped);

    connect(&kineticScrollTimer, &QTimer::timeout, this, &IconView::applyKineticScroll);
    rejustifyTimer.setSingleShot(true);         // see resizeEvent
    connect(&rejustifyTimer, &QTimer::timeout, this, &IconView::rejustify);
    connect(&clickScrollTimer, &QTimer::timeout, this, &IconView::applyClickScroll);

    // used to provide iconRect info to zoom to point clicked on thumb
    // in imageView
    // connect(iconViewDelegate, SIGNAL(update(QModelIndex, QRect)),
    //         this, SLOT(updateThumbRectRole(QModelIndex, QRect)));

    connect(this, &IconView::setValSf, dm, &DataModel::setValSf);
}

QString IconView::diagnostics()
{
    if (isDebug) G::log("IconView::diagnostics", objectName());
    QString reportString;
    QTextStream rpt;
    rpt.setString(&reportString);
    rpt << Utilities::centeredRptHdr('=', objectName() + " View Diagnostics");
    rpt << "\n";

    rpt << "\n" << "visible = " << G::s(isVisible());
    rpt << "\n" << "iconWidth = " << G::s(iconWidth);
    rpt << "\n" << "iconHeight = " << G::s(iconHeight);
    rpt << "\n" << "cellWidth = " << G::s(cellSize.width());
    rpt << "\n" << "cellHeight = " << G::s(cellSize.height());
    rpt << "\n" << "labelFontSize = " << G::s(labelFontSize);
    rpt << "\n" << "showIconLabels = " << G::s(showIconLabels);
    rpt << "\n" << "showZoomFrame = " << G::s(showZoomFrame);
    rpt << "\n" << "labelChoice = " << G::s(labelChoice);
    rpt << "\n" << "badgeSize = " << G::s(badgeSize);
    rpt << "\n" << "iconNumberSize = " << G::s(iconNumberSize);
    rpt << "\n" << "assignedIconWidth = " << G::s(assignedIconWidth);
    rpt << "\n" << "preferredThumbDockHeight = " << G::s(preferredThumbDockHeight);
    rpt << "\n" << "skipResize = " << G::s(skipResize);
    rpt << "\n" << "bestAspectRatio = " << G::s(bestAspectRatio);
    rpt << "\n" << "firstVisibleRow = " << G::s(firstVisibleCell);
    rpt << "\n" << "midVisibleRow = " << G::s(midVisibleCell);
    rpt << "\n" << "lastVisibleRow = " << G::s(lastVisibleCell);
    rpt << "\n" << "cellsPerViewport = " << G::s(visibleCellCount);
    rpt << "\n" << "cellsPerPage = " << G::s(cellsPerPage);
    rpt << "\n" << "cellsPerRow = " << G::s(cellsPerRow);
    rpt << "\n" << "rowsPerVP = " << G::s(rowsPerVP);
    rpt << "\n" << "rowsPerVP = " << G::s(visibleCellCount);
    rpt << "\n" << "cellsPerViewport = " << G::s(visibleCellCount);
    rpt << "\n" << "cellsPerPage = " << G::s(visibleCellCount);
    rpt << "\n\n" ;
    rpt << iconViewDelegate->diagnostics();
    rpt << "\n\n" ;
    return reportString;
}

void IconView::refreshIcon(QModelIndex idx, QString src)
{
/*
    Repaint ONE cell.

    This used to call forceFullRefresh() and then QAbstractItemView::dataChanged for the
    single index, which is two whole-view operations for one badge: forceFullRefresh
    rejustifies the layout, empties the delegate's icon cache (so every visible thumbnail
    is rendered again) and calls MW::updateIconRange, while the view's dataChanged tells
    the macOS accessibility bridge to rebuild its element array for EVERY ROW in the model
    -- measured at ~27 ms per notification at 43,000 rows.

    It is called once per image entering or leaving the image cache (MW::refreshViewsOnCacheChange,
    for thumbView AND gridView), so one click that refills the cache paid for both, dozens
    of times over: the click stalled the GUI for seconds while the loupe waited behind it
    for its own queued signal. Nothing about a cache badge, a rotation or the loupe
    rectangle changes the layout of the view, and a row nobody can see needs no repaint at
    all -- the delegate reads the model when it is scrolled into view.
*/
    if (!isVisible()) return;
    if (isDebug) G::log("IconView::refreshIcon", objectName());

    if (!idx.isValid()) {
        qDebug() << "WARNING"
                   << "IconView::refreshIcon"
                   << "idx =" << idx
                   << "is invalid";
        QString msg = "Invalid index.";
        G::issue("Warning", msg, "IconView::refreshIcon");
        return;
    }

    /*  This row's entry only: the icon itself may have changed (a rotation), but the
        other 43,000 pixmaps in the cache have not. */
    iconViewDelegate->clearCacheItem(dm->sf->index(idx.row(), 0).data(G::KeyRole).toString());

    if (!isCellVisible(idx.row())) return;

    update(idx);
}

void IconView::refreshIcons(QString src)
{
    if (isDebug) G::log("IconView::refreshThumbs", objectName());

    // Force a full repaint of all rows
    forceFullRefresh(src); // Ensure the delegate drops its cache
    int last = dm->sf->rowCount() - 1;
    QVector<int> roles;
    roles.append(Qt::EditRole);
    dataChanged(dm->sf->index(0, 0), dm->sf->index(last, 0), roles);

    // int last = dm->sf->rowCount() - 1;
    // QVector<int> roles;
    // roles.append(Qt::EditRole);
    // dataChanged(dm->sf->index(0, 0), dm->sf->index(last, 0), roles);
}

void IconView::forceFullRefresh(QString src)
{
    /* Clear the delegate icon cache and update dimensions. Calling rejustify() if
    wrapping is enabled is sufficient as it internally calls setThumbParameters()
    which clears the cache. Call refreshIcons to repaint all the icons. */

    QString srcFun = "IconView::forceFullRefresh";
    if (isDebug) G::log(srcFun, objectName());

    if (isWrapping()) {
        rejustify();
    } else {
        setThumbParameters();
    }
}

void IconView::setThumbParameters()
{
/*
    When thumb parameters (height, width, padding, fontsize, showLabels) are
    changed this function is called from:

        MW::invokeWorkspace
        MW::invokeWorkflowWorkspace
        MW::loupeDisplay
        MW::gridDisplay
        MW::tableDisplay
        MW::CompareDisplay
        prefdlg signal updateThumbParameters
        prefdlg signal updateGridParameters

    There are two instances of ThumbView: thumbView and gridView. They are
    distinguished by their assigned object names: "Thumbnails" and "Grid".

    Both instances update the delegate. If it is the "Thumbnails" IconView instance then
    MW::setThumbDockHeight is called (friend class) so it can be resized to fit the
    possibly altered thumbnail dimensions.
*/
    if (isDebug) G::log("IconView::setThumbParameters", objectName());
    /*
    qDebug() << "IconView::setThumbParameters" << objectName()
             << "iconWidth =" << iconWidth
             << "iconHeight =" << iconHeight
                ;
                //*/

    /* MUST set thumbdock height to fit thumbs BEFORE updating the delegate.  If not, and the
       thumbView cells are taller than the dock then QIconview::visualRect is not calculated
       correctly, and scrolling does not work properly */
    if (objectName() == "Thumbnails") {
        if (!m2->thumbDock->isFloating())
            m2->setThumbDockHeight();
    }
    setSpacing(0);
    if (labelFontSize == 0) labelFontSize = 10;

    // Clear the delegate icon cache because the pixmaps are now the wrong size
    iconViewDelegate->clearAllCache();

    iconViewDelegate->setThumbDimensions(iconWidth, iconHeight, labelFontSize,
                                         showIconLabels, labelChoice,
                                         badgeSize, iconNumberSize);

    /* Every size change (justify, rejustify, setThumbSize, a dock drag, a workspace
       restore, a resize) passes through here, so this is the one place that tells the
       status bar's thumbnail size control to re-sync. */
    emit thumbSizeChanged();
}

void IconView::setThumbParameters(int _thumbWidth, int _thumbHeight,
                                  int _labelFontSize, bool _showThumbLabels,
                                  int _badgeSize, int _iconNumberSize)
{
    if (isDebug) G::log("IconView::setThumbParameters", objectName());

    iconWidth = _thumbWidth;
    iconHeight = _thumbHeight;
    labelFontSize = _labelFontSize;
    showIconLabels = _showThumbLabels;
    badgeSize = _badgeSize;
    iconNumberSize = _iconNumberSize;
    setThumbParameters();
}

QSize IconView::getCellSize()
{
    if (isDebug) G::log("IconView::getCellSize");
    return iconViewDelegate->getCellSize();
}

int IconView::updateMidVisibleCell(QString src)
{
    if (G::isLogger || G::isFlowLogger)
        G::log("IconView::updateMidVisibleCell", objectName() + " src = " + src);

    QPoint ctr = QPoint(viewport()->rect().x() + viewport()->rect().width() / 2,
                        viewport()->rect().y() + viewport()->rect().height() / 2);

    /* Only a visible view may update the shared scroll anchor. When hidden, the viewport
       is collapsed and indexAt(center) returns a meaningless row that would clobber the
       anchor (e.g. a hidden view scrolled by a sync from the active view). */
    if (isVisible()) dm->scrollToIcon = indexAt(QPoint(ctr)).row();
    QString msg = objectName() + " src = " + src
                  + " scrollToIcon = " + QVariant(dm->scrollToIcon).toString();
    // G::log("IconView::updateMidVisibleCell", msg);
    return 0;
}

void IconView::updateVisible(QString src)
{
/*
    The datamodel sort/filter rows visible (cells) are updated:
        firstVisibleCell
        midVisibleCell
        lastVisibleCell
        visibleCellCount

*/

    if (G::isInitializing || G::stop) return;
    if (G::isLogger || G::isFlowLogger)
        G::log("IconView::updateVisible", objectName() + " src = " + src);
    if (isDebug)
        qDebug() << "IconView::updateVisible"
                 << objectName()
                 << "IconView::updateVisible src =" << src ;

    // viewport paramters change when resize viewport or cells
    cellSize = getCellSize();
    QSize vp = viewport()->size();
    cellsPerRow = vp.width() / cellSize.width();
    cellsPerPageRow = (int)cellsPerRow;
    rowsPerVP = vp.height() / cellSize.height();
    rowsPerPage = (int)rowsPerVP;
    cellsPerVP = (int)(cellsPerRow * rowsPerVP);
    cellsPerPage = cellsPerPageRow * rowsPerPage;

    // visible cells change when resize viewport or cells or when scroll
    QPoint tl = QPoint(viewport()->rect().x() + 1, viewport()->rect().y() + 1);
    QPoint br = QPoint(viewport()->rect().width() - 30, viewport()->rect().height() - 1);
    QModelIndex tlIdx = indexAt(QPoint(tl));
    QModelIndex brIdx = indexAt(QPoint(br));
    firstVisibleCell = tlIdx.row();
    lastVisibleCell = brIdx.row();
    /*  NO CELL UNDER THE BOTTOM-RIGHT PROBE DOES NOT MEAN "THE LIST ENDS HERE". It
        also happens mid-list whenever the probe lands in the spacing between cells (a
        rejustify changes cell size and it often does), and taking rowCount-1 then made
        the visible range the rest of the model: "visible = 361 - 148566" in a 148k-row
        catalog, which grew the brute-force icon chunk (grow-only) to the whole library
        and set MetaRead loading 84k+ thumbnails. A page's worth past the first cell is
        right in both cases -- at the end of the list it clamps to the last row. */
    if (lastVisibleCell == -1) {
        const int rows = dm->sf->rowCount();
        // + 2 for the partial rows at top and bottom
        const int perPage = qMax(1, cellsPerPageRow) * (rowsPerPage + 2);
        lastVisibleCell = firstVisibleCell < 0
            ? rows - 1
            : qMin(rows - 1, firstVisibleCell + perPage - 1);
    }
    visibleCellCount = lastVisibleCell - firstVisibleCell + 1;
    midVisibleCell = firstVisibleCell + (visibleCellCount / 2);
    // midVisibleCell = firstVisibleCell + ((lastVisibleCell - firstVisibleCell) / 2);
    isFirstCellPartial = !viewport()->rect().contains(visualRect(tlIdx));
    isLastCellPartial = !viewport()->rect().contains(visualRect(brIdx));
    if (isDebug)
    {
    qDebug() << "IconView::updateVisible"
             << objectName()
             << "src =" << src
             << "cellsPerRow" << cellsPerRow
             << "cellsPerPageRow" << cellsPerPageRow
             << "rowsPerVP" << rowsPerVP
             << "rowsPerPage" << rowsPerPage
             << "cellsPerVP" << cellsPerVP
             << "cellsPerPage" << cellsPerPage
             << "visibleCellCount =" << visibleCellCount
             << "firstVisibleCell =" << firstVisibleCell
             << "lastVisibleCell =" << lastVisibleCell
             << "midVisibleCell =" << midVisibleCell
             << "isFirstCellPartial =" << isFirstCellPartial
             << "isLastCellPartial =" << isLastCellPartial
        ;
    }
    QString msg = objectName() + " src = " + src
                  + " firstVisibleCell = " + QVariant(firstVisibleCell).toString()
                  + " visibleCellCount = " + QVariant(visibleCellCount).toString()
                  + " midVisibleCell = " + QVariant(midVisibleCell).toString()
        ;
    // G::log("IconView::updateVisible", msg);
    return;
}

bool IconView::isCellVisible(int row)
{
    if (isDebug) G::log("IconView::isRowVisible", objectName());
    return visualRect(dm->sf->index(row, 0)).intersects(viewport()->rect());
    /* alternatives
    return row >= firstVisibleCell && row <= lastVisibleCell;
    return row >= iconViewDelegate->firstVisible && row <= iconViewDelegate->lastVisible;
    //*/
}

IconView::TopAnchor IconView::topAnchor(const QString &preferKey)
{
    TopAnchor a;
    if (!isVisible()) return a;
    a.exact = !preferKey.isEmpty();
    if (a.exact) {
        const int sfRow = dm->proxyRowFromKey(preferKey);
        if (sfRow >= 0) {
            const QRect r = visualRect(model()->index(sfRow, 0));
            if (r.isValid() && r.intersects(viewport()->rect())) {
                a.key = preferKey;
                a.pos = r.topLeft();
                return a;
            }
        }
    }
    // the probe updateVisible uses for firstVisibleCell
    const QModelIndex idx = indexAt(QPoint(viewport()->rect().x() + 1,
                                           viewport()->rect().y() + 1));
    if (idx.isValid()) {
        a.key = idx.data(G::KeyRole).toString();
        a.pos = visualRect(idx).topLeft();
    }
    return a;
}

bool IconView::holdTopAnchor(const TopAnchor &anchor)
{
/*
    After a filter change, keep the user looking at what they were looking at. Tagging a
    selection refilters, and centring on the current image then threw the view to the
    end of the selection. If the anchor image is still at the top-left nothing moves; if
    rows above it came or went, it is scrolled back to the top. indexAt runs the layout
    the invalidate posted, so the probe reads the settled view.
*/
    if (anchor.key.isEmpty() || !isVisible()) return false;
    const int dmRow = dm->fPathRowValue(anchor.key);
    if (dmRow < 0 || dmRow >= dm->rowCount()) return false;
    const QModelIndex sfIdx = dm->sf->mapFromSource(dm->index(dmRow, 0));
    if (!sfIdx.isValid()) return false;                     // filtered out
    if (anchor.exact) {
        /*  Back to the pixel: scroll by however far the anchor cell moved. */
        const QPoint moved = visualRect(sfIdx).topLeft() - anchor.pos;
        if (!moved.isNull()) {
            G::ScrollSignalGuard scrollGuard;               // our scroll, not the user's
            if (moved.y())
                verticalScrollBar()->setValue(verticalScrollBar()->value() + moved.y());
            if (moved.x())
                horizontalScrollBar()->setValue(horizontalScrollBar()->value()
                                                + moved.x());
        }
        return true;
    }
    const QModelIndex now = indexAt(QPoint(viewport()->rect().x() + 1,
                                           viewport()->rect().y() + 1));
    if (now.row() != sfIdx.row()) {
        G::ScrollSignalGuard scrollGuard;                   // our scroll, not the user's
        scrollTo(sfIdx, QAbstractItemView::PositionAtTop);
    }
    return true;
}

QModelIndex IconView::upIndex(int fromCell)
{
    // fromCell is datamodel sortfilter row
    // Page is number of completely visible cells in viewport
    if (isDebug) G::log("IconView::upIndex", objectName());
    int toCell = fromCell - viewport()->width() / getCellSize().width();
    if (toCell < 0) toCell = fromCell;
    scrollToRow(toCell, "IconView::upIndex");
    return dm->sf->index(toCell, 0);
    //return moveCursor(QAbstractItemView::MoveUp, Qt::NoModifier);
}

QModelIndex IconView::downIndex(int fromCell)
{
    // fromCell is datamodel sortfilter row
    // Page is number of completely visible cells in viewport
    if (isDebug) G::log("IconView::downIndex", objectName());
    int max = dm->sf->rowCount() - 1;
    int toCell = fromCell + viewport()->width() / getCellSize().width();
    if (toCell > max) toCell = fromCell;
    scrollToRow(toCell, "IconView::downIndex");
    return dm->sf->index(toCell, 0);
    //return moveCursor(QAbstractItemView::MoveDown, Qt::NoModifier);
}

QModelIndex IconView::pageDownIndex(int fromRow)
{
    // fromRow is datamodel row
    // Page is number of completely visible cells in viewport
    if (isDebug) G::log("IconView::pageDownIndex", objectName());
    int max = dm->sf->rowCount() - 1;
    int pageUpCell = fromRow + cellsPerPage;
    if (pageUpCell > max) pageUpCell = fromRow;
    scrollToRow(pageUpCell, "IconView::pageDownIndex");
    qDebug() << "IconView::pageDownIndex  scrollToRow"
             << "fromRow =" << fromRow
             << "cellsPerPage =" << cellsPerPage
             << "pageUpCell =" << pageUpCell
        ;
    return dm->sf->index(pageUpCell, 0);
    //return moveCursor(QAbstractItemView::MovePageUp, Qt::NoModifier);
}

QModelIndex IconView::pageUpIndex(int fromRow)
{
    if (isDebug) G::log("IconView::pageDownIndex", objectName());
    // fromRow is datamodel row
    // Page is number of completely visible cells in viewport
    if (isDebug) G::log("IconView::pageUpIndex", objectName());
    int pageDownCell = fromRow - cellsPerPage;
    if (pageDownCell < 0) pageDownCell = fromRow;
    scrollToRow(pageDownCell, "IconView::pageUpIndex");
    return dm->sf->index(pageDownCell, 0);
    //return moveCursor(QAbstractItemView::MovePageDown, Qt::NoModifier);
}

void IconView::sortThumbs(int sortColumn, bool isReverse)
{
    if (isDebug || G::isFlowLogger)
        qDebug() << "IconView::sortThumbs" << objectName();
    /* Out-of-range sortColumn is clamped centrally in SortFilter::sort (covers every sort
       path, including QTableView's built-in sorting). */
    /*  THE SHARED SCROLL ANCHOR IS A PROXY ROW, AND A SORT MOVES EVERY IMAGE.

        dm->scrollToIcon is what a view that has just been shown scrolls to
        (MW::loupeDisplay, gridDisplay, tableDisplay). Left alone it names whatever
        image now sits at the old position. Seen 2026-12-02 at a Library launch: the
        restored image was selected at row 13,143 in load (path) order, then
        the sort at the end of the load moved it to row 6,898. The grid had been behind
        the load cover, so no scroll handler updated the anchor, and E scrolled the
        filmstrip to row 13,143 -- 6,000 rows outside the loaded icon chunk, all cells blank until
        a scroll. A persistent index follows the image through the sort. */
    const QPersistentModelIndex anchor =
        dm->scrollToIcon >= 0 ? QPersistentModelIndex(dm->sf->index(dm->scrollToIcon, 0))
                              : QPersistentModelIndex();
    if (isReverse) dm->sf->sort(sortColumn, Qt::DescendingOrder);
    else dm->sf->sort(sortColumn, Qt::AscendingOrder);
    if (anchor.isValid()) dm->scrollToIcon = anchor.row();
    scrollTo(currentIndex(), ScrollHint::PositionAtCenter);
}

void IconView::setThumbSize()
{
/*

*/
    QString src = "IconView::setThumbSize";
    if (isDebug || G::isLogger)
        G::log(src, objectName());
    if (isDebug)
        qDebug() << src << objectName();

    /* Keep assignedIconWidth (the reference width persisted by snapshotWorkspace /
       writeSettings) in sync with the actual iconWidth. For the non-wrapping thumbView
       the size is driven by the dock height (thumbsFitTopOrBottom) and the [ ] keys
       (thumbsShrink/thumbsEnlarge), which all funnel through here. Without this the
       reference stays stale and a workspace/fullscreen restore reapplies the old width,
       leaving icons with the correct height but a too-narrow width. The wrapping case
       (gridView, floating/side thumbView) maintains assignedIconWidth via justify(). */
    assignedIconWidth = iconWidth;

    // The cell to keep centered: the slider drag's anchor, else the one at the center now
    int centerRow;
    if (sizeDragAnchorRow >= 0 && sizeDragAnchorRow < dm->sf->rowCount()) {
        centerRow = sizeDragAnchorRow;
    }
    else {
        QPoint centerPoint(viewport()->width() / 2, viewport()->height() / 2);
        QModelIndex centerIdx = indexAt(centerPoint);
        centerRow = centerIdx.isValid() ? centerIdx.row() : dm->currentSfRow;
    }

    G::ScrollSignalGuard scrollGuard;   // the resize scrolls; that is not the user
    setThumbParameters();

    // Re-synchronize the visible range for metadata/caching
    m2->updateIconRange(src);

    // Recenters the anchor cell
    if (centerRow >= 0) {
        scrollToRow(centerRow, src);
    }

    /* debug
    qDebug() << "IconView::setThumbSize"
             << "currentRow =" << currentRow
             << "firstVisibleCell =" << firstVisibleCell
             << "lastVisibleCell =" << lastVisibleCell
             << "midVisibleCell =" << midVisibleCell
             << "scrollToIndex.row() =" << scrollToIndex.row()
                ;
                //*/
}

void IconView::thumbsEnlarge()
{
/*
   This function enlarges the size of the thumbnails in the thumbView, with the objectName
   "Thumbnails", when it does not wrap (docked top or bottom, or floating). The next
   larger step on the filmstrip ladder (Views/thumbsizesteps.h) -- the same step the
   status bar slider moves to -- so ] then [ returns to the same size.
*/
    if (isDebug || G::isLogger) G::log("IconView::thumbsEnlarge", objectName());

    int k = ThumbSizeSteps::ladderUp(qMax(iconWidth, iconHeight), ICON_MIN, G::maxIconSize);
    if (k < 0) return;
    applyFilmstripSize(ThumbSizeSteps::ladderSize(k, ICON_MIN, G::maxIconSize),
                       "IconView::thumbsEnlarge");
}

void IconView::thumbsShrink()
{
/*
   This function reduces the size of the thumbnails in the non-wrapping thumbView: the
   next smaller step on the filmstrip ladder. See thumbsEnlarge.
*/
    if (isDebug || G::isLogger) G::log("IconView::thumbsShrink", objectName());

    int k = ThumbSizeSteps::ladderDown(qMax(iconWidth, iconHeight), ICON_MIN, G::maxIconSize);
    if (k < 0) return;
    applyFilmstripSize(ThumbSizeSteps::ladderSize(k, ICON_MIN, G::maxIconSize),
                       "IconView::thumbsShrink");
}

void IconView::applyFilmstripSize(int longSide, QString src)
{
/*
    Sets the non-wrapping thumbView's thumb so its long side is longSide, keeping the
    current shape (width : height). setThumbSize then resizes the thumbDock to fit and
    keeps the center cell centered.
*/
    if (isDebug || G::isLogger) G::log("IconView::applyFilmstripSize", objectName() + " " + src);
    longSide = qBound(ICON_MIN, longSide, G::maxIconSize);
    const int w = qMax(1, iconWidth);
    const int h = qMax(1, iconHeight);
    if (w >= h) {
        iconWidth = longSide;
        iconHeight = qMax(1, static_cast<int>(std::lround(double(longSide) * h / w)));
    }
    else {
        iconHeight = longSide;
        iconWidth = qMax(1, static_cast<int>(std::lround(double(longSide) * w / h)));
    }
    setThumbSize();
}

int IconView::justifyRowWidth()
{
    // The row width justify() fills: QListView assumes a scrollbar plus an 8 px margin.
    return width() - G::scrollBarThickness - 8;
}

int IconView::sizeStepCount()
{
    if (isWrapping()) {
        return ThumbSizeSteps::wrapStepCount(justifyRowWidth(),
                                             iconViewDelegate->getCellWidthFromThumbWidth(0),
                                             ICON_MIN, G::maxIconSize);
    }
    return ThumbSizeSteps::ladderCount(ICON_MIN, G::maxIconSize);
}

int IconView::sizeStep()
{
    if (isWrapping()) {
        const int wRow = justifyRowWidth();
        const int tpr = ThumbSizeSteps::currentTpr(wRow, getCellSize().width());
        return ThumbSizeSteps::wrapStepFromTpr(tpr, wRow,
                                               iconViewDelegate->getCellWidthFromThumbWidth(0),
                                               ICON_MIN, G::maxIconSize);
    }
    return ThumbSizeSteps::ladderNearest(qMax(iconWidth, iconHeight),
                                         ICON_MIN, G::maxIconSize);
}

QString IconView::sizeStepText()
{
    // What the current size means to the user, for the slider's tooltip.
    if (isWrapping()) {
        const int tpr = ThumbSizeSteps::currentTpr(justifyRowWidth(), getCellSize().width());
        return tpr == 1 ? QString("1 thumbnail per row")
                        : QString("%1 thumbnails per row").arg(tpr);
    }
    return QString("%1 px").arg(qMax(iconWidth, iconHeight));
}

void IconView::setSizeStep(int step, QString src)
{
    if (isDebug || G::isLogger) G::log("IconView::setSizeStep", objectName() + " " + src);
    step = qBound(0, step, sizeStepCount() - 1);
    if (isWrapping()) {
        if (step == sizeStep()) return;
        const int tpr = ThumbSizeSteps::tprFromWrapStep(step, justifyRowWidth(),
                                     iconViewDelegate->getCellWidthFromThumbWidth(0),
                                     ICON_MIN, G::maxIconSize);
        applyTpr(tpr, src);
    }
    else {
        /* Compare sizes, not steps: after a dock drag the size can sit between steps,
           and moving the slider to the nearest one must still apply it. */
        const int size = ThumbSizeSteps::ladderSize(step, ICON_MIN, G::maxIconSize);
        if (size == qMax(iconWidth, iconHeight)) return;
        applyFilmstripSize(size, src);
    }
}

void IconView::beginSizeDrag()
{
    // Hold the row at the centre (or the top) for the whole drag. See sizeDragAnchorRow.
    sizeDragAnchorRow = -1;
    int row;
    bool atTop;
    sizeAnchor(row, atTop);
    sizeDragAnchorRow = row;
    sizeDragAnchorAtTop = atTop;
}

void IconView::endSizeDrag()
{
    sizeDragAnchorRow = -1;
}

void IconView::sizeAnchor(int &row, bool &atTop)
{
    // The row a size change keeps in place: a drag's anchor, else the centre cell.
    if (sizeDragAnchorRow >= 0 && sizeDragAnchorRow < dm->sf->rowCount()) {
        row = sizeDragAnchorRow;
        atTop = sizeDragAnchorAtTop;
        return;
    }
    QPoint centerPoint(viewport()->width() / 2, viewport()->height() / 2);
    QModelIndex centerIdx = indexAt(centerPoint);
    row = centerIdx.isValid() ? centerIdx.row() : dm->currentSfRow;
    atTop = verticalScrollBar()->value() == 0;
}

void IconView::applyTpr(int tpr, QString src)
{
/*
    Sets a wrapping view to tpr thumbs per row, the cells filling the row exactly. The
    caller has bounded tpr (Views/thumbsizesteps.h), so the cell is never larger than
    maxIconSize and the thumb never smaller than ICON_MIN.

    assignedIconWidth remembers the size so rejustify() keeps it through a window resize
    or a preference change. The view stays at the top if it was there, else the anchor
    row is re-centered, and the icon range is refreshed so a jump of several steps cannot
    leave the loaded icon chunk short (blank thumbnails).
*/
    int anchorRow;
    bool atTop;
    sizeAnchor(anchorRow, atTop);

    const int wRow = justifyRowWidth();
    tpr = qMax(1, tpr);
    const int wCell = wRow / tpr;

    iconWidth = iconViewDelegate->getThumbWidthFromCellWidth(wCell);
    iconHeight = static_cast<int>(iconWidth / bestAspectRatio);
    assignedIconWidth = iconWidth;
    skipResize = true;      // prevent feedback loop

    G::ScrollSignalGuard scrollGuard;   // the resize scrolls; that is not the user
    setThumbParameters();
    if (atTop) verticalScrollBar()->setValue(0);
    else if (anchorRow >= 0) scrollToRow(anchorRow, src);

    m2->updateIconRange(src);
}

int IconView::justifyMargin()
{
/*
    The ListView can hold x amount of icons in a row before it wraps to the next row.
    There will be a right margin where there was not enough room for another icon. This
    function returns the right margin amount. It is used in MW::gridDisplay to determine
    if a rejustify is req'd.
*/
    if (isDebug || G::isLogger) G::log("IconView::justifyMargin", objectName());
    int wCell = iconViewDelegate->getCellSize().width();
    int wRow = width() - G::scrollBarThickness - 8;    // always include scrollbar

    // right margin
    return wRow % wCell;
}


void IconView::rejustify(/*int prevMidVisibleCell*/)
{
/*
    This function controls the resizing behavior of the thumbnails in gridview
    and thumbview when wrapping = true and the window is resized or the
    gridview preferences are edited. The grid cells sizes are maintained while
    keeping the right side "justified". The cells can be direcly adjusted using
    the "[" and "]" keys, but this is handled by the justify() function.

    The key to making this work is the variable assignedThumbWidth, which is
    increased or decreased in the justify() function, and used to maintain the
    cell size during the resize and preference adjustment operations.
*/
    /*  Take the resize burst's anchor (see resizeEvent) BEFORE any early return, so a
        skipped rejustify cannot leave a stale anchor for the next resize. */
    const int burstAnchor = resizeAnchorRow;
    const bool burstAnchorAtTop = resizeAnchorAtTop;
    resizeAnchorRow = -1;

    // Skip if wrapping is disabled as justification only applies to grid-style layouts
    if (!isWrapping()) return;

    /* During startup the thumbDock is parked on the left (MW init addDockWidget
       LeftDockWidgetArea) before restoreState() moves it to its saved location.
       That makes thumbView wrapping, so a folder-load refresh would rejustify the
       icons to the transient narrow left-dock width, shrinking the persisted thumb
       size (loaded in MW::createThumbView) down toward ICON_MIN. Skip until init
       completes; MW::showEvent applies the size via setThumbSize() once the real
       layout is restored. */
    if (G::isInitializing && objectName() == "Thumbnails") return;

    QString src = "IconView::rejustify";
    if (isDebug || G::isLogger) G::log(src, objectName());

    /*  The row to keep centred.  After a window resize it is the one resizeEvent captured
        at the start of the burst -- by now the pixel scroll offset has been reinterpreted
        under a different cells-per-row, so the cell at the centre is a different image
        (see resizeEvent).  Otherwise, the cell at the centre before the layout changes. */
    int centerRow;
    bool atTop;
    if (burstAnchor >= 0 && burstAnchor < dm->sf->rowCount()) {
        centerRow = burstAnchor;
        atTop = burstAnchorAtTop;
    }
    else {
        QPoint centerPoint(viewport()->width() / 2, viewport()->height() / 2);
        QModelIndex centerIdx = indexAt(centerPoint);
        centerRow = centerIdx.isValid() ? centerIdx.row() : dm->currentSfRow;
        /* If the view is at the very top, preserve top-alignment instead of re-centering
           the geometric middle row. Re-centering would scroll a top-aligned view down (the
           middle visible row is not row 0), which defeats the scroll-to-top on a new
           folder load. */
        atTop = verticalScrollBar()->value() == 0;
    }

    // Calculate available row width, accounting for scrollbars and a small margin
    int wRow = width() - G::scrollBarThickness - 8;

    /* Keep assignedIconWidth within bounds. CLAMP, not "fall back to iconWidth": a
       workspace restore sets both to the stored width, so an over-size value (old
       settings hold 263 / 290) fell back to itself and survived. */
    assignedIconWidth = qBound(ICON_MIN, assignedIconWidth, G::maxIconSize);

    // Determine cell width based on the assigned reference width
    int wCell = iconViewDelegate->getCellWidthFromThumbWidth(assignedIconWidth);
    if (wCell <= 0) return;

    // Calculate how many thumbs fit per row
    int tpr = wRow / wCell;
    if (tpr <= 0) tpr = 1;

    // Recalculate cell width to perfectly fill the available row width (justification)
    wCell = wRow / tpr;

    /* The same ceiling justify() applies, so the largest size [ ] can reach is also the
       largest a resize or a workflow switch can produce. Without it, justification
       widened a near-max cell by up to 2x: a 1080 px Browse grid restored at the max
       width came back 3 per row (~345 px thumbs) where Enlarge stops at 5 per row. */
    while (wCell > G::maxIconSize && tpr < wRow) wCell = wRow / ++tpr;

    // Update icon dimensions to match the new justified cell width
    iconWidth = iconViewDelegate->getThumbWidthFromCellWidth(wCell);
    iconHeight = static_cast<int>(iconWidth / bestAspectRatio);

    // Prevent a feedback loop by flagging that we are already handling the resize
    skipResize = true;

    // Update the delegate with new dimensions and clear the QCache
    setThumbParameters();

    // Maintain the user's position: keep the top at the top, else re-center the
    // mid-visible cell
    if (atTop) {
        verticalScrollBar()->setValue(0);
    }
    else if (centerRow >= 0) {
        scrollToRow(centerRow, src);
    }

    // scrollToRow(dm->scrollToIcon, src);

    // Synchronize visibility ranges for caching and metadata reading
    m2->updateIconRange(src);




    // // get
    // int wRow = width() - G::scrollBarThickness - 8;    // always include scrollbar
    // if (assignedIconWidth < 40 || assignedIconWidth > 480) assignedIconWidth = iconWidth;
    // int wCell = iconViewDelegate->getCellWidthFromThumbWidth(assignedIconWidth);

    // if (wCell == 0) return;
    // int tpr = wRow / wCell;

    // if (tpr == 0) return;
    // wCell = wRow / tpr;

    // iconWidth = iconViewDelegate->getThumbWidthFromCellWidth(wCell);
    // iconHeight = static_cast<int>(iconWidth / bestAspectRatio);
    // /*
    // qDebug().noquote() << src << objectName()
    //          << "assignedIconWidth =" << assignedIconWidth
    //          << "wRow =" << wRow
    //          << "wCell =" << wCell
    //          << "tpr =" << tpr
    //          << "iconWidth =" << iconWidth
    //          << "iconHeight =" << iconHeight
    //          << "midVisibleCell =" << midVisibleCell
    //     ;
    // //*/

    // skipResize = true;      // prevent feedback loop


    // setThumbParameters();
    // scrollToRow(dm->scrollToIcon, src);

    // m2->updateIconRange(true, src);
}

void IconView::justify(JustifyAction action)
{
/*
   This function enlarges or shrinks the grid cells while keeping the right hand side
   margin minimized: one step of thumbs per row (Views/thumbsizesteps.h), the same step
   the status bar's thumbnail size slider takes.

   It is critical to use the correct row width (justifyRowWidth): the superclass
   QListView uses a width that assumes there will always be a scrollbar and also a
   "margin", determined by experimentation to be 8 pixels.

   The range is bounded both ways: no cell above G::maxIconSize (the same ceiling as
   rejustify) and no thumb below ICON_MIN. Shrink used to have no floor, so repeated [
   drove the thumbs toward zero. And every step changes the size: with small cells in a
   wide row, tpr - 1 could give the same cell width and ] got stuck (see wrapTprs).

   JustifyAction:
        Shrink = 1,
        Enlarge = -1
*/
    QString src = "IconView::justify";
    if (isDebug || G::isLogger) G::log(src, objectName());

    // Enlarge = -1 is one step up (fewer per row), Shrink = +1 one step down
    const int step = sizeStep() - action;
    if (step < 0 || step >= sizeStepCount()) return;    // already at the end
    setSizeStep(step, src);
}

void IconView::updateThumbRectRole(const QModelIndex index, QRect iconRect)
{
/*
    IconViewDelegate triggers this to provide rect data to calc thumb mouse
    click position that is then sent to imageView to zoom to the same spot.
*/
    // qDebug() << "IconView::updateThumbRectRole" << index << iconRect;
    QString src = "IconView::updateThumbRectRole";
    if (isDebug || G::isLogger) G::log(src, objectName());
    emit setValSf(index.row(), 0, iconRect, dm->instance, src, G::IconRectRole);
}

void IconView::resizeEvent(QResizeEvent *)
{
/*
    The resizeEvent can be triggered by a change in the gridView cell size (thumbWidth)
    that requires justification; by a change in the thumbDock splitter; or a resize of
    the application window.

    The IconView can be a gridView, a wrapping thumbView, or a non-wrapping thumbView
    (docked top or bottom).

    If the view is wrapping and the width changes then a rejustification of the icons is
    required. There is a delay before rejustification in case there are multiple resize
    events to minimize calls to rejustification. That is filtered by checking if the
    ThumbView width has changed or skipResize has been set.

    This event is not forwarded to QListView::resize. This would cause multiple scroll
    events which isn't pretty at all.
*/
    if (isDebug || G::isLogger) G::log(" ");
    if (isDebug || G::isLogger)
        G::log("IconView::resizeEvent", objectName());
    /*
    if (m2->thumbDock != nullptr) {
        qDebug() << "IconView::resizeEvent"
                 << "m2->thumbDock->isFloating() ="
                 << m2->thumbDock->isFloating();
        if (m2->thumbDock->isFloating()) return;
    }
    //*/

    // int prevMidVisibleCell = midVisibleCell;

    /*
    qDebug() << "IconView::resizeEvent"
             << "Object =" << objectName()
             << "hScroll Policy =" << horizontalScrollBarPolicy()
             << "thumbSplitDrag =" << thumbSplitDrag
             << "isWrapping =" << isWrapping()
             << "G::isInitializing =" << G::isInitializing
             << "m2->gridDisplayFirstOpen =" <<  m2->gridDisplayFirstOpen
             << "midVisibleCell =" <<  midVisibleCell
                ;
                //    */

    // must come after width parameters
    // if (G::isInitializing || (G::isLoadLinear && !G::isLinearLoadDone) /*|| m2->gridDisplayFirstOpen*/) {
    //     prevWidth = width();
    //     return;
    // }

    if (thumbSplitDrag) return;

    G::resizingIcons = true;

    // Rejustify icons
    bool widthChange = width() != prevResizeWidth;
    bool needToRejustify = isWrapping() && widthChange;

    if (needToRejustify) {
        /*  HOLD THE IMAGE IN PLACE THROUGH THE WHOLE RESIZE.

            The scroll position is a PIXEL offset, and a wrapping view's rows-per-pixel
            changes with its width: a maximize animates through ~10 widths, 6 cells a row
            becoming 13, and the same offset lands on a different image at every step.
            Measured (probe trace, 2026-10-01): centre row 33,537 drifted to 72,689 during a
            maximize -- far outside the loaded icon chunk, so the grid showed nothing --
            and rejustify, which read its anchor off the centre AFTER the drift, then
            locked the view there.  Restoring drifted back to 27,945, not 33,537.

            So the anchor is captured ONCE, at the burst's first event, from the last
            settled layout (midVisibleCell -- updateVisible's, computed before this width
            existed), and every event of the burst re-centres on it, which also keeps it
            inside the loaded chunk.  rejustify uses and clears it.  A view at the top
            stays at the top.

            ONE TIMER, RESTARTED, not a singleShot per event: the burst used to queue a
            rejustify per resize step -- ten re-layouts for one maximize. */
        if (resizeAnchorRow < 0) {
            resizeAnchorAtTop = verticalScrollBar()->value() == 0;
            resizeAnchorRow = (midVisibleCell >= 0 && midVisibleCell < dm->sf->rowCount())
                                  ? midVisibleCell : dm->currentSfRow;
        }
        if (!resizeAnchorAtTop && resizeAnchorRow >= 0) {
            G::ScrollSignalGuard scrollGuard;   // our own scroll, not the user's
            scrollTo(dm->sf->index(resizeAnchorRow, 0), QAbstractItemView::PositionAtCenter);
        }
        rejustifyTimer.start(500);              // calls calcViewportParameters
    }
    prevResizeWidth = width();

    // req'd to show/hide scrollbar in thumb dock
    setThumbParameters();

    QString src = "IconView::resizeEvent";
    if (!needToRejustify) m2->updateIconRange(src);
    /*
    qDebug().noquote() << src
             << "Object =" << objectName()
             << "first =" << iconViewDelegate->firstVisible
             << "last  =" << iconViewDelegate->lastVisible
                ;
                //*/

    // // create flag resizeJustDone, and scollToCurrent when mouse release
    // if (isLeftMouseBtnPressed) {
    //     if (!isCellVisible(dm->currentSfRow)) {
    //         scrollToCurrent(src);
    //     }
    //     resizeJustDone = true;
    // }

    resizeJustDone = true;

}

void IconView::thumbsFitTopOrBottom(QString src)
{
    /*
        The thumbnail size is adjusted to fit the thumbDock height and scrolled to
        keep the midVisibleThumb in the middle. Other objects visible (docks and
        central widget) are resized.

        Called by MW::eventFilter when a thumbDock resize event occurs triggered by
        the user resizing the thumbDock.

        Called when thumbViewShowLabel is changed.

        For icon cell anatomy see diagram at top of iconviewdelegate.cpp.
    */
    QString fun = "IconView::thumbsFitTopOrBottom";
    if (isDebug || G::isLogger) G::log(fun, objectName() + " src: " + src);

    // viewport available height
    int newViewportHt = height() - G::scrollBarThickness;

    // best aspect ratio to use
    double ba = bestAspectRatio;
    if (ba > 1.0) ba = 1.0;

    // max/min viewport height adjusted for best aspect ratio to use
    int hMax = static_cast<int>(G::maxIconSize * ba);
    int hMin = static_cast<int>(G::minIconSize * ba);

    // max/min cell size
    int maxCellHeight = iconViewDelegate->getCellHeightFromThumbHeight(hMax);
    int minCellHeight = iconViewDelegate->getCellHeightFromThumbHeight(hMin);

    bool exceedsLimits = newViewportHt > maxCellHeight || newViewportHt < minCellHeight;

    // do nothing if exceed limits
    if (exceedsLimits) {
        if (isDebug) {
            qDebug() << "IconView::thumbsFitTopOrBottom exceedsLimits"
                     << "newViewportHt =" << newViewportHt
                     << "maxCellHeight =" << maxCellHeight
                     << "minCellHeight =" << minCellHeight;
        }
        return;
    }

    // newViewportHt is okay, set icon size
    iconHeight = iconViewDelegate->getThumbHeightFromAvailHeight(newViewportHt);
    iconWidth = static_cast<int>(iconHeight * bestAspectRatio);

    if (isDebug) {
        qDebug() << "IconView::thumbsFitTopOrBottom" << objectName()
                 << "newViewportHt =" << newViewportHt
                 << "maxCellHeight =" << maxCellHeight
                 << "minCellHeight =" << minCellHeight
                 << "bestAspectRatio =" << bestAspectRatio
                 << "iconHeight =" << iconHeight
                 << "iconWidth =" << iconWidth
                 << "hMax =" << hMax
                 << "hMin =" << hMin
                 << "G::maxIconSize =" << G::maxIconSize;
    }

    // This calls setThumbParameters, which now clears the iconCache
    setThumbSize();
}

// void IconView::thumbsFitTopOrBottom(QString src)
// {
// /*
//     The thumbnail size is adjusted to fit the thumbDock height and scrolled to
//     keep the midVisibleThumb in the middle. Other objects visible (docks and
//     central widget) are resized.

//     Called by MW::eventFilter when a thumbDock resize event occurs triggered by
//     the user resizing the thumbDock.

//     Called when thumbViewShowLabel is changed.

//     For icon cell anatomy see diagram at top of iconviewdelegate.cpp.
// */
//     QString fun = "IconView::thumbsFitTopOrBottom";
//     if (isDebug || G::isLogger) G::log(fun, objectName());
//     /*
//     qDebug() << "IconView::thumbsFitTopOrBottom  midVisibleCell =" << midVisibleCell << objectName()
//                 ; //*/

//     // viewport available height
//     int newViewportHt = height() - G::scrollBarThickness;

//     // best aspect ratio to use
//     double ba = bestAspectRatio;
//     if (ba > 1.0) ba = 1.0;

//     // max/min viewport height adjusted for best aspect ratio to use
//     int hMax = static_cast<int>(G::maxIconSize * ba);
//     int hMin = static_cast<int>(G::minIconSize * ba);

//     // max/min cell size
//     int maxCellHeight = iconViewDelegate->getCellHeightFromThumbHeight(hMax);
//     int minCellHeight = iconViewDelegate->getCellHeightFromThumbHeight(hMin);

//     bool exceedsLimits = newViewportHt > maxCellHeight || newViewportHt < minCellHeight;
//     /*
//     qDebug() << "IconView::thumbsFitTopOrBottom"
//              << "newViewportHt =" << newViewportHt
//              << "maxCellHeight =" << maxCellHeight
//              << "minCellHeight =" << minCellHeight
//              << "exceedsLimits =" << exceedsLimits
//                 ;
//                 //*/

//     // do nothing if exceed limits
//     if (exceedsLimits) {
//         /*
//         qDebug() << "IconView::thumbsFitTopOrBottom  exceedsLimits"
//                  << "newViewportHt =" << newViewportHt
//                  << "maxCellHeight =" << maxCellHeight
//                  << "minCellHeight =" << minCellHeight
//             ;//*/
//         return;
//     }

//     // newViewportHt is okay, set icon size
//     iconHeight = iconViewDelegate->getThumbHeightFromAvailHeight(newViewportHt);
//     iconWidth = static_cast<int>(iconHeight * bestAspectRatio);

//     /*
//     qDebug() << "IconView::thumbsFitTopOrBottom" << objectName()
//              << "newViewportHt =" << newViewportHt
//              << "maxCellHeight =" << maxCellHeight
//              << "minCellHeight =" << minCellHeight
//              << "bestAspectRatio =" << bestAspectRatio
//              << "iconHeight =" << iconHeight
//              << "iconWidth =" << iconWidth
//              << "hMax =" << hMax
//              << "hMin =" << hMin
//              << "G::maxIconSize =" << G::maxIconSize
//                 ;
//     //    */

//     setThumbSize();
// }

void IconView::repaintView()
{
    qDebug() << "IconView::repaintView";
    repaint();
}

void IconView::updateView()
{
/*
    Force the view delegate to update.
*/
    if (isDebug) G::log("IconView::updateView", objectName());
    update();
}

int IconView::scrollPosition()
{
/*
    Return the position of the scrollbar.  This will be the vertical scrollbar if
    isWrapping and the horizontal scrollbar otherwise.  This is used in the determine
    if there is a need to scroll to render the current index visible in a filter
    change.
*/
    if (isWrapping()) return verticalScrollBar()->sliderPosition();
    else return horizontalScrollBar()->sliderPosition();
}

void IconView::scrollDown(int /*step*/)
{
    if (isDebug) G::log("IconView::scrollDown", objectName());
    if(isWrapping()) {
        QScrollBar *sb = verticalScrollBar();
        sb->setValue(sb->value() + getCellSize().height());
    }
    else {
        QScrollBar *sb = horizontalScrollBar();
        sb->setValue(sb->value() + getCellSize().width());
    }
}

void IconView::scrollUp(int /*step*/)
{
    if (isDebug) G::log("IconView::scrollUp", objectName());
    if(isWrapping()) {
        QScrollBar *sb = verticalScrollBar();
        sb->setValue(sb->value() - getCellSize().height());
    }
    else {
        QScrollBar *sb = horizontalScrollBar();
        sb->setValue(sb->value() - getCellSize().width());
    }
}

void IconView::scrollPageDown(int /*step*/)
{
    if (isDebug) G::log("IconView::scrollPageDown", objectName());
    if(isWrapping()) {
        verticalScrollBar()->triggerAction(QAbstractSlider::SliderPageStepAdd);
    }
    else {
        horizontalScrollBar()->triggerAction(QAbstractSlider::SliderPageStepAdd);
    }
}

void IconView::scrollPageUp(int /*step*/)
{
    if (isDebug) G::log("IconView::scrollPageUp", objectName());
    if(isWrapping()) {
        verticalScrollBar()->triggerAction(QAbstractSlider::SliderPageStepSub);
    }
    else {
        horizontalScrollBar()->triggerAction(QAbstractSlider::SliderPageStepSub);
    }
}

void IconView::scrollToRow(int row, QString source)
{
/*
    This is called to scroll to the current image or to sync the other views (thumbView,
    gridView and tableView). When the user switches views (loupe, grid and table) the
    thumbView, gridView or tableView is made visible. Hidden widgets cannot be updated. It
    takes time for the view to be rendered, so we have to query it to make sure it is ready to
    accept a scrollto request. This is done by testing the actual maximum size of the
    scrollbars compared to a calculated amount in the okToScroll function.

    source is the calling function and is used for debugging.
*/
    QString src = "IconView::scrollToRow";
    if (isDebug || G::isLogger)
    {
        QString msg = " row = " + QVariant(row).toString()
                      + " src = " + source;
        G::log(src, objectName() + msg);
    }
    /*
    qDebug() << "IconView::scrollToRow" << objectName()
             << "row =" << row
             << "src =" << source;
                // */
    QModelIndex idx = dm->sf->index(row, 0);
    if (!idx.isValid()) return;

    scrollTo(idx, QAbstractItemView::PositionAtCenter);
}

void IconView::centerOnRow(int row, const QString &source)
{
/*
    scrollToRow, and it holds through a resize that is still settling. A view just shown
    at a new width has a rejustify pending (resizeEvent, 500 ms) that puts back the
    position captured before this scroll, usually the top.
*/
    scrollToRow(row, source);
    if (resizeAnchorRow >= 0) {
        resizeAnchorRow = row;
        resizeAnchorAtTop = false;
    }
}

void IconView::scrollToCurrent(QString source)
/*
    Called from MW::fileSelectionChange.
*/
{
    QString src = "IconView::scrollToCurrent";
    if (isDebug || G::isLogger)
        G::log(src, objectName() + " from " + source);
    // if (!dm->currentSfIdx.isValid() || G::isInitializing /*|| !readyToScroll()*/) return;
    /*
    qDebug() << "IconView::scrollToCurrent" << dm->currentSfIdx
             << "source =" << source
             << "objectName() =" << objectName()
             << "G::ignoreScrollSignal =" << G::ignoreScrollSignal
             << "dm->currentSfIdx =" << dm->currentSfIdx
           ;
    // */

    G::ScrollSignalGuard scrollGuard;   // our own scroll, not the user's
    if (dm->currentSfIdx.isValid()) {
        scrollTo(dm->currentSfIdx, ScrollHint::PositionAtCenter);
        // updateMidVisibleCell(src);
    }
}

void IconView::ensureRowVisible(int row, QString source)
/*
    Minimal scroll to bring row into view (used to follow a shift-extended selection so the
    cell just beyond the selection edge becomes visible). Unlike scrollToRow, which centers
    the row, EnsureVisible only scrolls far enough to expose the row at the viewport edge.
*/
{
    if (isDebug || G::isLogger)
        G::log("IconView::ensureRowVisible", objectName() + " row = " +
               QVariant(row).toString() + " src = " + source);
    QModelIndex idx = dm->sf->index(row, 0);
    if (!idx.isValid()) return;
    G::ScrollSignalGuard scrollGuard;   // our own scroll, not the user's
    scrollTo(idx, QAbstractItemView::EnsureVisible);
}

// void IconView::scrollContentsBy(int dx, int dy)
// {
//     qDebug() << "SCROLL EVENT: scrollContentsBy dx =" << dx << "dy =" << dy;
//     QListView::scrollContentsBy(dx, dy);
// }

void IconView::enterEvent(QEnterEvent *event)
{
    if (isDebug) G::log("IconView::enterEvent", objectName());
    wheelSpinningOnEntry = G::wheelSpinning;
    /*
    qDebug() << "IconView::enterEvent" << objectName()
             << "G::wheelSpinning =" << G::wheelSpinning
             << "wheelSpinningOnEntry =" << wheelSpinningOnEntry
        ; //*/
}

void IconView::leaveEvent(QEvent *event)
{
    if (isDebug) G::log("IconView::leaveEvent", objectName());
    wheelSpinningOnEntry = false;
    mouseOverThumbView = false;
    setCursor(Qt::ArrowCursor);
    prevIdx = model()->index(-1, -1);
    setVersionsBadgeHover(QString());
    setStackBadgeHover(QString());
    QListView::leaveEvent(event);
}

void IconView::setVersionsBadgeHover(const QString &key)
{
/*
    The row key of the master whose versions badge the mouse is over ("" = none). Keyed,
    not by row, so a reorder under the mouse cannot outline the wrong cell. Repaints the
    old and new cells only.
*/
    const QString old = iconViewDelegate->hoverVersionsBadge();
    if (old == key) return;
    iconViewDelegate->setHoverVersionsBadgeKey(key);
    auto repaintKey = [this](const QString &k) {
        if (k.isEmpty()) return;
        const int sfRow = dm->proxyRowFromKey(k);
        if (sfRow >= 0) viewport()->update(visualRect(model()->index(sfRow, 0)));
    };
    repaintKey(old);
    repaintKey(key);
}

void IconView::setStackBadgeHover(const QString &key)
{
/*
    The row key of the image whose stacks badge the mouse is over ("" = none), as
    setVersionsBadgeHover.
*/
    const QString old = iconViewDelegate->hoverStackBadge();
    if (old == key) return;
    iconViewDelegate->setHoverStackBadgeKey(key);
    auto repaintKey = [this](const QString &k) {
        if (k.isEmpty()) return;
        const int sfRow = dm->proxyRowFromKey(k);
        if (sfRow >= 0) viewport()->update(visualRect(model()->index(sfRow, 0)));
    };
    repaintKey(old);
    repaintKey(key);
}

/* WHEELPROBE: wheel instrumentation (G::isWheelProbe, with the other probe switches in
   global.cpp). Reports what the pointing device actually sends (source, phase, both
   deltas) and which scroll engine handled it. This is what established that neither the
   delta nor the event source can identify a mouse wheel -- see the gate in
   IconView::wheelEvent. */

void IconView::wheelEvent(QWheelEvent *event)
{
    if (G::isInitializing) return;

    if (G::isWheelProbe)
        qDebug().noquote()
            << "WHEELPROBE" << objectName()
            << "source =" << event->source()
            << "phase =" << event->phase()
            << "pixelDelta =" << event->pixelDelta()
            << "angleDelta =" << event->angleDelta()
            << "inverted =" << event->inverted()
            << "isWrapping =" << isWrapping()
            << "wheelSensitivity =" << G::wheelSensitivity;

    if (event->source() == Qt::MouseEventSynthesizedBySystem ||
        event->source() == Qt::MouseEventNotSynthesized)
    {

        QPoint numPixels = event->pixelDelta();
        QPoint numDegrees = event->angleDelta() / 8;

        // --- UPDATED ASSASSIN SHIELD & TAP-TO-STOP ---
        if (numPixels.isNull() && numDegrees.isNull()) {

            // TAP-TO-STOP: When you plant your fingers on the glass, macOS sends
            // a 0-delta event with the ScrollBegin phase. We must catch it here!
            if (event->phase() == Qt::ScrollBegin) {
                stopScrolling();
            }

            event->accept();
            return;
        }

        // Hijack the event and NEVER call QListView::wheelEvent.
        event->accept();

        /* MOUSE WHEEL: scroll a fixed amount per click, set by the preference
           "Mouse wheel / trackpad sensitivity".  A wheel must never reach the kinetic
           engine below: its flick velocity ignores the preference and keeps gliding
           for hundreds of thumbnails after the spin stops.

           The ONLY reliable test is the scroll PHASE.  A trackpad gesture always
           carries a phase (ScrollBegin/Update/End/Momentum); a wheel always reports
           Qt::NoScrollPhase.  Two other tests were tried and both failed on a real
           wheel (measured with the G::isWheelProbe tracing below):

             - pixelDelta().isNull() -- macOS sets hasPreciseScrollingDeltas for many
               mice and Qt then fills in BOTH pixelDelta and angleDelta.  Measured:
               pixelDelta (0,-13), angleDelta (0,-26) for one click.
             - source() == Qt::MouseEventNotSynthesized -- a wheel can arrive as
               Qt::MouseEventSynthesizedBySystem (as the test mouse does), so this
               excludes the very device it was meant to catch.

           Do not reinstate either test. */
        if (event->phase() == Qt::NoScrollPhase) {
            wheelClickScroll(event);
            return;
        }

        qreal currentDx = 0;
        qreal currentDy = 0;

        if (!numPixels.isNull()) {
            currentDx = numPixels.x();
            currentDy = numPixels.y();
        } else if (!numDegrees.isNull()) {
            currentDx = (numDegrees.x() / 15.0) * 20.0;
            currentDy = (numDegrees.y() / 15.0) * 20.0;
        }

        /* HORIZONTAL THUMBVIEW: remap a vertical-only delta onto the x axis.

           When the thumbDock is docked top or bottom the thumbView is a single
           non-wrapping row: it has a horizontal scrollbar and no vertical one (see
           MW::setThumbDockFeatures).  A mouse wheel only ever reports an
           angleDelta().y(), so without this remap the whole delta is applied to a
           vertical scrollbar with no range and nothing moves.  isWrapping() is the
           axis test used throughout this class (scrollPosition, scrollDown,
           scrollPageDown), so gridView and a wrapping thumbView (docked left/right
           or floating) are unaffected, as are gestures that already carry an x
           component (two-finger horizontal, tilt wheel, Shift+wheel on macOS).

           This deliberately covers a trackpad vertical two-finger swipe as well as a
           mouse wheel, which matches how a single-row list behaves elsewhere on
           macOS.  To restrict it to a physical mouse only, add the source test:
               if (!isWrapping() && currentDx == 0 && currentDy != 0 &&
                   event->source() == Qt::MouseEventNotSynthesized)
           after which a trackpad vertical swipe over a horizontal thumbView does
           nothing.  This is the only place horizontal wheel scrolling is decided.
        */
        if (!isWrapping() && currentDx == 0 && currentDy != 0) {
            currentDx = currentDy;
            currentDy = 0;
        }

        // Tap-to-Stop Fallback: In case your tap registered a tiny 1-pixel micro-movement
        if (event->phase() == Qt::ScrollBegin) {
            stopScrolling();
        }

        // Boost the raw OS input to give it massive launch speed
        qreal flickMultiplier = 3.0; // Adjust this to hit your 200-icon goal
        qreal targetVx = currentDx * flickMultiplier;
        qreal targetVy = currentDy * flickMultiplier;

        // The Hijack Engine: Only accept speeds that are FASTER than our current glide.
        // This genius trick allows us to absorb and completely ignore the OS's
        // short rapid-decay momentum events, keeping only the absolute peak velocity!
        if ((targetVx > 0 && kineticVelocityX <= 0) || (targetVx < 0 && kineticVelocityX >= 0)) {
            kineticVelocityX = targetVx; // Clean direction change
        } else {
            if (targetVx > 0) kineticVelocityX = qMax(kineticVelocityX, targetVx);
            else if (targetVx < 0) kineticVelocityX = qMin(kineticVelocityX, targetVx);
        }

        if ((targetVy > 0 && kineticVelocityY <= 0) || (targetVy < 0 && kineticVelocityY >= 0)) {
            kineticVelocityY = targetVy; // Clean direction change
        } else {
            if (targetVy > 0) kineticVelocityY = qMax(kineticVelocityY, targetVy);
            else if (targetVy < 0) kineticVelocityY = qMin(kineticVelocityY, targetVy);
        }

        if (G::isWheelProbe)
            qDebug().noquote() << "WHEELPROBE" << objectName()
                               << "KINETIC engine: velocity ="
                               << kineticVelocityX << kineticVelocityY;

        if (!kineticScrollTimer.isActive() && (qAbs(kineticVelocityX) > 0.1 || qAbs(kineticVelocityY) > 0.1)) {
            kineticScrollTimer.start(16);
        }

        return; // Done.
    }

    QListView::wheelEvent(event);
}

void IconView::applyKineticScroll()
{
    // 1. Base friction (Ensure kineticFriction in your header is ~0.99)
    kineticVelocityX *= kineticFriction;
    kineticVelocityY *= kineticFriction;

    // 2. Linear Drag (Replaces the broken 'easingFactor')
    // This forces a clean, smooth stop at the end of the glide.
    qreal linearDrag = 0.5;

    if (kineticVelocityX > 0) kineticVelocityX = qMax(0.0, kineticVelocityX - linearDrag);
    else if (kineticVelocityX < 0) kineticVelocityX = qMin(0.0, kineticVelocityX + linearDrag);

    if (kineticVelocityY > 0) kineticVelocityY = qMax(0.0, kineticVelocityY - linearDrag);
    else if (kineticVelocityY < 0) kineticVelocityY = qMin(0.0, kineticVelocityY + linearDrag);

    // 3. Accumulate fractional pixel movements
    scrollAccumulatorX += kineticVelocityX;
    scrollAccumulatorY += kineticVelocityY;

    // 4. Extract integer pixels to move
    int dx = static_cast<int>(scrollAccumulatorX);
    int dy = static_cast<int>(scrollAccumulatorY);

    if (dx != 0 || dy != 0) {
        horizontalScrollBar()->setValue(horizontalScrollBar()->value() - dx);
        verticalScrollBar()->setValue(verticalScrollBar()->value() - dy);

        scrollAccumulatorX -= dx;
        scrollAccumulatorY -= dy;
    }

    // 5. Clean Cutoff
    if (qAbs(kineticVelocityX) < 1.0 && qAbs(kineticVelocityY) < 1.0) {
        kineticScrollTimer.stop();
        kineticVelocityX = 0;
        kineticVelocityY = 0;
        scrollAccumulatorX = 0;
        scrollAccumulatorY = 0;
    }
}

qreal IconView::wheelSensitivityT()
/*
    The preference "Mouse wheel / trackpad sensitivity" (G::wheelSensitivity, 1 - 100
    percent of maximum sensitivity) as 0.0 - 1.0, where 0 is the MOST sensitive end
    (100%) and 1 the least (1%).  The inversion is here so the mappings below read in
    their natural direction: more of t = less of everything.
*/
{
    return 1.0 - (qBound(1, G::wheelSensitivity, 100) - 1) / 99.0;
}

qreal IconView::clickScrollPixels(bool horizontal)
/*
    The distance to scroll for one mouse wheel click.

    The unit is the thumbnail cell, so a click moves a meaningful number of thumbnails
    whatever the thumb size: 4 cells at 100% sensitivity, 1/4 cell at 1%, a bit over
    2 cells at the default 50%.
*/
{
    const qreal cells = 4.0 - 3.75 * wheelSensitivityT();
    const QSize cell = getCellSize();
    const int extent = horizontal ? cell.width() : cell.height();
    return cells * qMax(1, extent);
}

qreal IconView::clickScrollRestMs()
/*
    >>> THE REST TIME: how long one wheel click takes to coast to a stop. <<<

    Set it here.  2000 ms at 100% sensitivity, 500 ms at 1%, interpolated between.
    This is the damping ("friction") half of what the sensitivity preference controls;
    clickScrollPixels is the distance half.  Both move together, which is what makes
    the slider felt: the sensitive end scrolls further per click AND coasts, the other
    end moves a fraction of a thumbnail and stops quickly.
*/
{
    return 2000.0 - 1500.0 * wheelSensitivityT();
}

qreal IconView::clickScrollEase(qreal distance)
/*
    The fraction of the distance still pending that applyClickScroll moves per tick,
    derived from the rest time above rather than set directly.

    applyClickScroll decays what is pending geometrically, so after n ticks of 16 ms
    the distance left is distance * (1 - ease)^n, and it stops when that falls below
    the half pixel it can no longer render.  Solving for ease at n = rest / 16 gives
    the value that lands a click of this distance on the requested rest time.

    Ease therefore depends on the distance: a 4 cell click must decay more slowly than
    a quarter cell one to take as long, which a fixed fraction could not do.  It is
    computed once per click, not per tick.
*/
{
    const qreal ticks = qMax(1.0, clickScrollRestMs() / 16.0);
    const qreal d = qMax(2.0, qAbs(distance));
    const qreal ease = 1.0 - std::exp(std::log(0.5 / d) / ticks);
    return qBound(0.01, ease, 0.9);
}

qreal IconView::scrollInProgress(bool horizontal)
/*
    The signed speed/distance of any scroll still running, in the wheel delta sense
    (positive = scrolling back/up).  Zero when the view is at rest.
*/
{
    qreal motion = 0;
    if (kineticScrollTimer.isActive())
        motion += horizontal ? kineticVelocityX : kineticVelocityY;
    if (clickScrollTimer.isActive())
        motion += horizontal ? clickPendingX : clickPendingY;
    return motion;
}

void IconView::stopScrolling()
/*
    Bring both scroll engines (kinetic glide and wheel click) to an immediate stop.
*/
{
    kineticScrollTimer.stop();
    kineticVelocityX = 0;
    kineticVelocityY = 0;
    scrollAccumulatorX = 0;
    scrollAccumulatorY = 0;

    clickScrollTimer.stop();
    clickPendingX = 0;
    clickPendingY = 0;
    clickAccumulatorX = 0;
    clickAccumulatorY = 0;
}

void IconView::wheelClickScroll(QWheelEvent *event)
/*
    Scroll a fixed distance per mouse wheel click (see clickScrollPixels), instead of
    launching a kinetic flick.  Each click adds to the distance still to travel and
    applyClickScroll eases the view into it, so held-down spinning scrolls smoothly and
    continuously while a single click moves a predictable number of thumbnails.

    A click in the opposite direction to a scroll already in progress stops that scroll
    and does nothing else; the next click then scrolls in the new direction.  Without
    this a reversing click fights a glide that is still running and the view jumps.

    Axis: a wheel only reports a vertical delta, so as in wheelEvent the delta is
    applied to the x axis when the view is a single non-wrapping row (thumbView docked
    top or bottom).
*/
{
    event->accept();

    const bool horizontal = !isWrapping();

    int angle = event->angleDelta().y();
    if (angle == 0) angle = event->angleDelta().x();
    if (angle == 0) return;

    /* ONE EVENT = ONE CLICK: only the sign of the delta is used, never its size.

       The delta cannot count clicks.  Measured on a real wheel, one slow click is an
       angleDelta of 24 - 26 (not the nominal 120 per notch), and macOS scroll
       acceleration inflates the same click to 444 when spinning fast -- a 17x spread
       for identical physical input.  Scaling by that would make the scroll amount
       depend on spin speed, which is the opposite of a preference that sets the
       amount per click.  Spinning faster produces more events per second, so it
       already scrolls faster. */
    const qreal clicks = angle > 0 ? 1.0 : -1.0;

    // first click in the other direction stops the scroll, and does no more
    const qreal motion = scrollInProgress(horizontal);
    if (motion != 0 && (motion > 0) != (angle > 0)) {
        if (G::isWheelProbe)
            qDebug().noquote() << "WHEELPROBE" << objectName()
                               << "reverse click: stop scrolling";
        stopScrolling();
        return;
    }

    // a click takes over from any glide still running
    kineticScrollTimer.stop();
    kineticVelocityX = 0;
    kineticVelocityY = 0;
    scrollAccumulatorX = 0;
    scrollAccumulatorY = 0;

    const qreal distance = clicks * clickScrollPixels(horizontal);
    if (horizontal) clickPendingX += distance;
    else            clickPendingY += distance;

    clickEase = clickScrollEase(distance);

    if (G::isWheelProbe)
        qDebug().noquote()
            << "WHEELPROBE" << objectName()
            << "angle =" << angle
            << "pixelDelta =" << event->pixelDelta()
            << "clicks =" << QString::number(clicks, 'f', 3)
            << "wheelSensitivity =" << G::wheelSensitivity
            << "cell =" << getCellSize()
            << "perClick =" << QString::number(clickScrollPixels(horizontal), 'f', 1)
            << "restMs =" << QString::number(clickScrollRestMs(), 'f', 0)
            << "ease =" << QString::number(clickEase, 'f', 4)
            << "distance =" << QString::number(distance, 'f', 1)
            << "pending =" << QString::number(horizontal ? clickPendingX : clickPendingY,
                                              'f', 1);

    if (!clickScrollTimer.isActive()) clickScrollTimer.start(16);
}

void IconView::applyClickScroll()
/*
    Move a fraction of the distance still pending on each tick so a wheel click starts
    at once and eases into a clean stop.  Consecutive clicks add to the pending
    distance, which keeps continuous spinning smooth.
*/
{
    /* No floor on the step: a sub-pixel step still accumulates in clickAccumulator
       and emerges as a whole pixel a few ticks later.  Finishing the move early
       whenever the step fell below a pixel cut the tail off and brought the view to
       rest about a quarter sooner than clickScrollRestMs asked for. */
    const qreal stepX = clickPendingX * clickEase;
    const qreal stepY = clickPendingY * clickEase;

    clickPendingX -= stepX;
    clickPendingY -= stepY;

    clickAccumulatorX += stepX;
    clickAccumulatorY += stepY;

    int dx = static_cast<int>(clickAccumulatorX);
    int dy = static_cast<int>(clickAccumulatorY);

    if (dx != 0 || dy != 0) {
        horizontalScrollBar()->setValue(horizontalScrollBar()->value() - dx);
        verticalScrollBar()->setValue(verticalScrollBar()->value() - dy);

        clickAccumulatorX -= dx;
        clickAccumulatorY -= dy;
    }

    if (qAbs(clickPendingX) < 0.5 && qAbs(clickPendingY) < 0.5) {
        clickScrollTimer.stop();
        clickPendingX = 0;
        clickPendingY = 0;
        clickAccumulatorX = 0;
        clickAccumulatorY = 0;
    }
}

void IconView::wheelStopped()
{
    G::wheelSpinning = false;
    wheelSpinningOnEntry = false;
}

bool IconView::event(QEvent *event) {
/*
     Trap back/forward buttons on Logitech mouse to toggle pick status on thumbnail
*/
    if (isDebug) G::log("IconView::event");
    /*
    qDebug() << "IconView::event" << event;
    //*/
    if (event->type() == QEvent::NativeGesture) {
        QNativeGestureEvent *e = static_cast<QNativeGestureEvent *>(event);
        QPoint d = m2->thumbDock->pos();
        QPoint i = pos();
        QPoint c = e->position().toPoint();
        QPoint p;
        if (m2->thumbDock->isFloating()) p = c;
        else p = c - i - d;
        QModelIndex idx = indexAt(p);
        QRect vr = visualRect(model()->index(6,0));
        /*
        qDebug() << "IconView::event"
                 << "\n  d =" << d
                 << "\n  i =" << i
                 << "\n  c =" << c
                 << "\n  p =" << p
                 << "\n  idx =" << idx
                 << "\n  visualRect =" << vr
                    ;
        //*/
        if (idx.isValid()) {
             m2->togglePickMouseOverItem(idx);
        }
    }

    if (event->type() == QEvent::Enter) {
        mouseOverThumbView = true;
    }

    /* The right-click menu is built by Qt (Qt::ActionsContextMenu) as a child QMenu of
       this view, so turn on its tooltips as it is polished: a disabled entry (Merge with
       fewer than two images selected) shows its reason. */
    if (event->type() == QEvent::ChildPolished) {
        QObject *child = static_cast<QChildEvent *>(event)->child();
        if (QMenu *menu = qobject_cast<QMenu *>(child)) {
            menu->setToolTipsVisible(true);
            m2->syncScanSelectionAction();     // can a catalog scan run now?
        }
    }

    QListView::event(event);
    return true;
}

void IconView::showEvent(QShowEvent *event)
{
    if (G::isInitializing || G::stop) return;
    QListView::showEvent(event);
}

bool IconView::viewportEvent(QEvent *event)
{
    // use to intercept help event to change tooltips
    // qDebug() << "IconView::viewportEvent" << event;
    return QListView::viewportEvent(event);
}

void IconView::paintEvent(QPaintEvent *event)
{
    //qDebug() << "IconView::paintEvent" << event << event->region() << viewport()->visibleRegion();
    iconViewDelegate->resetFirstLastVisible();
    QListView::paintEvent(event);
}

void IconView::keyPressEvent(QKeyEvent *event){
    if (G::isLogger) G::log("IconView::keyPressEvent", event->text());
    // navigation keys are executed in MW::eventFilter to make sure they work no matter
    // what has the focus
    // qDebug() << "IconView::keyPressEvent" << event << objectName();
    if (objectName() == "Grid") {
        if (G::isEnterKey(event)) m2->loupeDisplay();
    }
}

void IconView::mousePressEvent(QMouseEvent *event)
{
/*
    Captures the position of the mouse click within the thumbnail. This is sent
    to imageView, which pans to the same center in zoom view. This is handy
    when the user wants to view a specific part of another image that is in a
    different position than the current image.
*/
    if (isDebug) G::log("IconView::mousePressEvent", objectName());
    /*
    qDebug() << "IconView::mousePressEvent"
             << event
             << "btn =" << event->button()
             << "modifiers =" << event->modifiers()
        ; //*/

    // record modifier (used in IconView::selectionChanged)
    modifiers = event->modifiers();
    /*  A new press: whatever the stack flyout did with the last release, this one's
        release is the user's. */
    ignoreNextRelease = false;
    // index clicked
    QModelIndex sfIdx = indexAt(event->pos());
    // mouse position used for jiggle allowance
    mousePressPos = event->pos();

    // is start tab currently visible
    if (m2->centralLayout->currentIndex() == m2->StartTab)
        m2->centralLayout->setCurrentIndex(m2->LoupeTab);

    if (event->button() == Qt::RightButton) {
        return;
    }

    if (!sfIdx.isValid()) return;

    /* forward and back buttons
       see also IconView::event for event->type() == QEvent::NativeGesture
       for Logitech mouse */
    if (event->button() == Qt::BackButton || event->button() == Qt::ForwardButton) {
        /*
        qDebug() << "IconView::mousePressEvent forward/back button" << idx;
        //*/
        if (sfIdx.isValid()) {
            m2->togglePickMouseOverItem(sfIdx);
        }
        return;
    }

    /*  The VERSIONS badge (a master's count or a version's name) opens the versions
        flyout (MW::showVersionBadgeMenu): Expand, Collapse, New, Rename, Set as Master.
        A plain click only: with a modifier it is an ordinary selection click. */
    if (event->button() == Qt::LeftButton && event->modifiers() == Qt::NoModifier
        && iconViewDelegate->versionsBadgeHit(sfIdx, visualRect(sfIdx), event->pos())) {
        /*  A button: the modal menu eats the release, or the release would select the
            cell alone. The flyout selects the clicked image if it is not selected yet,
            and that must read as a click in THIS view (no scroll), as the stack badge. */
        ignoreNextRelease = true;
        setVersionsBadgeHover(QString());
        G::fileSelectionChangeSource = objectName() == "Grid" ? "GridMouseClick"
                                                              : "ThumbMouseClick";
        const QString vText = iconViewDelegate->versionBadgeText(sfIdx);
        const QRect badge = iconViewDelegate->versionBadgeRect(visualRect(sfIdx), vText);
        m2->showVersionBadgeMenu(sfIdx, viewport()->mapToGlobal(badge.bottomLeft()));
        return;
    }

    /*  The STACKS badge opens the stack's flyout menu (Main/mwstacks.cpp). A plain
        click only, as the versions badge. */
    if (event->button() == Qt::LeftButton && event->modifiers() == Qt::NoModifier
        && iconViewDelegate->stackBadgeHit(sfIdx, visualRect(sfIdx), event->pos())) {
        ignoreNextRelease = true;
        setStackBadgeHover(QString());
        /*  The flyout selects the clicked image when it is not selected yet. That is a
            mouse click in THIS view, and must read as one: MW::fileSelectionChange clears
            the source after every change, so without this it took the keyboard branch
            and centred every view on the image (clicked A, then B's badge). */
        G::fileSelectionChangeSource = objectName() == "Grid" ? "GridMouseClick"
                                                              : "ThumbMouseClick";
        const QRect badge = iconViewDelegate->stackBadgeRect(sfIdx, visualRect(sfIdx));
        m2->showStackBadgeMenu(sfIdx, viewport()->mapToGlobal(badge.bottomLeft()));
        return;
    }

    // left button or touch
    if (event->button() == Qt::LeftButton) {
        // qDebug() << "IconView::mousePressEvent LeftMouseBtnPressed  row =" << sfIdx.row();
        isLeftMouseBtnPressed = true;
        if (objectName() == "Grid") G::fileSelectionChangeSource = "GridMouseClick";
        else G::fileSelectionChangeSource =  "ThumbMouseClick";
        dragQueue.append(sfIdx.row());
    }
}

void IconView::mouseMoveEvent(QMouseEvent *event)
{
    if (isDebug) G::log("IconView::mouseMoveEvent", objectName());
    /*
    qDebug() << "IconView::mouseMoveEvent"
             << event
             << "btn =" << event->button()
             << "modifiers =" << event->modifiers()
        ; //*/

    /*  Hover feedback on a master's VERSIONS badge (it toggles the group on click): the
        delegate outlines it like a button. Repaint only the cells that change. */
    {
        QString key;
        const QModelIndex sfIdx = indexAt(event->pos());
        if (event->buttons() == Qt::NoButton
            && iconViewDelegate->versionsBadgeHit(sfIdx, visualRect(sfIdx), event->pos()))
            key = sfIdx.data(G::KeyRole).toString();
        setVersionsBadgeHover(key);
        QString stackKey;
        if (event->buttons() == Qt::NoButton
            && iconViewDelegate->stackBadgeHit(sfIdx, visualRect(sfIdx), event->pos()))
            stackKey = sfIdx.data(G::KeyRole).toString();
        setStackBadgeHover(stackKey);
    }

    if (event->buttons() & Qt::LeftButton) {
        // allow small 'jiggle' tolerance before start drag
        int deltaX = qAbs(mousePressPos.x() - event->pos().x());
        int deltaY = qAbs(mousePressPos.y() - event->pos().y());
        if (deltaX > 2)  isMouseDrag = true;
        if (deltaY > 2)  isMouseDrag = true;
        if (isMouseDrag) {
            // QModelIndex idx = indexAt(event->pos());
            // if (!dragQueue.contains(idx.row())) {
            //     if (event->modifiers() & Qt::ControlModifier) m2->sel->toggleSelect(idx);
            //     if (event->modifiers() & Qt::ShiftModifier)  m2->sel->select(idx, event->modifiers(), "IconView::mouseMoveEvent");
            //     dragQueue.append(idx.row());
            // }
            /* No modifier moves, Opt/Alt copies, Shift adds the sidecars for another
               application (DragIntent). Cmd/Ctrl drags nothing. */
            const Qt::KeyboardModifiers dragMods = Qt::AltModifier | Qt::ShiftModifier;
            if (!(event->modifiers() & ~dragMods)) startDrag(Qt::MoveAction);
        }
    }
}

void IconView::mouseReleaseEvent(QMouseEvent *event)
{
    if (isDebug) G::log("IconView::mouseReleaseEvent", objectName());
    /*
    qDebug() << "IconView::mouseReleaseEvent"
             << event
             << " row =" << indexAt(event->pos()).row()
             << "btn =" << event->button()
             << "modifiers =" << event->modifiers()
             << "G::mode =" << G::mode
        ; //*/

    QModelIndex sfIdx = indexAt(event->pos());
    int sfRow = sfIdx.row();

    if (ignoreNextRelease) {
        ignoreNextRelease = false;
        isLeftMouseBtnPressed = false;
        isMouseDrag = false;
        return;
    }

    // update selection
    if (sfIdx.isValid()) {
        m2->sel->select(sfIdx, modifiers, "IconView::mouseReleaseEvent");
    }

    /* debug
    qDebug() << "\nIconView::mouseReleaseEvent"
             << "\n" << "sfIdx =" << sfIdx
             << "\n" << "sfIdx selected =" << selectionModel()->isSelected(sfIdx)
             << "\n" << "row =" << sfIdx.row()
             << "\n" << "row selected =" << selectionModel()->isRowSelected(sfIdx.row())
             << "\n" << "selected row count =" << RowSelection::Count(selectionModel())
             << "\n" << "dm selected row =" << dm->currentSfRow
             << "\n" << "resizeJustDone =" << resizeJustDone
             << "\n" << "isCellVisible(dm->currentSfRow) =" << isCellVisible(dm->currentSfRow)
             << "\n" << "!event->modifiers() =" << !event->modifiers()
             << "\n" << "ctrl modifier =" << (event->modifiers() & Qt::ControlModifier)
             << "\n" << "G::isTraining =" << G::isTraining
                ;
                //*/

    if (!event->modifiers() && event->button() == Qt::LeftButton && G::mode == "Loupe") {
        QString src = "IconView::mouseReleaseEvent";

        /* Capture the percent coordinates of the mouse click within the thumbnail
        so that the loupe viewport full scale image can be panned to the same point.
        */
        if (dm->currentSfIdx.isValid()) {
            QRect iconRect;

            /* The cached rectangle defines the thumbnail coordinates inside the
             black border in the cell */
            QRect *cachedRect = iconViewDelegate->thumbRectCache.object(sfRow);
            if (cachedRect) {
                iconRect = *cachedRect;
                QPoint iconPt = event->pos() - iconRect.topLeft();
                // normalize coordinates
                xPct = iconPt.x() * 1.0 / iconRect.width();
                yPct = iconPt.y() * 1.0 / iconRect.height();
                /* debug
                qDebug() << "IconView::mouseReleaseEvent"
                         << "\n currentIndex =" << currentIndex()
                         << "\n iconRect     =" << iconRect
                         << "\n mousePt      =" << event->pos()
                         << "\n iconPt       =" << iconPt
                         << "\n xPct         =" << xPct
                         << "\n yPct         =" << yPct;
                //*/
                if (xPct >= 0 && xPct <= 1 && yPct >= 0 && yPct <=1) {
                    // signal ImageView
                    emit thumbClick(xPct, yPct);
                }
            }
        }
    }

    // focus point inference training
    if (G::isTraining && G::mode == "Grid" && !event->modifiers() && event->button() == Qt::LeftButton) {
        // Capture the normalized coordinates of the mouse click within the thumbnail
        // to provide the focus point coordinates to train a focus detection ML model.
        if (dm->currentSfIdx.isValid()) {
            QRect iconRect =  dm->currentSfIdx.data(G::IconRectRole).toRect();
            QPoint iconPt = event->pos() - iconRect.topLeft();
            float x = iconPt.x() * 1.0 / iconRect.width();
            float y = iconPt.y() * 1.0 / iconRect.height();
            if (x >= 0 && x <= 1 && y >= 0 && y <=1) {
                QVariant var = dm->currentSfIdx.data(Qt::DecorationRole);
                QIcon icon = var.value<QIcon>();
                QPixmap pm = icon.pixmap(icon.actualSize(QSize(256, 256)));
                // QImage image = im.value<QImage>();
                QImage image = pm.toImage();
                // /* debug
                qDebug() << "IconView::mouseReleaseEvent"
                         << "\n currentIndex =" << currentIndex()
                         << "\n iconRect     =" << iconRect
                         << "\n mousePt      =" << event->pos()
                         << "\n iconPt       =" << iconPt
                         << "\n x            =" << x
                         << "\n y            =" << y
                         << "\n image.width  =" << image.width()
                         << "\n image.height =" << image.height()
                         << "\n dm->currentSfIdx =" << dm->currentSfIdx
                    ;
                //*/
                // signal focusPointTrainer
                emit focusClick(image, x, y);
            }
        }
    }

    isLeftMouseBtnPressed = false;
    isMouseDrag = false;
}

void IconView::mouseDoubleClickEvent(QMouseEvent *event)
{
/*
    Show the image in loupe view.  Scroll the thumbView or gridView to position at
    center.
*/
    if (G::isLogger || G::isFlowLogger) {
        QString row = "row = " + QString::number(indexAt(event->pos()).row()) + " ";
        G::log("IconView::mouseDoubleClickEvent", row + objectName());
    }
    /*
    qDebug() << "IconView::mouseDoubleClickEvent"
             << event
             << "btn =" << event->button()
             << "modifiers =" << event->modifiers()
             << "G::mode =" << G::mode
                ; //*/


    // required to rapidly toggle ctrl click select/deselect without a delay
    if (event->modifiers() & Qt::ControlModifier) {
        /*
        qDebug() << "IconView::mouseDoubleClickEvent ControlModifier"
                 << event
                 << "btn =" << event->button()
                 << "modifiers =" << event->modifiers()
                 << "G::mode =" << G::mode
            ; //*/
        QListView::mouseDoubleClickEvent(event);
        return;
    }

    /* In the Map module a double-click opens the image in Browse Loupe, the way a
       double-click on a pin does: loupeDisplay alone would put up the loupe page while
       the workflow was still Map. */
    if (m2->inMapModule() && event->button() == Qt::LeftButton) {
        m2->requestView(MW::CvLoupe);
        return;
    }

    // show/play when not in loupe mode
    if (G::mode != "Loupe" && event->button() == Qt::LeftButton) {
        /*
        qDebug() << "IconView::mouseDoubleClickEvent mode != Loupe"
                 << event
                 << "btn =" << event->button()
                 << "modifiers =" << event->modifiers()
                 << "G::mode =" << G::mode
            ; //*/
        G::fileSelectionChangeSource = "IconMouseDoubleClick";
        m2->loupeDisplay("IconView::mouseDoubleClickEvent");
    }
}

void IconView::showLoupeRect(bool isVisible)
{
    if (isDebug || G::isLogger) G::log("IconView::showLoupeRect", objectName());

    iconViewDelegate->setVpRectVisibility(isVisible);
    refreshIcon(dm->currentSfIdx, "IconView::loupeRect");
}

void IconView::loupeRect(QSizeF vpSizeN, qreal vpA, QPointF vpCntrN, bool refresh)
{
/*
    Documentation: see FOCUS PREDICTOR at top of mainwindow.cpp
*/
    if (isDebug || G::isLogger)
        G::log("IconView::loupeRect", objectName());

    iconViewDelegate->setVpRectVisibility(true);
    iconViewDelegate->setNormVpRect(vpSizeN, vpA, vpCntrN);
    if (refresh) refreshIcon(dm->currentSfIdx, "IconView::loupeRect");
}

void IconView::zoomCursor(const QModelIndex &idx, QString src, bool forceUpdate, QPoint mousePos)
{
/*
    Turns the cursor into a frame showing the cropped ImageView zoom window in the
    thumbnail. This is handy for the user to see where a click on thumbnail to
    instantly pan to the same spot in the imageView zoomed window.

    This is predicated on the zoom > zoomFit and the mouse position pointing to a
    valid thumbnail.

    - This function is called from MW::eventFilter when there is mouse movement in
      the thumbView viewport.

    - It is called from MW::thumbHasScrolled as the mouse pointer might be on a
      different thumbnail after the thumbnails scroll.

`   - It is called from MW::thumbsEnlarge and MW::thumbsShrink.

    - It is called when there is a window resize MW::resizeEvent that will change
      the centralWidget geometry.



    i       - The source preview image (ImageView scene)
    vp      - ImageView viewport into scene (central widget)
    icon    - the thumbnail in the icon cell
    zc      - the zoom cursor box
    N       - normalized

*/
    QString srcFun = "IconView::zoomCursor";
    if (isDebug)
        G::log(srcFun, objectName() +
               " row " + QString::number(idx.row()));

    // Guards
    if (!idx.isValid()) return;
    if (G::stop) return;
    int sfRow = idx.row();
    if (m2->imageView->zoom <= m2->imageView->zoomFit) return;
    if (dm->sf->index(sfRow, G::VideoColumn).data().toBool()) return;
    if (!showZoomFrame) return;
    if (G::isEmbellish) return;
    if (G::isInitializing) return;

    // preview scene dimensions
    qreal iW = dm->sf->index(idx.row(), G::WidthOrigPreviewColumn).data().toReal();
    qreal iH = dm->sf->index(idx.row(), G::HeightOrigPreviewColumn).data().toReal();
    qreal iA = dm->sf->index(idx.row(), G::AspectRatioColumn).data().toReal();
    // swap width / height if portrait
    if (iA < 1) {
        qSwap(iW, iH);
    }

    // viewport
    QSize vpSize = m2->imageView->viewportInScene();
    /* Null when the ImageView has no laid-out viewport to map (see viewportInScene):
       there is no zoom rectangle to draw, and the divisions below would be by zero. */
    if (vpSize.isEmpty()) return;
    int vpW = vpSize.width();
    int vpH = vpSize.height();

    // normalized viewport
    qreal vpWN = static_cast<qreal>(vpW) / iW;
    qreal vpHN = static_cast<qreal>(vpH) / iH;
    // qreal vpA = static_cast<qreal>(vpW) / vpH;

    // thumbnail excluding any black border (t)
    QRect *thumbRect = iconViewDelegate->thumbRectCache.object(sfRow);
    /* Cache miss: the cell has not been painted yet (e.g. selecting another file at
       >fit zoom scrolls this row into view before its delegate paints and caches the
       rect). object() then returns null -- guard it like the sibling call ~line 1640. */
    if (!thumbRect) return;
    int tW = thumbRect->width();
    int tH = thumbRect->height();

    // zoom cursor size
    int w = qRound(vpWN * tW);
    int h = qRound(vpHN * tH);

    // if zoom cursor larger than thumbRect then do not show
    if (w > tW && h > tH) return;

    /*
    qDebug().noquote()
      << srcFun.leftJustified(40)
      << "sfRow =" << idx.row()
      << "iW =" << iW
      << "iH =" << iH
      << "vpW =" << vpW
      << "vpH =" << vpH
      << "vpWN =" << vpWN
      << "vpHN =" << vpHN
      << "tW =" << tW
      << "tH =" << tH
      << "iA =" << static_cast<qreal>(iW) / iH
      // << "vpA =" << vpA
      << "tA =" << tA
      << "w =" << w
      << "h =" << h
      << "thumbRect =" << *thumbRect
      ; //*/

    float scale = 1.0f;     // non-mac platforms have no cursor magnification
    #ifdef Q_OS_MAC
        scale = Mac::getMouseCursorMagnification();
        if (scale < 0.001) scale = 1.0;
    #endif
    w /= scale;
    h /= scale;

    // make room for white/black border
    int pw = 1;                             // pen width
    w += (pw * 6);                          // 2 pens + 2 sides + 2 gaps
    h += (pw * 6);

    QPointF cntr(w / 2.0, h / 2.0);

    // Create the clipping rectangle in pixmap-local coordinates
    QRectF clipRect;
    clipRect.setLeft(   (thumbRect->left()   - mousePos.x()) / scale + cntr.x() );
    clipRect.setTop(    (thumbRect->top()    - mousePos.y()) / scale + cntr.y() );
    clipRect.setRight(  (thumbRect->right()  - mousePos.x()) / scale + cntr.x() );
    clipRect.setBottom( (thumbRect->bottom() - mousePos.y()) / scale + cntr.y() );

    QPixmap frame(w, h);
    frame.fill(Qt::transparent);

    QPen oPen, iPen;
    oPen.setWidth(pw);
    iPen.setWidth(pw);
    oPen.setColor(Qt::white);
    iPen.setColor(Qt::black);

    QPainter p(&frame);
    p.setRenderHint(QPainter::Antialiasing, false); // Keep lines crisp
    p.setClipping(true);
    p.setClipRect(clipRect);

    // --- Draw Borders ---
    QRect oBorder(0, 0, w, h);            // outer border
    p.setPen(oPen);
    p.drawRect(oBorder.adjusted(1, 1, -1, -1));
    p.setPen(iPen);
    p.drawRect(oBorder.adjusted(2, 2, -2, -2));

    // --- Draw Crosshair ---
    int midX = w / 2;
    int midY = h / 2;
    int chLen = 8;
    int limit = qMin(w, h);
    if (chLen * 2 > limit) chLen = limit / 2;

    // Draw White horizontal and vertical base
    p.setPen(oPen);
    p.drawLine(midX - chLen, midY, midX + chLen, midY);
    p.drawLine(midX, midY - chLen, midX, midY + chLen);

    // Draw Black center lines to create the "sandwich" effect matching the border
    p.setPen(iPen);
    int p2 = pw * 2;
    p.drawLine(midX - chLen + p2, midY, midX + chLen - p2, midY);
    p.drawLine(midX, midY - chLen + p2, midX, midY + chLen - p2);

    setCursor(QCursor(frame));
}

#ifndef Q_OS_MAC
namespace {
/*  Drag cursor art for a Copy-only drag (Windows/Linux, see startDrag), drawn to each
    platform's convention so a move over a Winnow folder does not show "copy".

    WINDOWS (Explorer): white arrow, black outline. Move is the bare arrow; copy adds a
    small white box with a black "+" below-right. Both are drawn because the system's
    own cursor cannot be put back mid-drag: GiveFeedback rebuilds only when a custom
    cursor's cache key is non-zero and changed, so clearing it leaves the last custom
    one showing.

    LINUX: only the move arrow is drawn (black, white outline, as Adwaita and Breeze).
    Copy clears the custom cursor (setDragCursor with a null pixmap), and
    QBasicDrag::updateCursor falls back to the theme's own Qt::DragCopyCursor.

    WHERE THE TIP GOES differs. Windows (createCursors) pastes the pixmap's top-left at
    the pointer, in physical pixels, ignoring its device pixel ratio. xcb wraps it in
    QCursor(pixmap), whose hotspot is the CENTRE and which honours the ratio. */
QPixmap dragCursorPixmap(bool copy, qreal dpr)
{
    const int s = 32;
#ifdef Q_OS_WIN
    QPixmap pix(QSize(s, s) * dpr);         // physical pixels, ratio 1
    pix.fill(Qt::transparent);
    QPainter p(&pix);
    p.scale(dpr, dpr);
    const QColor fill = Qt::white, edge = Qt::black;
#else
    Q_UNUSED(copy)                          // Linux copy uses the theme cursor
    QPixmap pix(QSize(2 * s, 2 * s) * dpr); // the tip at the centre
    pix.setDevicePixelRatio(dpr);
    pix.fill(Qt::transparent);
    QPainter p(&pix);
    p.translate(s, s);
    const QColor fill = Qt::black, edge = Qt::white;
#endif
    p.setRenderHint(QPainter::Antialiasing);
    const QPolygonF arrow({{1, 1}, {1, 18}, {5.5, 14}, {8.5, 20.5}, {11, 19.5},
                           {8.2, 13}, {14, 13}});
    p.setPen(QPen(edge, 1.2));
    p.setBrush(fill);
    p.drawPolygon(arrow);
#ifdef Q_OS_WIN
    if (copy) {
        p.setRenderHint(QPainter::Antialiasing, false);
        const QRect box(14, 18, 10, 10);
        p.setPen(QPen(Qt::black, 1));
        p.setBrush(Qt::white);
        p.drawRect(box);
        const QPoint c = box.center() + QPoint(1, 1);
        p.drawLine(c.x() - 3, c.y(), c.x() + 3, c.y());
        p.drawLine(c.x(), c.y() - 3, c.x(), c.y() + 3);
    }
#endif
    return pix;
}
}  // namespace
#endif

namespace {
/*  Application event filter for the drag status (IconView::startDrag): every DragEnter
    and DragMove a Winnow widget is sent reports the modifiers, and the pointer is then
    over Winnow. It never consumes the event. */
class DragEventWatch : public QObject
{
public:
    explicit DragEventWatch(std::function<void(Qt::KeyboardModifiers)> onDrag)
        : onDrag(std::move(onDrag)) {}
protected:
    bool eventFilter(QObject *obj, QEvent *event) override
    {
        if (event->type() == QEvent::DragEnter || event->type() == QEvent::DragMove)
            onDrag(static_cast<QDragMoveEvent *>(event)->modifiers());
        return QObject::eventFilter(obj, event);
    }
private:
    std::function<void(Qt::KeyboardModifiers)> onDrag;
};

/*  The Winnow window under global point pos, for the drag status: a visible, real window
    (the main window, a floating dock, a dialog) whose frame holds the point. Not
    QApplication::topLevelAt, which also answers for tool tips, popups and frameless
    overlays that are "visible" without being anything the user would call a window,
    so the status could keep saying "Moving" over Finder. */
QWidget *winnowWindowAt(const QPoint &pos)
{
    for (QWidget *w : QApplication::topLevelWidgets()) {
        if (!w->isVisible() || w->isMinimized()) continue;
        const Qt::WindowType t = w->windowType();
        if (t == Qt::ToolTip || t == Qt::Popup || t == Qt::SplashScreen) continue;
        if (w->testAttribute(Qt::WA_TransparentForMouseEvents)) continue;
        if (w->windowOpacity() <= 0.0) continue;
        if (w->frameGeometry().contains(pos)) return w;
    }
    return nullptr;
}
}  // namespace

void IconView::startDrag(Qt::DropActions)
{
/*
    Drag and drop thumbs to another program or folder in FSTree.
*/
    if (isDebug) G::log("IconView::startDrag", objectName());
    // qDebug() << "IconView::startDrag" << objectName();

    isMouseDrag = false;

    /* DRAG WHAT IS UNDER THE MOUSE. Selection is applied on mouse RELEASE, so a drag that
       starts on an unselected thumbnail would otherwise carry the PREVIOUS selection --
       a second thumb dropped on a collection reported "Already in", and a drop on a
       folder moved the wrong files. Like the Finder, the pressed thumb becomes the
       selection first. */
    const QModelIndex pressIdx = indexAt(mousePressPos);
    if (pressIdx.isValid() && !selectionModel()->isRowSelected(pressIdx.row())) {
        /* A frozen selection (Compare) cannot become the pressed thumb, and dragging the
           selection instead would carry files the user did not press. */
        if (m2->sel->isFrozen()) return;
        m2->sel->select(pressIdx, Qt::NoModifier, "IconView::startDrag");
    }

    QModelIndexList selection = RowSelection::Rows(selectionModel());
    if (selection.isEmpty()) {
        QString msg = "Empty selection.";
        G::issue("Warning", msg, "IconView::startDrag");
        return;
    }

    /* SIDECARS LEAVE WINNOW ONLY WITH SHIFT, held as the drag starts: the url list is
       fixed then (macOS writes it to the drag pasteboard), so it cannot be added
       mid-drag. Winnow's own file targets carry each image's sidecars themselves
       through FileOps, so inside Winnow they always travel. */
    const bool withSidecars =
        QGuiApplication::queryKeyboardModifiers() & Qt::ShiftModifier;

    QList<QUrl> urls;
    QList<QString>paths;
    QStringList rowKeys;                    // G::KeyRole: a version is its own key
    QSet<QString> seenFiles;
    for (int i = 0; i < selection.count(); ++i) {
        rowKeys << selection.at(i).data(G::KeyRole).toString();
        QString fPath = selection.at(i).data(G::SourcePathRole).toString();
        /* a version (virtual copy) is its source file: hand each file over once */
        if (seenFiles.contains(fPath)) continue;
        seenFiles.insert(fPath);
        urls << QUrl::fromLocalFile(fPath);
        paths << fPath;
        /* FileOps::companions finds .txt sidecars and case variants (.XMP) */
        if (!withSidecars) continue;
        foreach (const QString &c, FileOps::companions(fPath))
            urls << QUrl::fromLocalFile(c);
    }

    QDrag *drag = new QDrag(this);
    QMimeData *mimeData = new QMimeData;

    mimeData->setUrls(urls);
    mimeData->setData(DragIntent::kIntentMime, QByteArray("1"));
    /*  THE ROWS, not just the files. The URLs name each file once, so a version dragged
        without its master reads as the master. A Winnow target that cares (the Filters
        folder drop says the move takes every version) reads this; others ignore it. */
    mimeData->setData(VersionKey::kRowKeysMime, rowKeys.join('\n').toUtf8());
    drag->setMimeData(mimeData);

    //  Fancy drag cursor
    int w = 96;
    int h = 80;

    int w2 = w/2;
    int h2 = h/2;
    int pw = 2;
    QPixmap pix;
    if (selection.count() > 1) {
        pix = QPixmap(w, h);
        pix.fill(Qt::transparent);
        QPainter painter(&pix);
        painter.setBrush(Qt::NoBrush);
        if (pw) painter.setPen(QPen(QColor(255,255,255,128), pw));
        int x = 0, y = 0, xMax = 0, yMax = 0;
        for (int i = 0; i < qMin(5, selection.count()); ++i) {
            /*  Through data(), not dm->item(...)->icon(): thumbnails live in
                the path-keyed icon store now (Datamodel/iconstore.h) and the
                QStandardItem's own icon is always null. */
            QPixmap pix = qvariant_cast<QIcon>(
                dm->index(selection.at(i).row(), 0)
                    .data(Qt::DecorationRole)).pixmap(w2);
            pix.scaled(w2, h2);
            if (i == 4) {
                x = (xMax - pix.width()) / 2;
                y = (yMax - pix.height()) / 2;
            }
            painter.drawPixmap(x, y, pix);
            xMax = qMax(xMax, qMin(w, x + pix.width()));
            yMax = qMax(yMax, qMin(h, y + pix.height()));
            if (pw) painter.drawRect(x + 1, y + 1, qMin(w-pw, pix.width() - pw), qMin(h-pw, pix.height() - pw));
            x = !(x == y) * w * 0.44;
            y = !y * h * 0.36;
        }
        painter.end();
        pix = pix.copy(0, 0, xMax, yMax);
        drag->setPixmap(pix);
    } else {
        pix = qvariant_cast<QIcon>(
            dm->index(selection.at(0).row(), 0)
                .data(Qt::DecorationRole)).pixmap(w);
        drag->setPixmap(pix);
    }

    /*
        ONLY WHAT A WINNOW TARGET SAYS IT MOVED IS DELETED (Utilities/dragintent.h).

        History. The drag once offered MoveAction alone and deleted the files whenever
        exec() returned anything but IgnoreAction: accepting a move-only drag says "the
        files are mine now", so the Keywords dock, which accepts image drops to TAG them,
        trashed six files before anyone connected the two. It then offered Copy+Move and
        trashed every dragged original when exec() returned MoveAction. That still
        trashed originals the target had skipped as already in the destination, and when
        Finder took the Move it moved the image and Winnow trashed its sidecars.

        Now no other application can move: on macOS the mask hook narrows the outside
        offer to Copy (Mac::installDragMaskHook), elsewhere the drag offers Copy alone.
        FSTree and BookMarks decide a move themselves (DragIntent::isMove), copy, and
        report the sources whose copy succeeded; only those are trashed here.
    */
#ifdef Q_OS_MAC
    DragIntent::nativeMove = Mac::installDragMaskHook();
#else
    DragIntent::nativeMove = false;
#endif
    const Qt::DropActions offered = DragIntent::nativeMove
        ? (Qt::CopyAction | Qt::MoveAction) : Qt::DropActions(Qt::CopyAction);
    const Qt::DropAction proposed = DragIntent::nativeMove
        ? Qt::MoveAction : Qt::CopyAction;

    /*  LIVE FEEDBACK. The status bar shows what a drop here would do and (off macOS) the
        drag cursor swaps between move and copy, since a Copy-only drag would otherwise
        show "copy" over a Winnow folder that moves.

        THREE SOURCES, because a QTimer is not dependable during a macOS drag (no ticks
        over a Winnow window, measured 2026-11-20; see Mac::setDragMovedHandler).
        - macOS: AppKit reports every pointer move to the drag source, inside Winnow
          and out (Mac::setDragMovedHandler), and tick decides by where the pointer is
          (winnowWindowAt).
        - Every platform: Winnow widgets under the pointer are sent DragEnter/DragMove
          on each move and each modifier change, so an application event filter
          catches Option pressed or released without moving.
        - Windows/Linux: the 100 ms timer runs tick too; their drag loops pump timers.
        The message is painted at once (MW::setDragStatus), not queued. */
    const int n = paths.size();
    const QString imgs = QString::number(n) + (n == 1 ? " image" : " images");
    QString lastMsg;
#ifndef Q_OS_MAC
    int lastLook = -1;                      // 0 = move cursor, 1 = copy cursor
    const qreal dpr = devicePixelRatioF();
#endif
    auto show = [&](bool inside, bool alt) {
        const bool move = inside && !alt;
        QString msg;
        if (inside) msg = (move ? "Moving " : "Copying ") + imgs + " and sidecars";
        else if (withSidecars) msg = "Copying " + imgs + " and sidecars";
        else msg = "Copying " + imgs +
                   " (start the drag with Shift to include sidecars)";
        if (msg != lastMsg) {
            lastMsg = msg;
            m2->setDragStatus(msg);
        }
#ifndef Q_OS_MAC
        // macOS draws its own cursors and badges (count, green "+") from the action
        if (!DragIntent::nativeMove && lastLook != !move) {
            lastLook = !move;
#ifdef Q_OS_WIN
            drag->setDragCursor(dragCursorPixmap(!move, dpr), Qt::CopyAction);
#else
            drag->setDragCursor(move ? dragCursorPixmap(false, dpr) : QPixmap(),
                                Qt::CopyAction);
#endif
        }
#endif
    };
    auto tick = [&] {
        show(winnowWindowAt(QCursor::pos()) != nullptr,
             QGuiApplication::queryKeyboardModifiers() & Qt::AltModifier);
    };
    DragEventWatch watch([&](Qt::KeyboardModifiers mods) {
        show(true, mods & Qt::AltModifier);
    });
    qApp->installEventFilter(&watch);
    QTimer feedback;
    feedback.setInterval(100);
    connect(&feedback, &QTimer::timeout, this, tick);
    tick();
    feedback.start();

    DragIntent::takeMoved();                // nothing left over from an earlier drag
#ifdef Q_OS_MAC
    Mac::setDragOutsideCopyOnly(true);
    Mac::setDragMovedHandler(tick);         // every pointer move, inside and out
#endif
    DragIntent::thumbDragActive = true;
    drag->exec(offered, proposed);
    DragIntent::thumbDragActive = false;
#ifdef Q_OS_MAC
    Mac::setDragMovedHandler(nullptr);
    Mac::setDragOutsideCopyOnly(false);
#endif
    feedback.stop();
    qApp->removeEventFilter(&watch);
    m2->setDragStatus(QString());

    const QStringList moved = DragIntent::takeMoved();
    if (!moved.isEmpty()) m2->deleteFiles(moved);
}

void IconView::dragEnterEvent(QDragEnterEvent *event)
{
    if (event->source() == this) {
        event->setDropAction(Qt::IgnoreAction);
        event->accept();  // Cleanly terminate, don't let it float
        return;
    }
    event->acceptProposedAction();  // Or accept if you're being selective
}

void IconView::dropEvent(QDropEvent *event)
{
    qDebug() << "IconView::dropEvent";

    if (event->source() == this) {
        event->setDropAction(Qt::IgnoreAction);
        event->accept();  // Cleanly terminate, don't let it float
        return;
    }
    else {
        QListView::dropEvent(event);
    }
}

void IconView::selectionChanged(const QItemSelection &selected,
                                const QItemSelection &deselected)
{
/*
    QListView::selectionChanged and ::currentChanged (Qt 6.11) do two things: post a
    per-item accessibility event (SelectionAdd/SelectionRemove/Focus) addressed to a
    numbered child, then chain to QAbstractItemView. On macOS main.cpp gives this view a
    plain list interface with NO children (winnowItemViewAccessible -- the table
    interface rebuilt the Cocoa element array for every row on every model change), so
    those events name a child that does not exist: Qt warns "Cannot create accessible
    child interface" / "Invalid child in QAccessibleEvent" and Cocoa "invalid element",
    on every selection. Calling QAbstractItemView directly skips only the events.
    Recheck against QListView when Qt is upgraded.
*/
#ifdef Q_OS_MAC
    QAbstractItemView::selectionChanged(selected, deselected);
#else
    QListView::selectionChanged(selected, deselected);
#endif
}

void IconView::currentChanged(const QModelIndex &current, const QModelIndex &previous)
{
    // See selectionChanged.
#ifdef Q_OS_MAC
    QAbstractItemView::currentChanged(current, previous);
#else
    QListView::currentChanged(current, previous);
#endif
}
