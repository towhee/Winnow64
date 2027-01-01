#ifndef THUMBVIEWDELEGATE_H
#define THUMBVIEWDELEGATE_H

#include <QtGui>
#include <QtWidgets>
#include <QStyleOptionViewItem>
#include <QSvgRenderer>
#include <QFont>
#include "Datamodel/datamodel.h"
#include "Cache/cachedata.h"
#include "Utilities/utilities.h"

class IconViewDelegate : public QStyledItemDelegate
{
    Q_OBJECT

public:
    /*  VERSIONS (virtual copies) badge, top-right of the thumbnail: a master's count
        with an expand arrow (click toggles the group, IconView::mousePressEvent), or a
        version's name tag. Empty text = no badge. sfIdx is a proxy index. */
    QString versionBadgeText(const QModelIndex &sfIdx) const;
    QRect versionBadgeRect(const QRect &optionRect, const QString &text) const;
    bool versionsBadgeHit(const QModelIndex &sfIdx, const QRect &optionRect,
                          const QPoint &pos) const;
    /*  The master whose versions badge the mouse is over (row key, "" for none), set by
        IconView::mouseMoveEvent. paint() outlines that badge like a button so it reads
        as clickable. */
    void setHoverVersionsBadgeKey(const QString &key) { hoverVersionsBadgeKey = key; }
    QString hoverVersionsBadge() const { return hoverVersionsBadgeKey; }
    /*  The STACKS badge is a button too (bottom right, on every member of a stack): a
        click opens the stack's flyout menu (MW::showStackBadgeMenu). Hit area and hover
        outline as the versions badge; the hover key is the row key. */
    bool stackBadgeHit(const QModelIndex &sfIdx, const QRect &optionRect,
                       const QPoint &pos) const;
    QRect stackBadgeRect(const QModelIndex &sfIdx, const QRect &optionRect) const
    { return getSymbolRect("Stack", optionRect, sfIdx); }
    void setHoverStackBadgeKey(const QString &key) { hoverStackBadgeKey = key; }
    QString hoverStackBadge() const { return hoverStackBadgeKey; }
    // label and video text color (MW::setTextShade)
    void setTextColor(const QColor &c) { labelTextColor = c; videoTextColor = c; }
    /*  THE CURRENT IMAGE'S DUPLICATES GROUP (DuplicateInfo::group), 0 for none. Every
        image in it has its number badge inverted -- white, with the red or purple
        number -- so a duplicate's twins stand out from the other red badges. Set by
        MW::updateDuplicateTwins, which repaints the views. */
    void setDuplicateTwinGroup(int group) { duplicateTwinGroup = group; }
    int twinGroup() const { return duplicateTwinGroup; }
    IconViewDelegate(QObject *parent,
                     bool &isRatingBadgeVisible,
                     bool &isIconNumberVisible,
                     DataModel *dm,
                     QItemSelectionModel *selectionModel
                     );

    void paint(QPainter *painter, const QStyleOptionViewItem &option,
               const QModelIndex &index) const override;

    QSize sizeHint(const QStyleOptionViewItem &option,
                   const QModelIndex &index ) const override;

    void setThumbDimensions(int thumbWidth, int thumbHeight, int labelFontSize,
                            bool showThumbLabels, QString labelChoice,
                            int badgeSize, int iconNumberSize);

    QSize getCellSize();
    QSize getCellSize(QSize icon);
//    QSize getCellSizeFromAvailHeight(int availHeight);
    int getThumbHeightFromAvailHeight(int availHeight);
    int getThumbWidthFromCellWidth(int cellWidth);
    int getCellWidthFromThumbWidth(int width);
    int getCellHeightFromThumbHeight(int height);
    QPoint blackBorderOffset(const QModelIndex &sfIdx) const;
    void resetFirstLastVisible();
    void clearCacheItem(const QString &key) { iconCache.remove(key); }
    void clearAllCache() { iconCache.clear(); }
    QString diagnostics();

    /*  THE SCALED THUMBNAIL IS KEYED BY IMAGE (the row key, G::KeyRole), NOT BY PROXY ROW.
        It was keyed by row, so any reorder that did not also flush it -- a late metadata
        read moving a row under a dynamic sort or filter, a version row inserted -- left
        each cell painting the pixmap of the image that used to be at that position: the
        thumbnail said one image and a click on it loaded another. iconKey is the source
        QIcon's cacheKey, so an icon replaced under the same key re-renders on its own. */
    struct CachedIcon { QPixmap pm; qint64 iconKey = 0; };
    mutable QCache<QString, CachedIcon> iconCache;
    // The key is the model proxy row: geometry only, rewritten on every paint
    mutable QCache<int, QRect> thumbRectCache;  // thumb rect (w/o black border)
    int maxCacheSize = 10000;

    QModelIndex currentIndex;
    int currentRow = 0;
    /*  The same values resetFirstLastVisible() primes them with -- firstVisible is a
        MINIMUM being reduced, so its starting point has to be large, not zero. */
    mutable int firstVisible = 99999999;
    mutable int lastVisible = 0;
    mutable int midVisible = 0;
    mutable QRect missingIconRect;          // cell coordinates
    mutable QRect lockRect;                 // cell coordinates
    mutable QRect stackRect;                // relative to itemRect.topLeft()
    /*  THE STACK RAIL (Metadata/stacks.h): a bar in the cell's bottom padding, below
        the frame, joining the cells of one stack. It runs to the cell's edge on a side
        whose neighbor (in proxy order) is in the same stack -- so neighbors' rails meet
        across the gutter -- and ends in a rounded cap inset from the frame otherwise.
        Outside the frame, so it never touches selection, label, pick or reject.
        cellRect is option.rect. */
    QRect stackRailRect(const QRect &cellRect, bool joinPrev, bool joinNext) const;
    /*  The neighbors of proxy row sfRow that share its stack id (empty: none). */
    void stackNeighbors(const QModelIndex &index, const QString &railId,
                        bool &joinPrev, bool &joinNext) const;
    /*  The group a row's rail joins: its stack id, else "v:" + the master key for a
        master with versions or a version, else empty (no rail). */
    static QString railGroup(const QAbstractItemModel *m, int row);
    static constexpr int stackRailHt = 3;
    static constexpr int stackRailInset = 6;    // a cap's inset from the frame edge
    static constexpr int stackRailDash = 4;     // dash length, px
    static constexpr int stackRailGap = 3;      // gap between dashes, px
    static constexpr int stackRailEndDashes = 3;    // yellow dashes at each end
    mutable QRect combineRawJpgRect;        // cell coordinates

    const QRect r;

    // int itemSpacing;
    // QSize itemSize;

    int fPad = 0;
    int tPad = 0;
    int pad = 0;
    int pad2 = 0;
    int fPad2 = 0;
    int tPad2 = 0;

    QString tooltip;
    QString objName;
    bool isGrid = false;    // gridView (central widget): right-click shows the main menu

signals:

protected:
    bool helpEvent(QHelpEvent *event, QAbstractItemView *view,
                   const QStyleOptionViewItem &option, const QModelIndex &index);

public slots:
    void setNormVpRect(QSizeF vpSizeN, qreal vpA, QPointF vpCntr);
    void setVpRectVisibility(bool isVisible);

private:
    DataModel *dm;
    QItemSelectionModel *selectionModel;

    QRect getSymbolRect(const QString &symbol, const QRect &optionRect,
                        const QModelIndex &index) const;
    // QPoint blackBorderOffset(const QModelIndex &sfIdx) const;

    bool &isRatingBadgeVisible;
    bool &isIconNumberVisible;
    bool delegateShowThumbLabels;
    QString labelChoice;
    QFont font;
    QFont starFont;
    QString badFile = "🚫";
    QSvgRenderer *lockRenderer;
    QSvgRenderer *stackRenderer;
    QSvgRenderer *stackCollapsedRenderer;   // stacks.svg in G::stackCollapsedColor
    QSvgRenderer *unprocessedRenderer;      // picture glyph: red empty frame
    QSvgRenderer *previewRenderer;          // picture glyph: purple, part filled
    QSvgRenderer *originalRenderer;         // picture glyph: green, filled
    QSvgRenderer *editedRenderer;           // pencil
    QSvgRenderer *editedHiddenRenderer;     // pencil, crossed out

    // define colors
    QColor defaultBorderColor;
    QColor currentItemColor;
    QColor selectedColor;
    QColor pickColor;
    QColor rejectColor;
    QColor ingestedColor;
    QColor uncachedColor;
    QColor partialPreviewColor;
    QColor devPreviewColor;
    QColor sidecarColor;
    QColor offlineColor;
    QColor missingColor;
    QColor cloudColor;
    QColor cacheBorderColor;
    QColor ratingBackgoundColor;
    QColor labelTextColor;
    QColor videoTextColor;
    QColor numberTextColor;
    QColor duplicateColor;             // number badge: a Library duplicate
    QColor duplicateOkColor;           // number badge: an okayed duplicate
    QColor duplicateTextColor;
    int duplicateTwinGroup = 0;        // see setDuplicateTwinGroup
    QString hoverVersionsBadgeKey;     // see setHoverVersionsBadgeKey
    QString hoverStackBadgeKey;        // see setHoverStackBadgeKey
    QColor vp1Color;
    QColor vp2Color;
    QColor masterColor;
    QColor versionColor;

    QPen pickedPen;
    QPen rejectedPen;
    QPen ingestedPen;
    QPen notPickPen;
    QPen backPen;
    QPen currentPen;
    QPen selectedPen;
    QPen vp1Pen;
    QPen vp2Pen;

    /*  ZERO-INITIALISED, BECAUSE paint() CAN RUN BEFORE setThumbDimensions DOES.

        These are set in exactly one place (IconViewDelegate::setThumbDimensions) and read
        by paint(). They are non-static members, so until that first call they hold
        whatever was on the heap -- and starsWidth and fontHt go straight into
        QRect(x, y, w, h) for the rating badge. Qt 6.9 made QRect's constructor compute
        x2 = x + w - 1 with CHECKED arithmetic, so a garbage width is no longer a wrong
        rectangle, it is an assert: qt_assert_x -> QCheckedInt operator+ -> QRect ->
        IconViewDelegate::paint, which is the abort captured on 2026-09-06.

        Zero turns that back into an empty rect -- nothing drawn, no crash -- which is the
        right answer for "we do not know the geometry yet". The file already carries one
        scar from this class of bug: see the setPixelSize note in setThumbDimensions. */
    int labelFontSize = 0;
    int fontHt = 0;
    int textHeadroom = 0;
    int textHeight = 0;
    int badgeSize = 0;
    int iconNumberSize = 0;
    /*  The picture glyph (the "Cache" symbol): what the loupe has to show. See
        previewTier. It is item 13 in Docs/images/ThumbnailSchematic.svg +
        thumbNailSchematic.html, and is explained in pictureshelp.html. */
    static constexpr bool showCacheBadge = true;
    /*  BADGE REVIEW (2026-12-19), pending the user's decision. The sidecar dot is HIDDEN,
        not removed: its data, rect and tooltip are intact, so flipping this back to true
        restores it. The help leaves it out. (The develop dot hidden with it became the
        pencil, the "Develop" symbol, on 2027-01-01.) */
    static constexpr bool showSidecarBadge = false;
    /*  TEMPORARY, for assessing the layout: draw the lock and stacks badges on EVERY
        thumbnail. Set false before release -- the lock then shows only for read-only
        files and the stacks badge only for stacks (stack functionality not built yet,
        so nothing shows it). */
    static constexpr bool assessLockStackBadges = false;
    /*  The picture glyph's three states, one rule for paint() and helpEvent(). See
        previewTier in iconviewdelegate.cpp. On screen: Unprocessed, Preview, Original. */
    enum class PreviewTier { None, Partial, Full };
    /*  Show Edits (Y) is off and this is not Develop, which always shows edits. */
    static bool editsHidden();
    PreviewTier previewTier(const QString &rowKey, const QString &baseKey,
                            int cacheSource) const;
    int cacheDiam = 6;
    int cacheOffset = 3;
    int ratingDiam = 0;
    int ratingTextSize = 0;
    int alignVertPad = 0;
    int alignHorPad = 0;
    int starsWidth = 0;
    /*  BADGE BANDS (setThumbDimensions): the strip of the frame above the item, holding
        the icon number and versions badge, and the strip below it, holding the status
        dots, lock, RAW+JPG link and rating -- so no badge covers the picture. */
    int topBandHt = 0;
    int botBandHt = 0;
    bool ratingStars = true;    // stars fit between the bottom symbols, else a number
    QFont ratingNumberFont;

    QPoint fPadOffset;
    QPoint itemOffset;      // frameRect.topLeft() to itemRect.topLeft(): (tPad, topBandHt)
    QPoint currOffset;
    QPoint textHtOffset;

    QPoint ratingTopLeft;
    QPoint ratingBottomRight;
    QRect ratingRect;       // relative to itemRect.topLeft(), in the bottom band
    QPoint ratingTextTopLeft;
    QPoint ratingTextBottomRight;
    QPoint cacheTopLeft;
    QPoint cacheBottomRight;

    QSize cellSize;
    QSize cellSpace;
    QSize frameSize;
    QSize selectedSize;
    QSize itemSize;
    int itemSpacing = 0;

    QRect cacheRect;
    QRect sidecarRect;
    QRect developRect;
    QRect availabilityRect;

    /* The loupe viewport, normalized to the thumbnail. Set by setNormVpRect once
       ImageView has an image; until then the rectangle is not drawn (see paint). */
    QPointF vpCntrN;
    QSizeF vpSizeN;
    qreal vpA = 0;

    bool vpRectIsVisible = false;

    QImage combineRawJpgSymbol;
};

#endif // THUMBVIEWDELEGATE_H
