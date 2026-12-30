#ifndef THUMBVIEW_H
#define THUMBVIEW_H

#include <QtWidgets>
#include "Datamodel/datamodel.h"
#include "iconviewdelegate.h"
#include <math.h>

class IconView : public QListView
{
    Q_OBJECT

public:
    IconView(QWidget *parent, DataModel *dm, QString objName);

    /*  The image in the top-left cell, so a filter change can keep the view where it was
        (see MW::filterChange). holdTopAnchor scrolls only if that image moved, and
        returns false when the filter hid it -- the caller then decides where to go. */
    /*  EXACT (a version or stack group opened or closed, MW::groupToggleKey): the anchor
        is the group's own cell when it is on screen -- it stays visible either way --
        held at the very pixel it was at, so the view does not move at all. Otherwise
        the top-left cell, also to the pixel. */
    struct TopAnchor { QString key; QPoint pos; bool exact = false; };
    TopAnchor topAnchor(const QString &preferKey = QString());
    bool holdTopAnchor(const TopAnchor &anchor);

    // Icon (Thumbnail) parameters
    int iconWidth;
    int iconHeight;
    // reference width rejustify() uses to keep close to the assigned thumb size
    int assignedIconWidth;
    int labelFontSize = 13;
    bool showIconLabels;
    QString labelChoice;
    bool showZoomFrame;
    int badgeSize;
    int iconNumberSize;
    QSize cellSize;
    int preferredThumbDockHeight;

    int firstVisibleCell;
    int midVisibleCell;
    int prevMidVisibleCell;
    int lastVisibleCell;
    double visibleCellCount;            // same as cellsPerVP

    // Viewport / page cell counts
    double cellsPerRow;                 // includes partly visible cells
    int cellsPerPageRow;                // whole cells per row
    double rowsPerVP;                   // includes partly visible cells
    int rowsPerPage;                    // whole rows only
    int cellsPerVP;                     // includes partly visible cells
    int cellsPerPage;                   // whole cells only

    bool isFirstCellPartial;
    bool isLastCellPartial;

    bool thumbSplitDrag = false;

    bool mouseOverThumbView = false;    // for zoomCursor in MW::eventFilter
    bool isMouseModifier = false;       // for zoomCursor in MW::eventFilter

    QModelIndex prevIdx;                // for zoomCursor
    double bestAspectRatio;

    bool resizeJustDone = false;        // set in resize, use in mousereleaseEvent

    enum JustifyAction {
        Shrink = 1,
        Enlarge = -1
    };

    int updateMidVisibleCell(QString src);
    void updateVisible(QString src);
    void zoomCursor(const QModelIndex &idx,
                    QString src,
                    bool forceUpdate = false,
                    QPoint mousePos = QPoint(-1, -1));

    IconViewDelegate *iconViewDelegate;
    QString diagnostics();

    QSize getMaxCellSize();
    QSize getCellSize();
    void setThumbParameters();

public slots:
    void updateView();
    void repaintView();
    int scrollPosition();
    void scrollDown(int);
    void scrollUp(int);
    void scrollPageDown(int);
    void scrollPageUp(int);
    void scrollToRow(int row, QString source);
    void centerOnRow(int row, const QString &source);
    void scrollToCurrent(QString source = "");
    void ensureRowVisible(int row, QString source = "");
    void setThumbSize();
    void thumbsEnlarge();
    void thumbsShrink();
    int justifyMargin();
    void justify(JustifyAction action);
    void rejustify(/*int prevMidVisibleCell*/);
    /*  A resize's deferred rejustify is still to come: it re-centers on the row that was
        in the middle BEFORE the resize, so a scroll made now would be undone. */
    bool isRejustifyPending() const { return rejustifyTimer.isActive(); }
    /* Thumbnail size as discrete steps (Views/thumbsizesteps.h): thumbs per row when
       wrapping, the 1.1x ladder in the filmstrip. Step 0 is the smallest. [ ] and the
       status bar slider both go through setSizeStep, so they cannot disagree. */
    int sizeStepCount();
    int sizeStep();
    void setSizeStep(int step, QString src);
    QString sizeStepText();
    void beginSizeDrag();
    void endSizeDrag();
    void thumbsFitTopOrBottom(QString src = "");
    void updateThumbRectRole(const QModelIndex index, QRect iconRect);

    QModelIndex upIndex(int fromIndex);
    QModelIndex downIndex(int fromCell);
    QModelIndex pageUpIndex(int fromRow);
    QModelIndex pageDownIndex(int fromRow);

    bool isCellVisible(int row);
    void refreshIcon(QModelIndex idx, QString src);
    void refreshIcons(QString src);
    void forceFullRefresh(QString src);
    void setThumbParameters(int _thumbWidth, int _thumbHeight,
                            int _labelFontSize, bool _showThumbLabels,
                            int _badgeSize, int _iconNumberSize);

    void sortThumbs(int sortColumn, bool isReverse);
    void loupeRect(QSizeF vpSizeN, qreal vpA, QPointF vpCntrN, bool refresh);
    void showLoupeRect(bool isVisible);

private slots:
    void wheelStopped();
    void applyKineticScroll();
    void applyClickScroll();

protected:
    void startDrag(Qt::DropActions) override;
    void dragEnterEvent(QDragEnterEvent *event) override;
    void dropEvent(QDropEvent *event) override;
    void wheelEvent(QWheelEvent *event) override;
    bool event(QEvent *event) override;
    void showEvent(QShowEvent *event) override;
    void keyPressEvent(QKeyEvent *event) override;
    void mousePressEvent(QMouseEvent *event) override;
    void mouseMoveEvent(QMouseEvent *event) override;
    void mouseReleaseEvent(QMouseEvent *event) override;
    void mouseDoubleClickEvent(QMouseEvent *event) override;
    void resizeEvent(QResizeEvent*) override;
    void enterEvent(QEnterEvent *event) override;
    void leaveEvent(QEvent *event) override;
    void setVersionsBadgeHover(const QString &key);
    void setStackBadgeHover(const QString &key);
    void paintEvent(QPaintEvent *event) override;
    bool viewportEvent(QEvent *event) override;

    // void scrollContentsBy(int dx, int dy) override;

protected slots:
    /*  macOS: skip QListView/QTableView's per-item accessibility events -- see the
        .cpp. Everything else they do is QAbstractItemView's, which is still called. */
    void selectionChanged(const QItemSelection &selected,
                          const QItemSelection &deselected) override;
    void currentChanged(const QModelIndex &current,
                        const QModelIndex &previous) override;

signals:
    void setValSf(int sfRow, int sfCol, QVariant value, int instance, QString src,
                    int role = Qt::EditRole);
    void thumbClick(float xPct, float yPct);          // used in ThumbView::mouseReleaseEvent
    void focusClick(QImage image, float x, float y);  // used in ThumbView::mouseReleaseEvent
    // void displayLoupe(const QString src);
    void displayVideo();
    void updateThumbDockHeight();
    void thumbSizeChanged();       // after any change to the cell size or view width

private:
    DataModel *dm;

    QList<int> dragQueue;
    QPoint mousePressPos;
    int dragDistance = 0;

    Qt::KeyboardModifiers modifiers;
    float xPct;
    float yPct;

    bool isLeftMouseBtnPressed;
    // bool justMouseDoubleClicked = false;
    bool isMouseDrag;
    /*  A press on the stacks badge opened its flyout (modal): the release that follows
        must not re-select the clicked image alone. */
    bool ignoreNextRelease = false;
    bool wheelSpinningOnEntry;
    QTimer wheelTimer;

    QRect cursorRect;
    // QRect iconRect;
    QLabel *zoomFrame;

    // used during gridView resize to keep close to beginning thumb size
    bool skipResize;

    /*  A window resize is a BURST of resizeEvents (a maximize animates through ~10
        widths).  See IconView::resizeEvent: one restartable timer per view for the
        rejustify that follows, the row to hold in place captured at the burst's first
        event, and the previous width per view (it was a static shared by thumbView and
        gridView). */
    QTimer rejustifyTimer;
    int resizeAnchorRow = -1;
    bool resizeAnchorAtTop = false;
    /*  A slider drag fires many size steps. The row to hold in place is captured once
        when the drag starts (beginSizeDrag), as resizeEvent does for a window resize,
        so it cannot drift step by step. -1 = no drag. */
    int sizeDragAnchorRow = -1;
    bool sizeDragAnchorAtTop = false;
    int justifyRowWidth();
    void sizeAnchor(int &row, bool &atTop);
    void applyTpr(int tpr, QString src);
    void applyFilmstripSize(int longSide, QString src);
    int prevResizeWidth = 0;

    // used when invert selection
    bool selectionInverted = false;
    QModelIndex newCurrentIndex;

    // Custom kinetic scrolling
    QTimer kineticScrollTimer;
    qreal kineticVelocityX = 0;
    qreal kineticVelocityY = 0;

    // NEW: Track PEAK speed before liftoff
    qreal peakVelocityX = 0;
    qreal peakVelocityY = 0;
    QElapsedTimer swipeRestTimer;

    // 0.99 provides a long glide. (0.995 is massive)
    qreal kineticFriction = 0.99;

    qreal scrollAccumulatorX = 0;
    qreal scrollAccumulatorY = 0;

    /* Discrete ("click mode") mouse wheel scrolling.  See IconView::wheelClickScroll.
       clickPending* is the distance still to travel, in the same sense as the wheel
       delta (positive = scroll back/up, so the scrollbar value decreases). */
    QTimer clickScrollTimer;
    qreal clickPendingX = 0;
    qreal clickPendingY = 0;
    qreal clickAccumulatorX = 0;
    qreal clickAccumulatorY = 0;
    qreal clickEase = 0.25;         // set per click from clickScrollRestMs

    void wheelClickScroll(QWheelEvent *event);
    qreal wheelSensitivityT();
    qreal clickScrollPixels(bool horizontal);
    qreal clickScrollRestMs();
    qreal clickScrollEase(qreal distance);
    qreal scrollInProgress(bool horizontal);
    void stopScrolling();

    bool isDebug = false;     // set true/false in constructor
};


#endif // THUMBVIEW_H
