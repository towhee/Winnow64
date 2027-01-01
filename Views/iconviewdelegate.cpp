
#include "iconviewdelegate.h"
#include "Main/global.h"
#include <cmath>
#include "Main/dockwidget.h"   // showDockToolTip (consistent cross-platform tooltip offset)
#include "Utilities/versionkey.h"
#include "Utilities/cloudroots.h"
#include "Cache/catalog.h"
#include "Datamodel/devpreviewready.h"
#include "Cache/duplicates.h"

/*

IconViewDelegate Anatomy:

    cell:     the entire icon shown by the delegate (option.rect)
    frame:    the rounded border inside the cell; its fill is the color label
    top band: the strip of the frame above the item, for the badges anchored to the
              frame's top edge (icon number, versions badge)
    item:     the box the "thumbnail" is fitted into (thumbWidth x thumbHeight)
    bot band: the strip of the frame below the item, for the status symbols and rating
    text:     the label row (file name or title), only when labels are shown
    thumb:    the picture inside the item, without any black borders

0---- cellRect = option.rect ---------------------------------------+
|                                                                   |
|          framePadding (fPad)                                      |
|                                                                   |
|     1----frameRect -----------------------------------------+     |
|     | [icon number]                            [versions >] |     |
|     |                top band (topBandHt)                   |     |
|     |      2----itemRect ----------------------------+      |     |
|     |      5----outerThumbRect ----------------------|      |     |
|     |      |    horizontal black border              |      |     |
|     |      6----thumbRect ---------------------------|      |     |
|     |      |                                         |      |     |
|     |      |               picture                   |      |     |
|     |      |             (thumbHeight)               |      |     |
|     |      |                                         |      |     |
|     |      |-----------------------------------------|      |     |
|     |      |    horizontal black border              |      |     |
|     |      |           [video duration]              |      |     |
|     |      4-----------------------------------------+      |     |
|     |   lock A link          *****         pencil P  stack  |     |
|     |       A availability   P picture glyph                |     |
|     |             bottom band (botBandHt)                   |     |
|     3----textRect ------------------------------------------|     |
|     |             DSC01234.ARW (textHeight)                 |     |
|     +-------------------------------------------------------+     |
|      tPad  <------------ thumbWidth -----------------> tPad       |
+-------------------------------------------------------------------+

BADGE BANDS: frameRect reserves topBandHt above itemRect and botBandHt below it, so no
badge covers the picture. Both are always reserved, so every cell is the same height.
Left and right of itemRect the gap is tPad. The bottom symbols and the rating are
pre-computed in setThumbDimensions relative to itemRect.topLeft(), centred on the bottom
band's middle line. See notes/Documentation.md 3.6.4 and Docs/thumbNailSchematic.html.

Heights:
frameSize.height = topBandHt + thumbHeight + botBandHt + textHeight
cellSize.height  = frameSize.height + 2 * fPad

Point coordinates:
0 = option.rect.topLeft()
1 = fPadOffset
2 = fPadOffset + itemOffset (tPad, topBandHt)
3 = frameRect.bottomLeft() - textHtOffset
4 = itemRect.bottomLeft(): the bottom band starts here (y = itemSize.height() in the
    pre-computed symbol rects)
5 = itemRect.topLeft() + alignOffset (centres the pixmap by aspect ratio)
6 = outerThumbRect.topLeft() + bboOffset (black border offset)

Outlines, outermost first: current (white, inset from cellRect), selected (light gray, on
frameRect), frame border (grey, on frameRect), pick / ingested / rejected (on
outerThumbRect).

IconView thumbDock Anatomy:

+-----------------------------------------------------------------------^-------->
|   |+------------------------------------------------------------+     |
|   ||                                                            |
| H ||                                                            |
| e ||                                                            |
| a ||                                                            |
| d ||                                                            |
| e ||                                                            |
| r ||                                                            |
|   ||                                                            |
|   ||                                                            |
|   ||                            Cell                            |
|   ||                                                            |
|   ||                                                            |
|   ||                                                            |
|   ||                                                            |
|   ||                                                            |
|   ||                                                            |
|   ||                                                            |
|   ||                                                            |
|   ||                                                            |
|   ||                                                            |
|   ||                                                            |
|   |+------------------------------------------------------------+
|   |---------------------------------------------------------------------------->
|   |
|   |                          Horizontal Scrollbar
|   |
+-------------------------------------------------------------------------------->

*/

static QFont versionBadgeFont();

IconViewDelegate::IconViewDelegate(QObject *parent,
                                   bool &isRatingBadgeVisible,
                                   bool &isIconNumberVisible,
                                   DataModel *dm,
                                   QItemSelectionModel *selectionModel
                                   )
        : isRatingBadgeVisible(isRatingBadgeVisible),
          isIconNumberVisible(isIconNumberVisible)
{
    parent->isWidgetType();         // suppress compiler warning
    this->dm = dm;
    fPad = 4;
    tPad = 4;         // allow small gap between thumb and outer border

    int currentWidth = 3;
    int selectedWidth = 2;
    int pickWidth = 2;

    // define colors
    int b = G::backgroundShade;
    int l20 = G::backgroundShade + 20;
    int l40 = G::backgroundShade + 40;
    int l60 = G::backgroundShade + 60;
    defaultBorderColor = QColor(l20,l20,l20);
    currentItemColor = G::mostSelectedColor;
    selectedColor = G::thumbSelectedColor;
    pickColor = G::pickColor;
    rejectColor = G::rejectColor;
    ingestedColor = G::ingestedColor;
    uncachedColor = G::thumbUncachedColor;          // red: no preview
    partialPreviewColor = G::thumbPartialPreviewColor;  // dark purple: reduced/embedded
    devPreviewColor = G::thumbDevPreviewColor;      // green: full-size preview
    cacheBorderColor = QColor(l20,l20,l20);
    sidecarColor = G::sidecarColor;                 // dark teal
    /*  Availability. Offline is the calmer of the two on purpose: an ejected
        drive is a normal state a user creates dozens of times a day, while a
        file that is genuinely gone is the one worth alarming about. */
    offlineColor = G::offlineColor;                 // slate blue: volume not mounted
    missingColor = G::missingColor;                 // dull red: file gone
    cloudColor = G::cloudColor;                     // sky blue: in the cloud, not downloaded
    ratingBackgoundColor = G::attentionColor;
    // ratingBackgoundColor = QColor(b,b,b,50);
    labelTextColor = G::textColor;
    videoTextColor = G::textColor;
    numberTextColor = QColor(l60,l60,l60);
    duplicateColor = G::duplicateColor;             // bright red: a Library duplicate
    duplicateOkColor = G::duplicateOkColor;         // purple: an okayed duplicate
    duplicateTextColor = Qt::white;
    vp1Color = G::viewportLightColor;
    vp2Color = G::viewportDarkColor;
    // masterColor = QColor(30, 115, 215);          // amber
    masterColor = G::header1Color;                  // blue
    // versionColor = QColor(225, 140, 20);         // blue
    versionColor = G::disabledColor;                // gray
    // define pens
    currentPen.setColor(currentItemColor);
    currentPen.setWidth(currentWidth);
    selectedPen.setColor(selectedColor);
    selectedPen.setWidth(selectedWidth);
    pickedPen.setColor(pickColor);
    pickedPen.setWidth(pickWidth);
    notPickPen.setColor(defaultBorderColor);
    notPickPen.setWidth(pickWidth);
    rejectedPen.setColor(rejectColor);
    rejectedPen.setWidth(pickWidth);
    ingestedPen.setColor(ingestedColor);
    ingestedPen.setWidth(pickWidth);
    vp1Pen.setColor(vp1Color);
    vp1Pen.setWidth(1);
    vp2Pen.setColor(vp2Color);
    vp2Pen.setWidth(1);

    // keep currentPen inside the cell
    int currentOffsetWidth = currentWidth / 2;
    currentOffsetWidth += currentWidth % 2;
    currOffset.setX(currentOffsetWidth);
    currOffset.setY(currentOffsetWidth);

    combineRawJpgSymbol.load(":/images/icon16/link.png");
    lockRenderer = new QSvgRenderer(QString(":/images/lock.svg"), this);
    stackRenderer = new QSvgRenderer(QString(":/images/stacks.svg"), this);
    // A drawing with one of its colors replaced by the G:: color it stands for
    auto recolored = [this](const QString &path, const char *from, const QColor &to) {
        QByteArray svg;
        QFile f(path);
        if (f.open(QIODevice::ReadOnly)) svg = f.readAll();
        svg.replace(from, to.name().toLatin1());
        return new QSvgRenderer(svg, this);
    };
    stackCollapsedRenderer = recolored(":/images/stacks.svg", "#FFFFFF",
                                       G::stackCollapsedColor);
    unprocessedRenderer = recolored(":/images/pictureunprocessed.svg", "#F03232",
                                    uncachedColor);
    previewRenderer = recolored(":/images/picturepreview.svg", "#6E28A0",
                                partialPreviewColor);
    originalRenderer = recolored(":/images/pictureoriginal.svg", "#00C800",
                                 devPreviewColor);
    editedRenderer = new QSvgRenderer(QString(":/images/edited.svg"), this);
    editedHiddenRenderer = recolored(":/images/editedhidden.svg", "#FFB340",
                                     G::developColor);
}

void IconViewDelegate::setThumbDimensions(int thumbWidth,
                                          int thumbHeight,
                                          int labelFontSize,
                                          bool showThumbLabels,
                                          QString labelChoice,
                                          int badgeSize,
                                          int iconNumberSize)

{
/*
    thumbSpacing not being used at present.  It was initially meant to control the
    QListView->setSpacing(), which is outside of the delegate.  Using it makes it more
    difficult to manage the gridView justification.  If it is decided another layer would be
    useful it would be better to include the cellBorder and thumbPadding suggested in the
    diagram comments above.

    This function has triggered the setPixelSize error if labelFontSize = 0
*/
    /*
    qDebug() << "IconViewDelegate::setThumbDimensions"
             << "row =" << currentRow
             << "thumbWidth =" << thumbWidth
             << "thumbHeight =" << thumbHeight
             << "labelFontSize =" << labelFontSize
                ;
             //*/
    delegateShowThumbLabels = showThumbLabels;
    //fPad = thumbPadding;
    font = QApplication::font();
    if (labelFontSize < 6) labelFontSize = 6;
    this->labelFontSize = labelFontSize;
    font.setPixelSize(labelFontSize);
    QFontMetrics fm(font);
    fontHt = fm.height();
    textHeadroom = 6;
    textHeight = 0;
    if (delegateShowThumbLabels) textHeight = fontHt + textHeadroom;
    this->labelChoice = labelChoice;
    this->badgeSize = badgeSize;
    this->iconNumberSize = iconNumberSize;
    if (thumbWidth < ICON_MIN) thumbWidth = ICON_MIN;
    if (thumbHeight < ICON_MIN) thumbHeight = ICON_MIN;
    starsWidth = fm.boundingRect("*******").width();

    // define everything we can here so not doing every time delegate is painted

    tPad2 = tPad * 2;
    fPad2 = fPad * 2;
    pad = fPad + tPad;
    pad2 = tPad2 + fPad2;       // horizontal: the bands replace tPad only vertically

    /*  BADGE BANDS. Top: as tall as the taller of the icon number and the versions
        badge, both anchored to the frame's top edge. Bottom: room for the tallest
        bottom symbol (the 14 px RAW+JPG link) or the rating text, whichever is taller.
        Reserved whether or not a badge shows, so every cell is the same height. */
    const int versionBadgeHt = QFontMetrics(versionBadgeFont()).height() + 6;
    topBandHt = qMax(tPad, qMax(iconNumberSize, versionBadgeHt));
    botBandHt = qMax(16, qRound(fontHt * 0.8)) + 4;

    itemSize.setWidth(thumbWidth);
    itemSize.setHeight(thumbHeight);

    frameSize.setWidth(thumbWidth + tPad2);
    frameSize.setHeight(thumbHeight + topBandHt + botBandHt + textHeight);

    cellSize.setWidth(thumbWidth + pad2);
    cellSize.setHeight(frameSize.height() + fPad2);

//    cellSpace = cellSize + QSize(thumbSpacing, thumbSpacing);

    // define some offsets
    fPadOffset = QPoint(fPad, fPad);
    itemOffset = QPoint(tPad, topBandHt);

    textHtOffset.setX(0);
    textHtOffset.setY(fPad + textHeight - textHeadroom);

    /* debug
    qDebug() << "IconViewDelegate::setThumbDimensions"
             << "cellSize =" << cellSize
             << "frameSize =" << frameSize
             << "thumbSize =" << thumbSize
                ;
                //*/

    /*  Pre-calculate symbol rectangles relative to a zero-based itemRect. They sit in
        the bottom band (y >= itemSize.height()), centred on its middle line. */
    int dotDiam = 6;
    int dotOffset = 1; //3;
    const int bandMid = itemSize.height() + botBandHt / 2;

    /*  Left side, from the left edge: lock, (when shown) the sidecar dot, availability,
        then the RAW+JPG link. A hidden badge takes no room (see showSidecarBadge). */
    const int lockSize = 12; // Adjusted for SVG
    const int stackSize = lockSize;
    lockRect.setRect(dotOffset,
                     bandMid - lockSize / 2,
                     lockSize, lockSize);
    int leftX = lockRect.right() + 1 + 4;
    sidecarRect.setRect(leftX, bandMid - dotDiam / 2, dotDiam, dotDiam);
    if (showSidecarBadge) leftX = sidecarRect.right() + 1 + 4;
    availabilityRect.setRect(leftX, bandMid - dotDiam / 2, dotDiam, dotDiam);

    const int linkSize = 14;
    combineRawJpgRect.setRect(availabilityRect.right() + 1 + 4, bandMid - linkSize / 2,
                              linkSize, linkSize);

    /*  Right side, from the right edge: stacks, picture glyph, pencil. The stacks badge
        mirrors the lock on the left. */
    stackRect.setRect(itemSize.width() - stackSize - dotOffset,
                      bandMid - stackSize / 2,
                      stackSize, stackSize);

    // Picture glyph, then the pencil to its left
    const int glyphSize = lockSize;
    cacheRect.setRect(stackRect.left() - 4 - glyphSize, bandMid - glyphSize / 2,
                      glyphSize, glyphSize);
    developRect.setRect(cacheRect.left() - 3 - glyphSize, bandMid - glyphSize / 2,
                        glyphSize, glyphSize);

    /*  Rating, centred in the bottom band. Stars when they fit between the bottom-left
        symbols and their mirror on the right, else the rating as a single number. */
    const int sideRoom = qMax(combineRawJpgRect.right() + 4,
                              itemSize.width() - developRect.left() + 4);
    ratingStars = starsWidth <= itemSize.width() - 2 * sideRoom;
    if (ratingStars) {
        ratingRect.setRect((itemSize.width() - starsWidth) / 2, itemSize.height(),
                           starsWidth, botBandHt);
    } else {
        ratingNumberFont = font;
        ratingNumberFont.setPixelSize(qMax(6, botBandHt - 4));
        ratingRect.setRect((itemSize.width() - botBandHt) / 2, itemSize.height(),
                           botBandHt, botBandHt);
    }

    // When dimensions change, all cached pixmaps are the wrong size
    iconCache.clear();
}

bool IconViewDelegate::stackBadgeHit(const QModelIndex &sfIdx, const QRect &optionRect,
                                     const QPoint &pos) const
{
    if (!sfIdx.isValid() || G::isSlideShow) return false;
    if (sfIdx.model()->index(sfIdx.row(), G::StackColumn).data().toString().isEmpty())
        return false;
    // a 12 px symbol: 2 px of slack all round, as the status dots get
    return getSymbolRect("Stack", optionRect, sfIdx).adjusted(-2, -2, 2, 2).contains(pos);
}

QRect IconViewDelegate::stackRailRect(const QRect &cellRect, bool joinPrev,
                                      bool joinNext) const
{
    const QRect frameRect(cellRect.topLeft() + fPadOffset, frameSize);
    const int left = joinPrev ? cellRect.left() : frameRect.left() + stackRailInset;
    const int right = joinNext ? cellRect.right() : frameRect.right() - stackRailInset;
    // in the bottom padding, 1 px below the frame
    const int top = frameRect.bottom() + 2 + qMax(0, (fPad - stackRailHt) / 2);
    return QRect(left, top, qMax(stackRailHt, right - left + 1), stackRailHt);
}

QString IconViewDelegate::railGroup(const QAbstractItemModel *m, int row)
{
/*
    A stack takes precedence: a stacked master and its versions share the stack's rail.
    Otherwise a version group (master + its versions, which sort together) gets one.
*/
    if (!m || row < 0 || row >= m->rowCount()) return QString();
    const QString stackId = m->index(row, G::StackColumn).data().toString();
    if (!stackId.isEmpty()) return stackId;
    const QModelIndex c0 = m->index(row, 0);
    if (c0.data(G::VersionIdRole).toInt() > 0)
        return "v:" + VersionKey::sourceOf(c0.data(G::KeyRole).toString());
    if (c0.data(G::VersionCountRole).toInt() > 0)
        return "v:" + c0.data(G::KeyRole).toString();
    return QString();
}

void IconViewDelegate::stackNeighbors(const QModelIndex &index, const QString &railId,
                                      bool &joinPrev, bool &joinNext) const
{
    joinPrev = joinNext = false;
    const QAbstractItemModel *m = index.model();
    if (!m || railId.isEmpty()) return;
    const int row = index.row();
    joinPrev = row > 0 && railGroup(m, row - 1) == railId;
    joinNext = row + 1 < m->rowCount() && railGroup(m, row + 1) == railId;
}

QString IconViewDelegate::diagnostics()
{
    QString reportString;
    QTextStream rpt;
    rpt.setString(&reportString);
    rpt << "iconViewDelegate Diagnostics:\n";
    rpt << "\n" << "currentRow = " << G::s(currentRow);
    rpt << "\n" << "thumbSize = " << G::s(itemSize.width()) << "," << G::s(itemSize.height());
    rpt << "\n" << "frameSize = " << G::s(frameSize.width()) << "," << G::s(frameSize.height());
    rpt << "\n" << "selectedSize = " << G::s(selectedSize.width()) << "," << G::s(selectedSize.height());
    rpt << "\n" << "cellSize = " << G::s(cellSize.width()) << "," << G::s(cellSize.height());
    rpt << "\n" << "thumbSpacing = " << G::s(itemSpacing);
    rpt << "\n" << "textHeight = " << G::s(textHeight);
    rpt << "\n" << "textHeadroom = " << G::s(textHeadroom);
    rpt << "\n" << "fontHt = " << G::s(fontHt);
    rpt << "\n" << "badgeSize = " << G::s(badgeSize);
    rpt << "\n" << "cacheDiam = " << G::s(cacheDiam);
    rpt << "\n" << "cacheOffset = " << G::s(cacheOffset);
    rpt << "\n" << "ratingDiam = " << G::s(ratingDiam);
    rpt << "\n" << "ratingTextSize = " << G::s(ratingTextSize);
    rpt << "\n" << "alignVertPad = " << G::s(alignVertPad);
    rpt << "\n" << "alignHorPad = " << G::s(alignHorPad);
    rpt << "\n" << "delegateShowThumbLabels =" << G::s(delegateShowThumbLabels);
    rpt << "\n" << "frame padding fPad = " << G::s(fPad);
    rpt << "\n" << "thumb padding tPad = " << G::s(tPad);
    rpt << "\n" << "pad = " << G::s(pad);
    rpt << "\n" << "pad2 = " << G::s(pad2);
    rpt << "\n" << "fPad2 = " << G::s(fPad2);
    rpt << "\n" << "tPad2 = " << G::s(tPad2);
    rpt << "\n" << "isRatingBadgeVisible = " << G::s(isRatingBadgeVisible);
    rpt << "\n" << "delegateShowThumbLabels = " << G::s(delegateShowThumbLabels);
    rpt << "\n" << "font = " << G::s(font);
    rpt << "\n" << "Colors:";
    rpt << "\n  " << "defaultBorderColor = " << G::s(defaultBorderColor);
    rpt << "\n  " << "currentItemColor = " << G::s(currentItemColor);
    rpt << "\n  " << "selectedColor = " << G::s(selectedColor);
    rpt << "\n  " << "pickColor = " << G::s(pickColor);
    rpt << "\n  " << "ingestedColor = " << G::s(ingestedColor);
    rpt << "\n  " << "uncachedColor = " << G::s(uncachedColor);
    rpt << "\n  " << "partialPreviewColor = " << G::s(partialPreviewColor);
    rpt << "\n  " << "devPreviewColor = " << G::s(devPreviewColor);
    rpt << "\n  " << "cacheBorderColor = " << G::s(cacheBorderColor);
    return reportString;
}

QSize IconViewDelegate::getCellSize()
{
    return cellSize;
}

QSize IconViewDelegate::getCellSize(QSize icon)
{
    return (icon + QSize(pad2, fPad2 + topBandHt + botBandHt + textHeight));
}

int IconViewDelegate::getCellWidthFromThumbWidth(int width)
{
    return width + pad2;
}

int IconViewDelegate::getCellHeightFromThumbHeight(int height)
{
    return height + fPad2 + topBandHt + botBandHt + textHeight + 2;
}

int IconViewDelegate::getThumbWidthFromCellWidth(int cellWidth)
{
    return cellWidth - pad2;
}

int IconViewDelegate::getThumbHeightFromAvailHeight(int availHeight)
{
    // used to fit item (thumb with black borders) into the available viewport height
    return availHeight - fPad2 - topBandHt - botBandHt - textHeight - 2;
}

void IconViewDelegate::setVpRectVisibility(bool isVisible)
{
    vpRectIsVisible = isVisible;
}

void IconViewDelegate::setNormVpRect(QSizeF vpSizeN, qreal vpA, QPointF vpCntrN)
{
    this->vpSizeN = vpSizeN;
    this->vpCntrN = vpCntrN;
    this->vpA = vpA;
}

QPoint IconViewDelegate::blackBorderOffset(const QModelIndex &sfIdx) const
{
    /* Some brands create thumbnails with black borders, which are not part of the
    image, and should be excluded. The long side (ie width if landscape, height if
    portrait, will not have a black border. Using that side and the aspect of the
    original image can give the correct length for the other side of the thumbnail.
    Returns offset in normalized coordinates.
    */
    QRect itemRect = sfIdx.data(G::IconRectRole).toRect();
    int itemW = itemRect.width();
    int itemH = itemRect.height();
    qreal imA = dm->sf->index(sfIdx.row(), G::AspectRatioColumn).data().toReal();
    qreal itemA = static_cast<qreal>(itemRect.width()) / itemRect.height();
    qreal xOff = 0;
    qreal yOff = 0;
    if (!qFuzzyCompare(imA, itemA)) {
        if (imA > 1) {
            // landscape, top/bottom black border
            yOff = (itemH - itemW / imA) / 2;
        }
        else {
            // portrait, left/right black border
            xOff = (itemW - itemH * imA) / 2;
        }
    }
    /*
    QString srcFun = "IconViewDelegate::blackBorderOffset";
    qDebug().noquote()
             << srcFun.leftJustified(40)
             << "sfRow =" << sfIdx.row()
             << "imA =" << imA
             << "iconA =" << iconA
             << "iconW =" << iconW
             << "iconH =" << iconH
             << "xOff =" << xOff
             << "yOff =" << yOff
                ; //*/
    return QPoint(xOff, yOff);
}

QString IconViewDelegate::versionBadgeText(const QModelIndex &sfIdx) const
{
/*
    A master with versions: its count and an arrow saying whether the group is open.
    A version: its name ("v2" until named -- VersionSummary::displayName). Anything
    else: no badge.
*/
    if (!sfIdx.isValid()) return QString();
    const QModelIndex c0 = sfIdx.model()->index(sfIdx.row(), 0);
    const int id = c0.data(G::VersionIdRole).toInt();
    if (id > 0) return c0.data(G::VersionNameRole).toString();
    const int count = c0.data(G::VersionCountRole).toInt();
    if (count <= 0) return QString();
    const auto *sf = qobject_cast<const SortFilter *>(sfIdx.model());
    const bool open = sf && sf->versionsExpanded(c0.data(G::KeyRole).toString());
    return QString::number(count) + (open ? QString(" \u25BE") : QString(" \u25B8"));
}

// Versions badge font: shared by the hit rect and the paint so they always agree
static QFont versionBadgeFont()
{
    QFont f = QApplication::font();
    f.setPixelSize(qMax(11, G::fontSize + 1));
    f.setBold(true);
    return f;
}

QRect IconViewDelegate::versionBadgeRect(const QRect &optionRect, const QString &text) const
{
/*
    Tucked into the top-RIGHT corner of the cell frame, its top and right edges on the
    frame's, the way the icon number sits in the top-left. The frame border and the
    selection border stroke over it. Top-left was hidden under the icon number.
*/
    QRect frameRect(optionRect.topLeft() + fPadOffset, frameSize);
    const QFontMetrics fm(versionBadgeFont());
    const int h = fm.height() + 6;
    const int maxW = qMax(24, frameRect.width() - 16);
    const int w = qMin(maxW, fm.horizontalAdvance(text) + 16);
    return QRect(frameRect.right() + 1 - w, frameRect.top(), w, h);
}

bool IconViewDelegate::versionsBadgeHit(const QModelIndex &sfIdx, const QRect &optionRect,
                                        const QPoint &pos) const
{
    if (!sfIdx.isValid()) return false;
    const QModelIndex c0 = sfIdx.model()->index(sfIdx.row(), 0);
    // a master with versions, or a version: both badges open the versions flyout
    if (c0.data(G::VersionCountRole).toInt() <= 0 && c0.data(G::VersionIdRole).toInt() <= 0)
        return false;
    const QString text = versionBadgeText(sfIdx);
    return !text.isEmpty() && versionBadgeRect(optionRect, text).contains(pos);
}

QRect IconViewDelegate::getSymbolRect(const QString &symbol, const QRect &optionRect, const QModelIndex &index) const
{
    // Common geometry bases
    QRect frameRect(optionRect.topLeft() + fPadOffset, frameSize);
    QRect thumbRect(frameRect.topLeft() + itemOffset, itemSize);
    QPoint origin = thumbRect.topLeft();

    // 1. Static Symbols (Pre-calculated in setThumbDimensions)
    if (symbol == "Thumb") return thumbRect;
    if (symbol == "Develop") return developRect.translated(origin);
    if (symbol == "Availability") return availabilityRect.translated(origin);
    if (symbol == "Sidecar") return sidecarRect.translated(origin);
    if (symbol == "Lock") return lockRect.translated(origin);
    if (symbol == "Stack") return stackRect.translated(origin);
    if (symbol == "StackRail") {
        const QString id = railGroup(index.model(), index.row());
        if (id.isEmpty()) return QRect();
        bool joinPrev = false, joinNext = false;
        stackNeighbors(index, id, joinPrev, joinNext);
        return stackRailRect(optionRect, joinPrev, joinNext);
    }
    if (symbol == "CombineRawJpg") return combineRawJpgRect.translated(origin);
    if (symbol == "Cache") return cacheRect.translated(origin);
    if (symbol == "IconNumber") {
        // Mirrors the icon number badge in paint()
        QFont numberFont = QApplication::font();
        numberFont.setPixelSize(qMax(6, iconNumberSize));
        numberFont.setBold(true);
        QFontMetrics fm(numberFont);
        int numberWidth = fm.boundingRect(QString::number(index.row() + 1)).width() + 4;
        return QRect(frameRect.left(), frameRect.top(), numberWidth + 4, iconNumberSize);
    }

    // 2. Rating, in the bottom band (pre-calculated)
    if (symbol == "Rating") return ratingRect.translated(origin);

    // 3. Dynamic Symbols (Calculated based on Row Data)
    if (symbol == "Duration") {
        bool isVideo = index.model()->index(index.row(), G::VideoColumn).data().toBool();
        if (isVideo) {
            // Replicate the bRect logic from paint(): over the bottom of the picture
            QFont videoFont = QApplication::font();
            videoFont.setPixelSize(G::fontSize);
            QFontMetrics fm(videoFont);
            QRect bRect = fm.boundingRect("00:00:00"); // Standard duration width
            int x = thumbRect.left() + (thumbRect.width() - bRect.width()) / 2;
            int y = thumbRect.bottom() - bRect.height();
            return QRect(x, y, bRect.width(), bRect.height());
        }
    }
    return QRect();
}

void IconViewDelegate::resetFirstLastVisible()
{
    firstVisible = 99999999;
    lastVisible = 0;
    midVisible = 0;
}

bool IconViewDelegate::helpEvent(QHelpEvent *event, QAbstractItemView *view,
                                 const QStyleOptionViewItem &option,
                                 const QModelIndex &index)
{
    if (event->type() != QEvent::ToolTip || !index.isValid())
        return QStyledItemDelegate::helpEvent(event, view, option, index);

    // Extract useful data from model
    QAbstractProxyModel *proxy = qobject_cast<QAbstractProxyModel*>(view->model());
    QModelIndex sourceIndex = proxy ? proxy->mapToSource(index) : index;
    int row = sourceIndex.row();
    auto sf = proxy ? proxy->sourceModel() : view->model();
    QPoint viewPos = view->viewport()->mapFromGlobal(event->globalPos());

    /* Symbol visibility flags must mirror the painting conditions in paint() so a
       tooltip is only offered when the symbol is actually drawn for this icon. */
    bool isSidecar = sf->index(row, G::SidecarColumn).data().toBool();
    bool isReadWrite = sf->index(row, G::ReadWriteColumn).data().toBool();
    int cacheSource = sf->index(row, G::IsCachedColumn).data(Qt::EditRole).toInt();
    bool isVideo = sf->index(row, G::VideoColumn).data().toBool();
    bool metaLoaded = sf->index(row, G::MetadataStatusColumn).data().toInt() == G::MetaLoaded;
    QString rating = sf->index(row, G::RatingColumn).data(Qt::EditRole).toString();
    bool isCombineRawJpg = sf->index(row, 0).data(G::DupIsJpgRole).toBool() && G::combineRawJpg;

    bool sidecarVisible = showSidecarBadge && isSidecar && !G::isSlideShow;
    bool developVisible = sf->index(row, G::DevelopColumn).data().toBool()
                          && !G::isSlideShow;
    bool lockVisible = !isReadWrite || assessLockStackBadges;
    const QString stackId = sf->index(row, G::StackColumn).data().toString();
    bool stackVisible = (!stackId.isEmpty() && !G::isSlideShow) || assessLockStackBadges;
    bool combineRawJpgVisible = isCombineRawJpg;
    bool cacheVisible = showCacheBadge && !isVideo && metaLoaded && !G::isSlideShow;
    bool ratingVisible = isRatingBadgeVisible && G::ratings.contains(rating);
    bool durationVisible = isVideo && G::renderVideoThumb;
    const int avail = sf->index(row, G::AvailabilityColumn).data().toInt();
    bool availVisible = avail != 0 && !G::isSlideShow;
    QString colorClass = sf->index(row, G::LabelColumn).data(Qt::EditRole).toString();
    bool labelVisible = isRatingBadgeVisible && G::labelColors.contains(colorClass);
    QString pickStatus = sf->index(row, G::PickColumn).data(Qt::EditRole).toString();
    bool isIngested = sf->index(row, G::IngestedColumn).data(Qt::EditRole).toBool();
    /* A Library duplicate's badge is drawn whether or not numbers are shown (paint). */
    const int dupStatus = sf->index(row, G::DuplicateColumn).data(Qt::EditRole).toInt();
    const bool numberVisible = isIconNumberVisible || dupStatus != DuplicateStatus::None;

    auto hit = [&](const char *symbol, int margin = 0) {
        return getSymbolRect(symbol, option.rect, index)
            .adjusted(-margin, -margin, margin, margin).contains(viewPos);
    };

    const QString vText = versionBadgeText(index);
    const int versionId = sf->index(row, 0).data(G::VersionIdRole).toInt();

    if (!vText.isEmpty() && !G::isSlideShow
        && versionBadgeRect(option.rect, vText).contains(viewPos)) {
        if (versionId > 0)
            tooltip = "Version \"" + vText + "\" of "
                      + QFileInfo(sf->index(row, 0).data(G::SourcePathRole).toString())
                            .fileName()
                      + "\nA second develop recipe for the same file."
                      + "\nClick the badge to expand or collapse the group, make a new "
                        "version, rename, delete or set it as the master.";
        else
            tooltip = "This image has "
                      + QString::number(sf->index(row, 0).data(G::VersionCountRole).toInt())
                      + " version(s) besides the original."
                      + "\nClick the badge to expand or collapse them or make a new "
                        "version.";
    }
    /*  ONE if-else chain: a hit earlier in the chain must not be overwritten by the
        Thumb / Borders fallbacks at the end (the Develop and Versions tooltips never
        showed because they sat in a separate chain). The 6px status dots get a 2px
        margin so they are hittable. */
    else if (developVisible && hit("Develop", 1))
        tooltip = editsHidden() ? "Edited. Edits are hidden for all images (Y)."
                                : "Edited";
    /*  The reason, inline, where the user is already looking -- never a popup. */
    else if (availVisible && hit("Availability", 2)) {
        using A = Catalog::Availability;
        if (avail == int(A::Offline))
            tooltip = "Offline: this image is on a volume that is not mounted.\n"
                      "Reconnect the drive to open it.";
        else if (avail == int(A::InCloud)) {
            QString provider = CloudRoots::providerOf(
                sf->index(row, G::PathColumn).data(G::SourcePathRole).toString());
            if (provider.isEmpty()) provider = "the cloud";
            tooltip = "In " + provider + ", not downloaded: the file is listed here "
                      "but its contents are still in the cloud.\n"
                      "Open it in the loupe to download it.";
        }
        else if (avail == int(A::Unreadable))
            tooltip = "Unreadable: the file is there, but Winnow could not read it.";
        else
            tooltip = "Missing: this file was not found where the catalog "
                      "expects it.\nIt may have been moved or deleted "
                      "outside Winnow.";
    }
    else if (sidecarVisible && hit("Sidecar", 2))
        tooltip = "Image has a sidecar file";
    else if (lockVisible && hit("Lock"))
        tooltip = isReadWrite ? "Lock badge (shown on every thumbnail for layout review)"
                              : "Image file is locked";
    else if (stackVisible && (hit("Stack") || hit("StackRail", 2))) {
        if (stackId.isEmpty()) {
            tooltip = "Stack badge (shown on every thumbnail for layout review)";
        }
        else {
            /*  sf is the datamodel here: row is a datamodel row, as stackTopRow's is. */
            const int n = dm ? dm->stackSize(stackId) : 0;
            const bool isTop = dm && dm->stackTopRow(stackId) == row;
            tooltip = QString("In a stack of %1 image%2, joined by the rail below them.")
                          .arg(n).arg(n == 1 ? "" : "s");
            if (isTop)
                tooltip += "\nThis is the stack's top image: the stack sorts where it "
                           "would.";
            const bool collapsed = dm && dm->sf && dm->sf->stackCollapsed(stackId);
            if (collapsed)
                tooltip += "\nCollapsed: only the top image shows.";
            tooltip += "\nClick the stack badge to expand, collapse, remove from or "
                       "unstack it (also Edit > Stack).";
        }
    }
    /*  The rail under a version group that is not stacked (railGroup). */
    else if (stackId.isEmpty() && !G::isSlideShow
             && !railGroup(index.model(), index.row()).isEmpty() && hit("StackRail", 2))
        tooltip = "A version group: the original and its versions, joined by the rail "
                  "below them.\nClick the versions badge to expand or collapse it.";
    else if (combineRawJpgVisible && hit("CombineRawJpg"))
        tooltip = "Image is JPG version of a RAW+JPG pair";
    else if (cacheVisible && hit("Cache", 1))
    {
        // Same rule as the paint() badge, in both operation modes
        const PreviewTier tier = previewTier(
            sf->index(row, 0).data(G::KeyRole).toString(),
            sf->index(row, G::DevPreviewKeyColumn).data().toString(), cacheSource);
        const QString now = tier == PreviewTier::Full    ? "Original"
                            : tier == PreviewTier::Partial ? "Preview" : "Unprocessed";
        // A table, not tabs, so the descriptions line up
        tooltip = "<p style='white-space:pre'>Picture: " + now + "</p>"
                  "<table cellspacing='0' cellpadding='0' style='margin-left:8px'>"
                  "<tr><td>Green:&nbsp;&nbsp;</td>"
                  "<td>Original. The image itself, decoded at full size</td></tr>"
                  "<tr><td>Purple:&nbsp;&nbsp;</td>"
                  "<td>Preview. A raw file's embedded preview, or a reduced-size "
                  "Winnow preview</td></tr>"
                  "<tr><td>Red:&nbsp;&nbsp;</td><td>Unprocessed. No picture yet</td></tr>"
                  "</table>";
    }
    else if (ratingVisible && hit("Rating"))
        tooltip = "Rating: " + rating + (rating == "1" ? " star" : " stars");
    else if (durationVisible && hit("Duration"))
        tooltip = "Video duration";
    else if (numberVisible && hit("IconNumber")) {
        tooltip = "Position " + QString::number(index.row() + 1)
                  + " in the current sort and filter";
        if (dupStatus != DuplicateStatus::None) {
            const QString key = sf->index(row, 0).data(G::KeyRole).toString();
            const DuplicateInfo info = Duplicates::instance().infoOf(key);
            const QString same = info.video ? "capture time, file type and duration"
                                            : "capture time, file type and pixels";
            const QString others = info.twins == 1
                                       ? QString("1 other image")
                                       : QString("%1 other images").arg(info.twins);
            if (dupStatus == DuplicateStatus::Duplicate)
                tooltip += "\nRed: a duplicate. " + others + " in the Library "
                           + (info.twins == 1 ? "has" : "have") + " the same " + same
                           + ".\n'Filters > Duplicates found' lists them; right-click > "
                           + (isGrid ? "'Edit > Duplicate okay'" : "'Duplicate okay'")
                           + " to keep this one.";
            else
                tooltip += "\nPurple: a duplicate that is okayed. " + others
                           + " in the Library " + (info.twins == 1 ? "has" : "have")
                           + " the same " + same
                           + ", and the duplicates check ignores them.";
            /*  WHICH ones -- a twin can be scrolled away or in another folder, where the
                inverted badges (paint) cannot show it. */
            const QStringList twins = Duplicates::instance().twinsOf(key);
            /*  WHAT EACH COPY CARRIES that the match ignores -- develop edits, versions --
                so the user can see which one to keep before trashing one (a trash takes
                the versions with it). The loaded row's live values; the index's, as of the
                last rebuild, for a twin that is not loaded. */
            auto carries = [this](const QString &path) {
                bool developed;
                int versions;
                const int dmRow = dm ? dm->rowFromKey(path) : -1;
                if (dmRow >= 0) {
                    developed = dm->index(dmRow, G::DevelopColumn).data().toBool();
                    versions = int(dm->versionKeysOf(path).size());
                } else {
                    const DuplicateInfo t = Duplicates::instance().infoOf(path);
                    developed = t.developed;
                    versions = t.versions;
                }
                QStringList parts;
                if (developed) parts << "edited";
                if (versions > 0)
                    parts << (versions == 1 ? QString("1 version")
                                            : QString("%1 versions").arg(versions));
                return parts.join(", ");
            };
            const QString mine = carries(key);
            if (!mine.isEmpty()) tooltip += "\n\nThis copy: " + mine + ".";
            constexpr int kMaxListed = 8;
            if (!twins.isEmpty()) {
                tooltip += "\n\nDuplicate of:";
                for (int i = 0; i < twins.size() && i < kMaxListed; ++i) {
                    tooltip += "\n  " + QDir::toNativeSeparators(twins.at(i));
                    const QString theirs = carries(twins.at(i));
                    if (!theirs.isEmpty()) tooltip += "  (" + theirs + ")";
                }
                if (twins.size() > kMaxListed)
                    tooltip += QString("\n  ... and %1 more").arg(twins.size() - kMaxListed);
            }
            tooltip += QString("\n\nWhile this image is current, its twins' badges are "
                               "white. %1 'Show Duplicates of This Image' shows only "
                               "them.").arg(isGrid ? "Edit >" : "Right-click >");
        }
    }
    else if (hit("Thumb")) {
        tooltip = sf->index(row, 0).data(G::SourcePathRole).toString();
        // The pick border is drawn on the thumbnail's edge, so its meaning goes here
        if (pickStatus == "Picked") tooltip += "\nGreen border: picked";
        else if (isIngested) tooltip += "\nBlue border: ingested";
        else if (pickStatus == "Rejected") tooltip += "\nRed border: rejected";
    }
    else {
        tooltip = "Borders:\n  White:\t Current \n  Light gray:\t Selected \n  Green:\t Picked\n  Blue:\t Ingested\n  Red:\t Rejected";
        if (labelVisible)
            tooltip = "Color label: " + colorClass + "\n\n" + tooltip;
    }

    if (!tooltip.isEmpty()) {
        showDockToolTip(event->globalPos(), tooltip, view);
        return true;
    }
    return false;
}

QSize IconViewDelegate::sizeHint(const QStyleOptionViewItem& option,
                                 const QModelIndex& index) const
{
    QFont font = QApplication::font();
    QFontMetrics fm(font);
    /*
    qDebug() << "IconViewDelegate::sizeHint  "
             << "row =" << index.row()
             << "cellSize =" << cellSize
                ; //*/
    return cellSize;
}

bool IconViewDelegate::editsHidden()
{
    return G::operationMode != G::OperationMode::Develop
        && G::previewSource == G::PreviewSource::Original;
}

IconViewDelegate::PreviewTier IconViewDelegate::previewTier(const QString &rowKey,
                                                           const QString &baseKey,
                                                           int cacheSource) const
{
/*
    The picture glyph: what the loupe has to show for this image without decoding the
    file. It says nothing about edits; the pencil does that.

      Full     green   ORIGINAL: the source decoded and rendered. A full-size devPreview,
                       anything ImageCache holds with the recipe in it
                       (G::CacheDeveloped: a sensor-decoded raw, an edited non-raw), or a
                       non-raw original cached at full size.
      Partial  purple  PREVIEW: a raw whose cached picture is the camera's embedded
                       preview, or a REDUCED devPreview (an Auto-settings batch's 2560 px
                       stand-in).
      None     red     UNPROCESSED: nothing ready.

    WITH EDITS HIDDEN (Y) in Browse a devPreview does not count: the loupe will not show
    it (ImageDecoder::loadDevPreview). A harvested preview is the exception, being the
    file's own picture: an unedited non-raw's (no recipe key) is always served.

    A reduced devPreview outranks a developed ImageCache entry: that entry may itself
    have been decoded from the reduced preview, and DevPreviewReady is the only place
    that knows the size. Was four colors (green, orange, purple, red) until 2026-11-27.

    A RAW IN DEVELOP IS NEVER RED (2026-12-01). Entering Develop reloads ImageCache and
    trims it to the current image, so every embedded preview Browse had cached went,
    and a raw that read purple in Browse turned red. But Develop always has that
    picture: on arrival the loupe shows the raw's embedded preview straight from the
    file (MW::fileSelectionChange -> ImageView::loadImageInterim) while the sensor
    decode runs. So with nothing better, a raw there is Partial. Same test as that
    branch: Develop with Edit: Raw (G::useRaw). In Browse an uncached raw stays red:
    its loupe waits for the decode, and red is how Browse shows the cache filling.
*/
    bool reduced = false;
    bool ready = dm->devPreviewReady->isReady(rowKey, baseKey, &reduced);
    if (editsHidden() && (!baseKey.isEmpty() || dm->isRawKey(rowKey))) ready = false;
    if (ready && reduced) return PreviewTier::Partial;
    if (ready || cacheSource == G::CacheDeveloped) return PreviewTier::Full;
    if (cacheSource == G::CacheOriginal)
        return dm->isRawKey(rowKey) ? PreviewTier::Partial : PreviewTier::Full;
    if (G::operationMode == G::OperationMode::Develop && G::useRaw && dm->isRawKey(rowKey))
        return PreviewTier::Partial;
    return PreviewTier::None;
}

void IconViewDelegate::paint(QPainter *painter,
                             const QStyleOptionViewItem &option,
                             const QModelIndex &index) const
{
/*
The delegate cell size is defined in setThumbDimensions and assigned in sizeHint.
The cell anatomy:

Outer dimensions = cellRect or option.rect (QListView icon spacing is set to zero)
frameRect        = cellRect - cBrdT - fPad
itemRect         = cellRect - thumbBorderGap - padding - thumbBorderThickness
thumbRect        = itemRect - item (item has different aspect so either the
                   width or height will have to be centered inside the thumbRect
textRect         = a rectangle below itemRect
*/
    // Quick exit if the icon has not been loaded into the DataModel.
    // Videos are exempt: with G::renderVideoThumb == false (the default)
    // FrameDecoder never runs, so DecorationRole stays null — but the frame,
    // label, and duration overlay should still paint.
    if (index.data(Qt::DecorationRole).isNull()) {
        bool isVideoRow = index.model()->index(index.row(), G::VideoColumn).data().toBool();
        if (!isVideoRow) return;
    }

    QString srcFun = "IconViewDelegate::Paint";
    // qDebug().noquote()
    //     << srcFun.leftJustified(40)
    //     << "sfRow =" << index.row()
    //     << "option.state =" << option.state;


    painter->save();

    // --- DATA ---

    // Pull model data once to avoid repeated indexing during the paint loop
    int sfRow = index.row();
    bool isSelected = dm->isSelected(sfRow);
    bool isCurrentIndex = (sfRow == dm->currentSfRow);

    /*
    if (isCurrentIndex)
    qDebug() << "IconViewDelegate::paint"
             << "sfRow =" << sfRow
             << "dm->currentSfRow =" << dm->currentSfRow
             << "isCurrentIndex =" << isCurrentIndex
             << "vpRectIsVisible =" << vpRectIsVisible
             << "option.state =" << option.state
        ;//*/

    // Determine label text based on user preference
    QString labelText = (labelChoice == "Title")
                            ? index.model()->index(sfRow, G::TitleColumn).data(Qt::DisplayRole).toString()
                            : index.model()->index(sfRow, G::NameColumn).data(Qt::DisplayRole).toString();

    QString colorClass = index.model()->index(sfRow, G::LabelColumn).data(Qt::EditRole).toString();
    int ratingNumber = index.model()->index(sfRow, G::RatingColumn).data(Qt::EditRole).toInt();
    QString rating = index.model()->index(sfRow, G::RatingColumn).data(Qt::EditRole).toString();
    QString duration = index.model()->index(sfRow, G::DurationColumn).data(Qt::DisplayRole).toString();

    // Status flags and metadata states
    QString pickStatus = index.model()->index(sfRow, G::PickColumn).data(Qt::EditRole).toString();
    bool isPicked = (pickStatus == "Picked");
    bool isRejected = (pickStatus == "Rejected");
    bool isIngested = index.model()->index(sfRow, G::IngestedColumn).data(Qt::EditRole).toBool();
    int cacheSource = index.model()->index(sfRow, G::IsCachedColumn).data(Qt::EditRole).toInt();
    // bool isMissingThumb = index.model()->index(sfRow, G::MissingThumbColumn).data().toBool();
    bool isSidecar = index.model()->index(sfRow, G::SidecarColumn).data().toBool();
    bool isDeveloped = index.model()->index(sfRow, G::DevelopColumn).data().toBool();
    bool metaLoaded = index.model()->index(sfRow, G::MetadataStatusColumn).data().toInt() == G::MetaLoaded;
    bool isVideo = index.model()->index(sfRow, G::VideoColumn).data().toBool();
    bool isReadWrite = index.model()->index(sfRow, G::ReadWriteColumn).data().toBool();
    bool isCombineRawJpg = index.model()->index(sfRow, 0).data(G::DupIsJpgRole).toBool() && G::combineRawJpg;
    /*  0 is Present, which is every folder-scope row and most catalog rows, so
        the common case reads one int and draws nothing. */
    const int availability = index.model()->index(sfRow, G::AvailabilityColumn).data().toInt();
    /*  A Library duplicate (Cache/duplicates.h): its number badge is bright red, or
        purple once okayed, and is drawn even when icon numbers are off -- the badge is
        where the user is told. */
    const int dupStatus = index.model()->index(sfRow, G::DuplicateColumn).data(Qt::EditRole).toInt();

    // --- THUMBNAIL ---

    /*  The scaled pixmap is cached per IMAGE and checked against the icon it was made
        from -- see iconCache in iconviewdelegate.h for the row-keyed defect it replaced. */
    const QString rowKey = index.model()->index(sfRow, 0).data(G::KeyRole).toString();
    const QIcon icon = qvariant_cast<QIcon>(index.data(Qt::DecorationRole));
    const qint64 iconKey = icon.cacheKey();
    CachedIcon *cached = rowKey.isEmpty() ? nullptr : iconCache.object(rowKey);
    QPixmap pm;

    if (cached && cached->iconKey == iconKey) {
        pm = cached->pm;
    } else {
        // Expensive retrieve and scale the datamodel icon pixmap to fit in thumbRect
        QSize maxSize = icon.actualSize(QSize(G::maxIconSize, G::maxIconSize));
        pm = icon.pixmap(maxSize);

        if (!pm.isNull()) {
            // Apply square-ish scaling adjustment for color class border visibility
            int pmMargin = 8;
            bool isSquare = (qAbs(pm.width() - pm.height()) < pmMargin);

            if (isSquare) {
                pm = pm.scaled(itemSize - QSize(pmMargin, pmMargin), Qt::KeepAspectRatio, Qt::SmoothTransformation);
            } else {
                pm = pm.scaled(itemSize, Qt::KeepAspectRatio, Qt::SmoothTransformation);
            }

            // Insert into cache so we don't do this again for this image
            if (!rowKey.isEmpty()) iconCache.insert(rowKey, new CachedIcon{pm, iconKey});
        }
    }

    // --- CELL GEOMETRY ---

    // Calculate the standard Winnow cell geometry
    QRect cellRect(option.rect);
    QRect frameRect(cellRect.topLeft() + fPadOffset, frameSize);
    QRect itemRect(frameRect.topLeft() + itemOffset, itemSize);
    QRect outerThumbRect;    // includes possible black border
    QRect thumbRect;         // inside black border
    QPoint origin = itemRect.topLeft();

    // Calculate iconRect based on the (now potentially cached) pixmap dimensions
    int alignVert = (itemRect.height() - pm.height()) / 2;
    int alignHor = (itemRect.width() - pm.width()) / 2;
    QPoint alignOffset(alignHor, alignVert);
    QSize outerIconSize(pm.width(), pm.height());
    outerThumbRect = QRect(itemRect.topLeft() + alignOffset, outerIconSize);
    // outerIconRect = QRect(thumbRect.left() + alignHor, thumbRect.top() + alignVert, pm.width(), pm.height());

    // bbo = Black Border Offset (N normalized)
    QPointF bboN = blackBorderOffset(index);
    int bboX = bboN.x();
    int bboY = bboN.y();
    QPoint bboOffset(bboX, bboY);

    // thumb = itemRect excluding black borders
    int thumbW = outerThumbRect.width() - bboX * 2;
    int thumbH = outerThumbRect.height() - bboY * 2;
    QSize thumbSize(thumbW, thumbH);

    // iconRect (used in IconView::mouseReleaseEvent to emit thumbClick)
    thumbRect = QRect(outerThumbRect.topLeft() + bboOffset, thumbSize);
    thumbRectCache.insert(sfRow, new QRect(thumbRect));

    // --- PAINTING ---

    // Determine frame background color based on colorClass labels
    QColor labelColorToUse = G::backgroundColor;
    if (isRatingBadgeVisible && G::labelColors.contains(colorClass)) {
        if (colorClass == "Red") labelColorToUse = G::labelRedColor;
        else if (colorClass == "Yellow") labelColorToUse = G::labelYellowColor;
        else if (colorClass == "Green") labelColorToUse = G::labelGreenColor;
        else if (colorClass == "Blue") labelColorToUse = G::labelBlueColor;
        else if (colorClass == "Purple") labelColorToUse = G::labelPurpleColor;
    }

    /* Paint the frame background only. The border is stroked after the icon
       number badge, which fills a rounded rect anchored at the same corner and
       would otherwise paint over the inner half of the antialiased border,
       thinning or erasing the top-left arc. */
    painter->setRenderHint(QPainter::Antialiasing, true);
    painter->setBrush(labelColorToUse);
    painter->setPen(Qt::NoPen);
    painter->drawRoundedRect(frameRect, 8, 8);

    // Render filename or title label if enabled
    if (delegateShowThumbLabels) {
        QRect textRect(frameRect.bottomLeft() - textHtOffset, frameRect.bottomRight());
        painter->setPen(labelTextColor);
        painter->setFont(font);
        painter->drawText(textRect, Qt::AlignHCenter, labelText);
    }

    // Draw the thumbnail image with appropriate clipping
    if (!pm.isNull()) {
        painter->setClipping(true);
        painter->setClipRect(outerThumbRect);
        painter->drawPixmap(outerThumbRect, pm);
        painter->setClipping(false);
    }

    // Render video duration overlay if applicable (over the bottom of the picture)
    if (isVideo && G::renderVideoThumb) {
        QFont videoFont = QApplication::font();
        videoFont.setPixelSize(G::fontSize);
        painter->setFont(videoFont);
        QRect bRect = painter->boundingRect(itemRect, Qt::AlignBottom | Qt::AlignHCenter, duration);
        QColor bgColor = G::backgroundColor;
        bgColor.setAlpha(200);      // background opacity
        painter->fillRect(bRect, bgColor);
        painter->setPen(videoTextColor);
        painter->drawText(itemRect, Qt::AlignBottom | Qt::AlignHCenter, duration);
    }

    // Render rating stars or number, in the bottom band (see setThumbDimensions)
    if (isRatingBadgeVisible && G::ratings.contains(rating)) {
        painter->setPen(Qt::white);
        const QRect rr = ratingRect.translated(origin);
        if (ratingStars) {
            painter->setFont(font);
            painter->drawText(rr, Qt::AlignCenter, QString(ratingNumber, '*'));
        } else {
            painter->setFont(ratingNumberFont);
            painter->drawText(rr, Qt::AlignCenter, QString::number(ratingNumber));
        }
    }

    /*  Versions (virtual copies): a master's count + arrow (blue text), a version's
        name tag (grey text), in the frame's top-right corner, filled with the frame's
        background (the color label, like the icon number badge) so it reads over the
        picture. Drawn before the frame border so that border strokes over the shared
        edges. */
    if (!G::isSlideShow) {
        const QString vText = versionBadgeText(index);
        if (!vText.isEmpty()) {
            const bool isVersionRow =
                index.model()->index(sfRow, 0).data(G::VersionIdRole).toInt() > 0;
            const QRect vr = versionBadgeRect(option.rect, vText);
            QFont f = painter->font();
            const QFont vf = versionBadgeFont();
            painter->save();
            painter->setRenderHint(QPainter::Antialiasing, true);
            painter->setFont(vf);
            painter->setPen(Qt::NoPen);
            painter->setBrush(labelColorToUse);
            // radius 8 = the frame's, so the shared corner follows the frame's curve
            painter->drawRoundedRect(vr, 8, 8);
            painter->setPen(isVersionRow ? versionColor : masterColor);
            const QString shown = QFontMetrics(vf).elidedText(vText, Qt::ElideRight,
                                                             vr.width() - 8);
            painter->drawText(vr, Qt::AlignCenter, shown);
            /*  Mouse over the badge (a master's or a version's): a white button outline, inset so the frame
                and selection borders do not stroke over it. */
            if (!hoverVersionsBadgeKey.isEmpty()
                && index.model()->index(sfRow, 0).data(G::KeyRole).toString()
                       == hoverVersionsBadgeKey) {
                painter->setPen(QPen(Qt::white, 1));
                painter->setBrush(Qt::NoBrush);
                painter->drawRoundedRect(QRectF(vr).adjusted(2.5, 2.5, -2.5, -2.5), 4, 4);
            }
            painter->restore();
            painter->setFont(f);
        }
    }

    // Render file status symbols (RAW+JPG link and file lock)
    if (isCombineRawJpg) painter->drawImage(combineRawJpgRect.translated(origin), combineRawJpgSymbol);
    if (!isReadWrite || assessLockStackBadges)
        lockRenderer->render(painter, lockRect.translated(origin));
    /*  STACKS (Metadata/stacks.h): the stacks badge on every member, full white on the
        stack's top and dimmed on the rest, amber while the stack is collapsed. The
        rail is drawn after the borders. */
    const QString stackId = index.model()->index(sfRow, G::StackColumn).data().toString();
    if (!stackId.isEmpty() && !G::isSlideShow) {
        const int topRow = dm ? dm->stackTopRow(stackId) : -1;
        const bool isTop = topRow >= 0
            && dm->index(topRow, 0).data(G::KeyRole).toString() == rowKey;
        const bool collapsed = dm && dm->sf && dm->sf->stackCollapsed(stackId);
        QSvgRenderer *badge = collapsed ? stackCollapsedRenderer : stackRenderer;
        painter->save();
        if (!isTop) painter->setOpacity(0.55);
        badge->render(painter, stackRect.translated(origin));
        painter->restore();
        /*  Mouse over the badge: a white button outline, as the versions badge. */
        if (!hoverStackBadgeKey.isEmpty() && rowKey == hoverStackBadgeKey) {
            painter->save();
            painter->setRenderHint(QPainter::Antialiasing, true);
            painter->setPen(QPen(Qt::white, 1));
            painter->setBrush(Qt::NoBrush);
            painter->drawRoundedRect(QRectF(stackRect.translated(origin))
                                         .adjusted(-1.5, -1.5, 1.5, 1.5), 3, 3);
            painter->restore();
        }
    }
    else if (assessLockStackBadges)
        stackRenderer->render(painter, stackRect.translated(origin));

    /* Picture glyph: what the loupe has to show for this image. The rule is previewTier,
       shared with the tooltip. It describes the image, not the mode, so a built
       devPreview reads green in Browse as well as Develop (Develop trims ImageCache to
       the current image, so without the devPreview test every other thumbnail read red),
       and a raw never reads red in Develop, which always shows its embedded preview at
       once. */
    if (showCacheBadge && !isVideo && metaLoaded && !G::isSlideShow) {
        const QString baseKey = index.model()->index(sfRow, G::DevPreviewKeyColumn)
                                    .data().toString();
        const PreviewTier tier = previewTier(rowKey, baseKey, cacheSource);
        QSvgRenderer *glyph = tier == PreviewTier::Full      ? originalRenderer
                              : tier == PreviewTier::Partial ? previewRenderer
                                                             : unprocessedRenderer;
        glyph->render(painter, cacheRect.translated(origin));
    }
    if (showSidecarBadge && isSidecar && !G::isSlideShow) {
        painter->setPen(cacheBorderColor);
        painter->setBrush(sidecarColor);
        painter->drawEllipse(sidecarRect.translated(origin));
    }
    /* Pencil: this image is edited (a non-identity Develop recipe). Driven by the RECIPE,
       not by whether a cached preview exists, so an edited image whose preview could not
       be rendered still reads as edited. Crossed out while edits are hidden. */
    if (isDeveloped && !G::isSlideShow)
        (editsHidden() ? editedHiddenRenderer : editedRenderer)
            ->render(painter, developRect.translated(origin));

    /*  Availability: this image cannot be opened right now. Offline means its
        volume is not mounted -- an ejected card or an unplugged drive, which the
        user fixes by plugging it in; Missing means the volume IS there and the
        file is not; In cloud means its bytes are still in iCloud Drive / OneDrive /
        Dropbox, which opening it fixes. Drawn rather than the row being hidden,
        because with the whole catalog browsable "that disk isn't plugged in" is
        information. The tooltip says which; nothing pops up. */
    if (availability != 0 && !G::isSlideShow) {
        painter->setPen(cacheBorderColor);
        if (availability == int(Catalog::Availability::Offline))
            painter->setBrush(offlineColor);
        else if (availability == int(Catalog::Availability::InCloud))
            painter->setBrush(cloudColor);
        else
            painter->setBrush(missingColor);
        painter->drawEllipse(availabilityRect.translated(origin));
    }

    // Render icon number overlay
    if (isIconNumberVisible || dupStatus != DuplicateStatus::None) {
        const bool isDup = dupStatus != DuplicateStatus::None;
        const QColor badgeColor = dupStatus == DuplicateStatus::Duplicate ? duplicateColor
                                  : dupStatus == DuplicateStatus::Okayed  ? duplicateOkColor
                                                                          : labelColorToUse;
        /*  In the current image's group (setDuplicateTwinGroup): inverted, so its twins
            read as a set among the other red badges. One hash lookup, duplicates only. */
        const bool isTwin = isDup && duplicateTwinGroup > 0 && !rowKey.isEmpty()
                            && Duplicates::instance().infoOf(rowKey).group
                                   == duplicateTwinGroup;
        /*  A duplicate outside the current group: red (or okayed purple) number on the
            cell's own background, as a plain number badge is drawn. */
        const bool isOutline = !isTwin && isDup;
        painter->setBrush(isTwin ? duplicateTextColor
                          : isOutline ? labelColorToUse : badgeColor);
        QFont numberFont = painter->font();
        int pxSize = qMax(6, iconNumberSize);
        numberFont.setPixelSize(pxSize);
        numberFont.setBold(true);
        painter->setFont(numberFont);
        QFontMetrics fm(numberFont);
        QString labelNumber = QString::number(sfRow + 1);
        int numberWidth = fm.boundingRect(labelNumber).width() + 4;
        QRect numberRect(frameRect.left(), frameRect.top(), numberWidth + 4, iconNumberSize);
        painter->setPen(Qt::NoPen);
        painter->drawRoundedRect(numberRect, 8, 8);
        painter->setPen(isTwin || isOutline ? badgeColor
                        : isDup ? duplicateTextColor : numberTextColor);
        painter->drawText(numberRect, Qt::AlignCenter, labelNumber);
    }

    // Main frame border, stroked over the icon number badge (see frame background)
    painter->setBrush(Qt::NoBrush);
    painter->setPen(QPen(QColor(G::backgroundShade + 40, G::backgroundShade + 40, G::backgroundShade + 40), 1));
    painter->drawRoundedRect(frameRect, 8, 8);

    // Draw status borders for Picked / Ingested / Rejected states
    painter->setBrush(Qt::transparent);
    if (isPicked) painter->setPen(pickedPen);
    else if (isIngested) painter->setPen(ingestedPen);
    else if (isRejected) painter->setPen(rejectedPen);

    if ((isPicked || isIngested || isRejected) && !pm.isNull()) {
        painter->drawRoundedRect(outerThumbRect, 6, 6);
    }

    // Draw selection and current index highlight borders
    if (isSelected) {
        painter->setPen(selectedPen);
        painter->drawRoundedRect(frameRect, 8, 8);
    }
    if (isCurrentIndex) {
        painter->setPen(currentPen);
        painter->drawRoundedRect(QRect(cellRect.topLeft() + currOffset, cellRect.bottomRight() - currOffset), 8, 8);
    }

    /*  THE STACK RAIL, below the frame, joining the cells of one stack -- or of one
        version group, master and versions, when not stacked (railGroup) -- (stackRailRect):
        a dashed bar, G::stackRailColor dashes with the background in the gaps.
        Drawn AFTER the selection and current borders: the current highlight is inset
        only currOffset from the cell edge, so it crosses the bottom padding the rail
        lies in and, drawn last, broke the rail under the current image. */
    const QString railId = railGroup(index.model(), index.row());
    if (!railId.isEmpty() && !G::isSlideShow) {
        bool joinPrev = false, joinNext = false;
        stackNeighbors(index, railId, joinPrev, joinNext);
        const QRect railRect = stackRailRect(cellRect, joinPrev, joinNext);
        const QRectF rail(railRect);
        const qreal rad = rail.height() / 2.0;
        /*  The bar's shape: square where it meets a neighbor's rail, round where it
            ends -- a rounded rect with the joined ends squared off. */
        QPainterPath shape;
        shape.addRoundedRect(rail, rad, rad);
        if (joinPrev) shape.addRect(QRectF(rail.left(), rail.top(), rad * 2, rail.height()));
        if (joinNext)
            shape.addRect(QRectF(rail.right() - rad * 2, rail.top(), rad * 2,
                                 rail.height()));
        shape = shape.simplified();
        painter->save();
        painter->setRenderHint(QPainter::Antialiasing, true);
        painter->setPen(Qt::NoPen);
        /*  DASHED: the background color in the gaps, so the bar reads as a dashed line
            over whatever it crosses (the current-image border included), then the
            dashes in G::stackRailColor. The dashes are laid on a grid from the
            viewport's x = 0, not from the bar's start, so they run on unbroken across
            the gutter into the neighbor's rail. */
        painter->setBrush(G::backgroundColor);
        painter->drawPath(shape);
        painter->setClipPath(shape, Qt::IntersectClip);
        const int period = stackRailDash + stackRailGap;
        const int x0 = railRect.left() - (((railRect.left() % period) + period) % period);
        /*  THE STACK'S ENDS IN THE END COLOR (G::stackRailEndColor): the first
            stackRailEndDashes dashes where the rail starts (no stack neighbor before
            this cell) and the last ones where it ends (none after). Counted in WHOLE
            dashes, so the end color is not a sliver cut by the rounded cap; a sliver
            beside an end dash takes the end color too. Counted within this cell: a rail
            too short for the count (a tiny thumbnail) is end-colored throughout. A grid
            row wrap is joined on that side, so it gets none. */
        QVector<int> whole;                 // x of each whole dash in this cell's rail
        for (int x = x0; x <= railRect.right(); x += period)
            if (x >= railRect.left() && x + stackRailDash - 1 <= railRect.right())
                whole.append(x);
        int firstEndTo = INT_MIN;           // end color up to and including this x
        int lastEndFrom = INT_MAX;          // end color from this x on
        if (!joinPrev)
            firstEndTo = whole.isEmpty() ? INT_MAX
                         : whole.at(qMin(int(whole.size()), stackRailEndDashes) - 1);
        if (!joinNext)
            lastEndFrom = whole.isEmpty() ? INT_MIN
                          : whole.at(qMax(0, int(whole.size()) - stackRailEndDashes));
        for (int x = x0; x <= railRect.right(); x += period) {
            const bool end = x <= firstEndTo || x >= lastEndFrom;
            painter->setBrush(end ? G::stackRailEndColor : G::stackRailColor);
            painter->drawRect(QRect(x, railRect.top(), stackRailDash, railRect.height()));
        }
        painter->restore();
    }

    /*  THE VIEWPORT MUST BE REAL BEFORE IT IS DRAWN. The icon can paint before
        ImageView has sent a viewport (vpA was uninitialised) or while it sends a
        degenerate one (an image with no size yet gives vpA = 0 or NaN). vpW / vpA then
        went to inf, the int conversion to garbage, and QRect's checked arithmetic
        aborted the app -- intermittently, at startup, in whichever smoke test raced
        it. A viewport larger than a few thumbnails is equally meaningless. */
    auto finiteIn = [](qreal v, qreal lo, qreal hi) {
        return std::isfinite(v) && v >= lo && v <= hi;
    };
    const bool vpIsReal = finiteIn(vpA, 1e-3, 1e3)
                          && finiteIn(vpSizeN.width(), 0, 16)
                          && finiteIn(vpSizeN.height(), 0, 16)
                          && finiteIn(vpCntrN.x(), -16, 16)
                          && finiteIn(vpCntrN.y(), -16, 16);

    // Render the loupe viewport rectangle
    if (isCurrentIndex && vpRectIsVisible && vpIsReal) {

        // vp = relative ImageView viewport
        int vpW = vpSizeN.width() * thumbW;      // convert normalized values
        int vpH = vpSizeN.height() * thumbW;     // convert normalized values

        // apply aspect ratio
        if (vpA > 1.0) vpH = vpW / vpA;
        else vpW = vpH * vpA;

        // center
        int vpCntrX = vpCntrN.x() * thumbW;      // convert normalized values
        int vpCntrY = vpCntrN.y() * thumbH;      // convert normalized values

        // top left
        int vpX = thumbRect.x() + vpCntrX - vpW/2;
        int vpY = thumbRect.y() + vpCntrY - vpH/2;

        /*
        QString srcFun = "IconViewDelegate::Paint";
        qDebug().noquote()
                 << srcFun.leftJustified(40)
                 << "sfRow =" << index.row()
                 // << "objName =" << objName
                 // << "bboX =" << bboX
                 // << "bboY =" << bboY
                 // << "iconW =" << iconW
                 // << "iconH =" << iconH
                 // << "nIconW =" << iconW
                 // << "nIconH =" << iconH
                 // << "vpCntrN =" << vpCntrN
                 // << "vpCntrX =" << vpCntrX
                 // << "vpCntrY =" << vpCntrY
                 // << "vpX =" << vpX
                 // << "vpY =" << vpY
                 << "vpW =" << vpW
                 << "vpH =" << vpH
                 << "vpA =" << vpA
                 // << "option.state =" << option.state
            ;  //*/

        // viewport rectange with room for border
        QRect vpRect(vpX-=2, vpY-=2, vpW+=4, vpH+=4);

        painter->save();
        painter->setClipping(true);
        painter->setClipRect(outerThumbRect);
        painter->setPen(vp1Pen);
        painter->drawRect(vpRect);
        painter->setPen(vp2Pen);
        painter->drawRect(vpRect.adjusted(1, 1, -1, -1));
        painter->restore();
    }

    painter->restore();
}
