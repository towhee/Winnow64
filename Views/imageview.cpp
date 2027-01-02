#include <QGraphicsDropShadowEffect>
#ifdef Q_OS_MAC
#include "Utilities/mac.h"
#endif
#include <math.h>
#include <cmath>
#include "Main/global.h"
#include "Views/imageview.h"
#include "File/clouddownload.h"
#include "File/netfetch.h"
#include "Utilities/netservers.h"
#include "Utilities/cloudroots.h"
#include "Develop/Layers/texttool.h"
#include "Develop/selectiontool.h"
#include "Develop/lighttool.h"
#include "Develop/Transform/croptransform.h"
#include "Cache/devpreviewcache.h"
#include "Image/slidepreview.h"
#include "Utilities/ingestprobe.h"
#include "Utilities/modelstore.h"

namespace {
/* The crop cursor: an arrow pointer with a corner-bracket crop glyph to its lower-right (drawn at
   2x for retina). Each stroke gets a white halo so it reads on any image. Hotspot = arrow tip. */
QCursor buildCropCursor()
{
    const qreal dpr = 2.0;
    const int S = 32;
    QPixmap pm(int(S * dpr), int(S * dpr));
    pm.setDevicePixelRatio(dpr);
    pm.fill(Qt::transparent);
    QPainter p(&pm);
    p.setRenderHint(QPainter::Antialiasing, true);

    /* Arrow pointer (white fill, black outline), tip at (1,1). */
    QPolygonF arrow;
    arrow << QPointF(1, 1) << QPointF(1, 17) << QPointF(5.5, 12.5) << QPointF(9, 20)
          << QPointF(11.5, 19) << QPointF(8, 11.5) << QPointF(14, 11.5);
    QPen ap(Qt::black); ap.setWidthF(1.2); ap.setJoinStyle(Qt::MiterJoin);
    p.setPen(ap); p.setBrush(Qt::white); p.drawPolygon(arrow);

    /* Two offset corner brackets forming a crop frame, lower-right of the arrow. */
    auto brackets = [&](const QColor &c, qreal w) {
        QPen bp(c); bp.setWidthF(w); bp.setCapStyle(Qt::FlatCap);
        p.setPen(bp); p.setBrush(Qt::NoBrush);
        p.drawLine(QPointF(15, 15), QPointF(25, 15));   // top-left bracket
        p.drawLine(QPointF(15, 15), QPointF(15, 25));
        p.drawLine(QPointF(21, 30), QPointF(31, 30));   // bottom-right bracket
        p.drawLine(QPointF(31, 20), QPointF(31, 30));
    };
    brackets(Qt::white, 3.5);   // halo
    brackets(Qt::black, 1.6);   // glyph
    p.end();
    return QCursor(pm, 1, 1);
}

/* The level cursor: the same arrow pointer with a spirit-level glyph (a vial with centre marks and
   a bubble) to its lower-right. Hotspot = arrow tip. */
QCursor buildLevelCursor()
{
    const qreal dpr = 2.0;
    const int S = 32;
    QPixmap pm(int(S * dpr), int(S * dpr));
    pm.setDevicePixelRatio(dpr);
    pm.fill(Qt::transparent);
    QPainter p(&pm);
    p.setRenderHint(QPainter::Antialiasing, true);

    QPolygonF arrow;
    arrow << QPointF(1, 1) << QPointF(1, 17) << QPointF(5.5, 12.5) << QPointF(9, 20)
          << QPointF(11.5, 19) << QPointF(8, 11.5) << QPointF(14, 11.5);
    QPen ap(Qt::black); ap.setWidthF(1.2); ap.setJoinStyle(Qt::MiterJoin);
    p.setPen(ap); p.setBrush(Qt::white); p.drawPolygon(arrow);

    /* Spirit level: a rounded vial with two centre marks and a bubble. Drawn halo then glyph. */
    auto level = [&](const QColor &c, qreal w, qreal bubbleR) {
        QPen bp(c); bp.setWidthF(w); bp.setCapStyle(Qt::RoundCap); bp.setJoinStyle(Qt::RoundJoin);
        p.setPen(bp); p.setBrush(Qt::NoBrush);
        p.drawRoundedRect(QRectF(15.5, 19.5, 15.0, 6.0), 3.0, 3.0);
        p.drawLine(QPointF(21.0, 19.5), QPointF(21.0, 25.5));
        p.drawLine(QPointF(25.0, 19.5), QPointF(25.0, 25.5));
        p.setBrush(c);
        p.drawEllipse(QPointF(23.0, 22.5), bubbleR, bubbleR);
    };
    level(Qt::white, 3.2, 2.7);   // halo
    level(Qt::black, 1.4, 1.8);   // glyph + bubble
    p.end();
    return QCursor(pm, 1, 1);
}

/*
    The white-balance dropper cursor: a laboratory pipette -- black rubber bulb, clear
    graduated glass barrel, tapered tip -- lying on the same 45-degree diagonal and at
    the same 32px size as the rest of the tool cursors.

    Its TIP is the hotspot, so the pixel sampled is the one under the point of the tool
    (a crosshair would leave the user guessing which end samples).

    Built in a LOCAL frame rotated onto the diagonal: the origin is the tip and the body
    runs up local -y toward the bulb, which makes the pipette's proportions readable as
    a simple stack of lengths instead of a dozen hand-solved diagonal endpoints. Drawn
    halo-first like the other cursors so it reads on any image; the glass barrel is
    filled light with a dark outline so it stays legible over both dark and light
    pixels, rather than relying on the image showing through.
*/
QCursor buildDropperCursor()
{
    const qreal dpr = 2.0;
    const int S = 32;
    QPixmap pm(int(S * dpr), int(S * dpr));
    pm.setDevicePixelRatio(dpr);
    pm.fill(Qt::transparent);
    QPainter p(&pm);
    p.setRenderHint(QPainter::Antialiasing, true);

    /* Local geometry, tip at the origin, body running up -y (lengths from the tip). */
    const qreal tipLen  = 6.0;    // tapered point
    const qreal barrelY = -20.0;  // barrel runs from -tipLen to here
    const qreal barrelW = 2.1;    // half-width
    /* The bulb is a capsule, not a ball: on the reference it is roughly twice as long
       as it is wide, and a rounder bulb reads as a generic pin at cursor size. */
    const qreal bulbTop = -30.2;
    const qreal bulbW   = 3.2;    // half-width

    QPainterPath body;            // taper + barrel as one silhouette
    body.moveTo(0.0, 0.0);
    body.lineTo(-0.75, -1.0);
    body.lineTo(-barrelW, -tipLen);
    body.lineTo(-barrelW, barrelY);
    body.lineTo(barrelW, barrelY);
    body.lineTo(barrelW, -tipLen);
    body.lineTo(0.75, -1.0);
    body.closeSubpath();

    QPainterPath bulb;            // rubber bulb, rounded cap
    bulb.addRoundedRect(QRectF(-bulbW, bulbTop, bulbW * 2.0, bulbTop * -1.0 + barrelY + 1.0),
                        3.2, 3.2);
    QPainterPath collar;          // the lip where the bulb grips the glass
    collar.addRect(QRectF(-2.6, barrelY - 1.2, 5.2, 2.4));

    p.translate(2.6, 29.4);       // tip lands here -> the hotspot
    p.rotate(45.0);               // local -y becomes up-and-right

    /* 1) Halo: the whole silhouette stroked white, so the glyph never disappears into
          a light image. */
    QPen halo(QColor(255, 255, 255, 235));
    halo.setWidthF(3.4);
    halo.setJoinStyle(Qt::RoundJoin);
    halo.setCapStyle(Qt::RoundCap);
    p.setPen(halo);
    p.setBrush(Qt::NoBrush);
    p.drawPath(body);
    p.drawPath(bulb);

    /* 2) Glass: light fill, dark outline. */
    p.setPen(QPen(QColor(25, 25, 25), 1.1, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
    p.setBrush(QColor(248, 248, 248));
    p.drawPath(body);

    /* 3) Graduation marks: short ticks off the barrel's left edge, the detail that
          reads the shape as a pipette rather than a generic pointer. */
    QPen tick(QColor(60, 60, 60), 0.9);
    p.setPen(tick);
    for (int i = 0; i < 3; ++i) {
        const qreal y = -10.0 - i * 3.2;
        p.drawLine(QPointF(-barrelW, y), QPointF(-barrelW + 1.5, y));
    }

    /* 4) Bulb + collar: solid black, like the rubber on the reference. */
    p.setPen(QPen(QColor(15, 15, 15), 1.0, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
    p.setBrush(QColor(20, 20, 20));
    p.drawPath(collar);
    p.drawPath(bulb);

    p.end();
    return QCursor(pm, 3, 29);    // hotspot = the tip (matches the translate above)
}
}
#include <QApplication>
#include <QJsonDocument>
#include <QJsonObject>
#include <QJsonArray>
#include <QScopeGuard>
#include "Develop/brushstamp.h"
#include "Develop/Layers/layerassets.h"
#include "Develop/objectmask.h"
#include "Develop/objecttrace.h"
#include "Utilities/segmenter.h"
#include "Develop/fillspot.h"
#include "Develop/maskfalloff.h"
#include "Develop/beammask.h"
#include "Develop/rangemask.h"
#include "Develop/subjectmask.h"
#include "Develop/skymask.h"
#include "Develop/depthmask.h"
#include "Develop/lightshadow.h"

#define CLIPBOARD_IMAGE_NAME		"clipboard.png"
#define ROUND(x) (static_cast<int>((x) + 0.5))
//#define ROUND(x) ((int) ((x) + 0.5))
#define MAX(a, b) ((a) > (b) ? (a) : (b))
#define MIN(a, b) ((a) < (b) ? (a) : (b))

/*  COORDINATE SPACES

The image is an item on the scene and the view is a viewport of the scene.

The view scaling is controlled by the zoomFactor.  When zoomFactor = 1
the view is at 100%, the same as the original image.

Moving is accomplished by adjusting the viewport scrollbars.

*/

ImageView::ImageView(QWidget *parent,
                     QWidget *centralWidget,
                     Metadata *metadata,
                     DataModel *dm,
                     ImageCacheData *icd,
                     Selection *sel,
                     IconView *thumbView,
                     InfoString *infoString,
                     bool isShootingInfoVisible,
                     bool isRatingBadgeVisible,
                     int classificationBadgeDiam,
                     int infoOverlayFontSize):

                     QGraphicsView(centralWidget)
{
    if (G::isLogger) G::log("ImageView::ImageView");

    this->mainWindow = parent;
    setObjectName("ImageView");
//    this->centralWidget = centralWidget;
    this->metadata = metadata;
    this->dm = dm;
    this->icd = icd;
    this->sel = sel;
    this->thumbView = thumbView;
    this->infoString = infoString;
    this->classificationBadgeDiam = classificationBadgeDiam;
    cropCursor = buildCropCursor();
    levelCursor = buildLevelCursor();
    dropperCursor = buildDropperCursor();
    dropperTimer = new QTimer(this);
    dropperTimer->setInterval(40);
    connect(dropperTimer, &QTimer::timeout, this, &ImageView::holdDropper);
    pixmap = new Pixmap(this, dm, metadata);

    LayerTool::Canvas canvas;
    canvas.toView = [this](QPointF n) { return photoNormToView(n); };
    canvas.toNorm = [this](QPointF v) { return viewToPhotoNorm(v); };
    canvas.frame  = [this] { return layerFrame; };
    canvas.update = [this] { viewport()->update(); };
    canvas.onPicture = [this](QPointF v) {
        QPointF n;
        return displayedNormAt(v.toPoint(), n);
    };
    layerCanvas = new LayerTool(canvas, this);
    connect(layerCanvas, &LayerTool::colorWanted, this, [this](QPointF at) {
        QPointF n;                          // of the picture shown, so with its crop
        if (displayedNormAt(at.toPoint(), n)) emit paintColorWanted(n.x(), n.y());
    });
    /* Only if decoded, which they are once the layer has been drawn: a press never waits
       for a file. */
    layerCanvas->packedStrokes = [this](const QString &asset) {
        return LayerAssets::IsLoaded(currentImagePath, asset)
                   ? LayerAssets::Strokes(currentImagePath, asset)
                   : std::shared_ptr<const LayerStrokes::List>();
    };
    itemCanvas = new ItemPicker(canvas, this);

    canvas.frame = [this] { return maskNormFrameSize(); };
    selectCanvas = new SelectionTool(canvas, this);
    connect(selectCanvas, &SelectionTool::opStarted, this, &ImageView::maskOpActionStarted);
    connect(selectCanvas, &SelectionTool::drawing, this, &ImageView::maskStrokeStateChanged);
    connect(selectCanvas, &SelectionTool::shaped, this,
            [this](const QString &params, bool done) {
        /* As a handle drag: throttled while it moves, and always sent when it ends. */
        if (!done) { maskEmitLiveGeometry(LiveEmit::Selection); return; }
        maskStrokeLiveClock.invalidate();
        emit maskGeometryChanged(params);
    });

    canvas.pictureInView = [this]() -> QRectF {
        if (!pmItem) return viewport()->rect();
        const QRectF photo = mapFromScene(pmItem->mapToScene(pmItem->boundingRect()))
                                 .boundingRect();
        const QRectF seen = photo & QRectF(viewport()->rect());
        return seen.isEmpty() ? QRectF(viewport()->rect()) : seen;
    };
    lightCanvas = new LightTool(canvas, this);
    connect(lightCanvas, &LightTool::opStarted, this, &ImageView::maskOpActionStarted);
    connect(lightCanvas, &LightTool::shaped, this,
            [this](const QString &params, bool done) {
        maskRangeParams = params;               // the tint, drawn from these, follows
        maskRangePreview = QImage();
        if (!done) { maskEmitLiveGeometry(LiveEmit::Light); return; }
        maskStrokeLiveClock.invalidate();
        emit maskGeometryChanged(params);
    });

    scene = new QGraphicsScene();
    scene->setObjectName("Scene");

    pmItem = new ScaledPixmapItem;
    pmItem->setBoundingRegionGranularity(1);
    pmItem->setOpacity(1.0);
    scene->addItem(pmItem);

    setAcceptDrops(true);
    pmItem->setAcceptDrops(true);
    setAttribute(Qt::WA_TranslucentBackground);
    setTransformationAnchor(QGraphicsView::AnchorUnderMouse);
    setRenderHints(QPainter::Antialiasing | QPainter::SmoothPixmapTransform);
    setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    setVerticalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    setScene(scene);

    /* Hover moves (no button) are needed for the Develop scopes' live cursor readout. */
    setMouseTracking(true);
    viewport()->setMouseTracking(true);

    cursorIsHidden = false;
    moveImageLocked = false;
    infoOverlay = new DropShadowLabel(this);
    infoOverlay->setStyleSheet("font-size: " + QString::number(infoOverlayFontSize) + "pt;");
    infoOverlay->setVisible(false);
    // infoOverlay->setVisible(isShootingInfoVisible);
    infoOverlay->setAttribute(Qt::WA_TranslucentBackground, true);
    infoOverlay->setAttribute(Qt::WA_TransparentForMouseEvents, true);

    // title included in infoLabel, but might want to separate
    titleDropShadow = new DropShadowLabel(this);
    titleDropShadow->setVisible(isShootingInfoVisible);
    titleDropShadow->setAttribute(Qt::WA_TranslucentBackground);

    classificationLabel = new ClassificationLabel(this);
    classificationLabel->setAlignment(Qt::AlignCenter);
    classificationLabel->setVisible(isRatingBadgeVisible);

    QGraphicsOpacityEffect *infoEffect = new QGraphicsOpacityEffect;
    infoEffect->setOpacity(0.8);
    infoOverlay->setGraphicsEffect(infoEffect);

    rubberBand = new QRubberBand(QRubberBand::Rectangle, this);
    isRubberBand = false;

    /* Focus predictor. focus_point_model.onnx is one of the two models still BUNDLED
       inside the app (it loads here, eagerly, before any user action -- an on-demand
       model would mean a download prompt at launch), so ModelStore::path always
       resolves it. Routed through ModelStore anyway so there is one answer to
       "where is model X?" rather than nine inlined applicationDirPath() calls. */
    QString focusPointModelPath = ModelStore::path(ModelStore::Model::FocusPoint);
    int imageSize = 512;
    focusPredictor = new FocusPredictor(focusPointModelPath, imageSize);

    // not being used (hide / reveal cursor)
    mouseMovementTimer = new QTimer(this);
    // used to set isMouseDrag
    mouseMovementElapsedTimer = new QElapsedTimer;
    // connect(mouseMovementTimer, SIGNAL(timeout()), this, SLOT(monitorCursorState()));

    /* The Replace panel's Size slider shows the brush ring at the view centre while it
       moves (previewSpotBrushSize); this ends the preview once the slider rests. */
    spotSizePreviewTimer.setSingleShot(true);
    spotSizePreviewTimer.setInterval(900);
    connect(&spotSizePreviewTimer, &QTimer::timeout, this, [this]{
        spotSizePreviewOn = false;
        viewport()->update();
    });

    // mouse wheel is spinning
    wheelTimer.setSingleShot(true);
    connect(&wheelTimer, &QTimer::timeout, this, &ImageView::wheelStopped);

    // scroll event - pan scene when zoomed
    connect(horizontalScrollBar(), &QScrollBar::valueChanged,
            this, &ImageView::scrollChange);
    connect(verticalScrollBar(), &QScrollBar::valueChanged,
            this, &ImageView::scrollChange);


    // mouseZoomFit = true;
    isMouseDrag = false;
    isLeftMouseBtnPressed = false;
    isMouseDoubleClick = false;
    G::isFirstImageNewInstance = true;
    isBusy = false;
}

bool ImageView::loadImage(QString fPath, bool replace, QString src)
{
/*
    All image decoding and loading into memory happens in ImageCache in a separate thread
    to maximise performance.  This function scales the loaded image in a graphicsView.

    The image shown in ImageView is always the current image.

    Flow:

        • Event triggers MW::fileSelectionChange (click on thumbnail, next, etc)
            • This function is called
                • Nothing happens if image not cached, otherwise scaled and shown
            * Image path is sent to Image Cache
                • If not cached then add to cache
                * If it is the current image then signal this function

    Slideshow: The image cache is not used.  Each image in the slideshow is loaded here.
*/
    isLoadingImage = true;
    QString srcFun = "ImageView::loadImage";
    bool isDebug = false;
    bool isCurrent = (fPath == currentImagePath);

    if (isDebug)
    {
        qDebug() << srcFun
         << "sfRow =" << dm->proxyRowFromKey(fPath, srcFun)
         << "G::isFirstImageNewInstance =" << G::isFirstImageNewInstance
         << "isCurrent =" << isCurrent
         << "replace =" << replace
         << "G::isEmbellish =" << G::isEmbellish
         << " Src:" << src
         << fPath
            ; //*/
    }
    if (G::isLogger || G::isFlowLogger)
    {
        QString row = "row = " + QString::number(dm->proxyRowFromKey(fPath));
        G::log(srcFun, row + " Src:" + src +
               " G::isFirstImageNewInstance = " + QVariant(G::isFirstImageNewInstance).toString() +
               " " + fPath);
    }

    // ignore if result of remote operation
    if (G::isRemote) {
        isLoadingImage = false;
        if (isDebug) qDebug() << srcFun << "quit because G::isRemote = true";
        return false;
    }

    // No folder selected yet
    if (!fPath.length()) {
        isLoadingImage = false;
        if (isDebug) qDebug() << srcFun << "quit because !fPath.length()";
        return false;
    }

    /*  Already displayed -- only when the loupe really shows this image's full pixels
        (LoupeShown::canSkipLoad), not merely because currentImagePath still names it
        after a miss painted nothing. */
    if (loupeShown.canSkipLoad(fPath, replace)) {
        isLoadingImage = false;
        if (isDebug) qDebug() << srcFun << "quit because already showing full image";
        return true;
    }

    // a real load supersedes a Browse compare (showCompare)
    dropCompare();

    // do not load image if triggered by embellish remote export
    if (G::isProcessingExportedImages) {
        // qDebug() << "WARNING" << "ImageView::loadImage" << "Processing exported images";
        QString msg = "Processing exported images.  Canceled loadImage.";
        G::issue("Warning", msg, srcFun);
        isLoadingImage = false;
        if (isDebug) qDebug() << srcFun << "quit because G::isProcessingExportedImages";
        return false;
    }

    // set busy in case tryAgain attempt after already moved on to another image
    isBusy = true;
    bool isLoaded = false;

    /* A plain (non-develop) load shows the image as it is, with no geometry stage: drop
       the previous image's crop/straighten/warp so the mask overlays do not keep mapping
       through it. A develop render pushes the real one back (MW::setDevelopGeometry). */
    setDevelopGeometry(Geometry(), QSize());     // no-op when already identity

    /*  SLIDESHOW: NEVER A BLANK SLIDE, NEVER A DEVELOP.

        A slide the ImageCache already holds is shown from it below, like any loupe load
        -- the cache reads ahead in sequential order, and in Preview mode (MW::slideShow
        leaves Develop for the show) it serves the devPreview or the embedded JPEG, never
        a sensor decode. This branch is only the MISS: decode the best available preview
        here and now rather than wait (random order runs with the cache off). It used to
        run on every slide, a full synchronous decode even when the cache had the image,
        and always from the camera JPEG, ignoring a devPreview. */
    QImage slideCached;
    if (G::isSlideShow && !(icd->get(fPath, slideCached) && !slideCached.isNull())) {
        // check metadata loaded for image (might not be if random slideshow)
        int dmRow = dm->rowFromKey(fPath);
        if (dmRow == -1) {
            isLoadingImage = false;
            return false;
        }
        if (dm->index(dmRow, G::MetadataStatusColumn).data().toInt() != G::MetaLoaded) {
            QFileInfo fileInfo(fPath);
            if (metadata->loadImageMetadata(fileInfo, dmRow, dm->instance, true, true, false, true, "ImageView::loadImage")) {
                dm->addMetadataForItem(metadata->m, srcFun); // rgh investigate warning (QVariant issue probably)
            }
            else {
                G::issueDedup("Warning",
                              "Slideshow metadata load failed",
                              srcFun, dmRow, fPath);
            }
        }

        QImage slide;
        if (fPath == slidePrefetchKey && !slidePrefetchImage.isNull())
            slide = slidePrefetchImage;
        else
            slide = SlidePreview::decode(SlidePreview::gather(dm, metadata, fPath));
        slidePrefetchKey.clear();
        slidePrefetchImage = QImage();
        if (slide.isNull()) pixmap->load(fPath, slide, srcFun);   // TIFF, HEIC, ...
        isLoaded = !slide.isNull();

        if (isLoaded) {
            QSize logical;      // a reduced devPreview stands for the full image
            const QStringList wh =
                slide.text(DevPreviewCache::kDisplaySizeText).split('x');
            if (wh.size() == 2) logical = QSize(wh.at(0).toInt(), wh.at(1).toInt());
            pmItem->setTransformationMode(Qt::SmoothTransformation);
            pmItem->setPixmapScaled(QPixmap::fromImage(slide), logical);
            isBusy = false;
        }
        else {
            G::issueDedup("Error",
                          "Slideshow pixmap load failed",
                          srcFun, dmRow, fPath);
            // set null pixmap
            QPixmap nullPm;
            pmItem->setPixmap(nullPm);
            const LoupeShown::Kind before = loupeShown.state();
            loupeShown.clear();      // the slideshow load failed: nothing is up
            placeholderChipCheck(before);
            isLoadingImage = false;
            return false;
        }
    }

    /* Get cached image. Must check if image has been cached before calling
    icd->imCache.find(fPath, image) to prevent a mismatch between the fPath index and the
    image in icd->imCache hash table. Also must check in case where an ejected drive has
    resulted in clearing icd->cacheItemList. */

    int sfRow = dm->proxyRowFromKey(fPath, srcFun);
    if (sfRow == -1 || sfRow >= dm->sf->rowCount()) {
        isLoadingImage = false;
        return false;
    }

    /*  ONE LOCKED LOOKUP, AND A NULL IMAGE IS A MISS.

        This was icd->contains(fPath) followed by icd->imCache.value(fPath) -- two
        separate locks with the GUI thread's own code between them, while the ImageCache
        thread trims the same hash. Losing that race handed back a default-constructed
        QImage, which was then set as the pixmap with isLoaded = TRUE: a blank loupe
        reported as a successful load, and nothing further to repair it because
        refreshViewsOnCacheChange only reloads on a cache CHANGE. The unguarded read was
        also a genuine data race against a rehash.

        A null image can also be in the cache legitimately -- see
        ImageCache::nullInImCache, which exists to find and re-queue them -- so the null
        test is needed whether or not a trim raced. Treating it as a miss lets the normal
        repair path run. */
    /* A slideshow hit was already fetched above: reuse it, so a trim in between cannot
       turn the hit the slideshow branch skipped on into a blank slide. */
    QImage cached = slideCached;
    if (!cached.isNull() || (icd->get(fPath, cached) && !cached.isNull())) {
        if (isDebug)
            qDebug() << srcFun + "  row =" << sfRow << fPath;

        /* A reduced or capped devPreview is presented at the size of the picture it
           stands for, so zoom is in image pixels (DevPreviewCache::kDisplaySizeText).
           Pixel reads go through imageToPixmap, as for the Develop proxy. */
        QSize logical;
        const QStringList wh =
            cached.text(DevPreviewCache::kDisplaySizeText).split('x');
        if (wh.size() == 2) logical = QSize(wh.at(0).toInt(), wh.at(1).toInt());
        pmItem->setTransformationMode(Qt::SmoothTransformation);
        pmItem->setPixmapScaled(QPixmap::fromImage(cached), logical);
        isLoaded = true;
        if (isDebug)
            qDebug() << srcFun
                     << "w =" << pmItem->pixmap().width()
                     << "h =" << pmItem->pixmap().height()
                     << "isNull =" << pmItem->pixmap().isNull()
                     << fPath;
    }
    else {
        if (G::isIngestProbe && cached.isNull() && icd->contains(fPath))
            IngestProbe::Instance().NoteHollowCacheHit();
        if (isDebug)
            qDebug() << srcFun << "isCached = false";
    }

    /* When the program is opening or resizing it is possible this function could be
    called before the central widget has been fully defined, and has a small default
    size. If that is the case, ignore, as the function will be called again. Also
    ignore if the image failed to be loaded into the graphics scene. */
    if (isLoaded) {
        /* important to keep currentImagePath. It is used to check if there isn't an
        image (when currentImagePath.isEmpty() == true) - for example when no folder
        has been chosen or the same image is being reloaded. It is also used by
        Embellish. */
        currentImagePath = fPath;
        const LoupeShown::Kind before = loupeShown.state();
        loupeShown.noteHit(fPath);
        placeholderChipCheck(before);
        pmItem->setVisible(true);
        // prevent the viewport scrolling outside the image
        setSceneRect(scene->itemsBoundingRect());
        // setSceneRect(pmItem->boundingRect());

        updateShootingInfo();

        /* Restore the zoom/pan captured at navigation (loadImageInterim) when the clean
           develop image lands after the interim preview, so it doesn't jump to fit. Falls
           through to the normal fit logic for every other load (no capture matches). */
        if (!applyDevelopCapturedView()) {
            /* Coming off an interim preview without a capture to consume: put zoom back
               into full size terms (see loadImageInterim). */
            if (!isFit && interimZoomScale > 0) zoom /= interimZoomScale;
            interimZoomScale = 1.0;
            /* If this is the first image in a new folder, and the image is smaller than
            the canvas (central widget window) set the scale to fit window, do not scale
            the image beyond 100% to fit the window.  */
            zoomFit = getFitScaleFactor(rect(), pmItem->boundingRect());
            /* If first item in DataModel is a video then zoom has not been set yet but
               G::isFirstImageNewInstance may be false */
            if (G::isFirstImageNewInstance || zoom < 0.1) {
                isFit = true;
                G::isFirstImageNewInstance = false;
            }
            if (isFit) {
                setFitZoom();
            }
            scale(true);    // isNewImage == true
        }

        /* send signal to Embel::build (with new image), blank first parameter means
           local vs remote (ie exported from lightroom to embellish)  */
        if (G::isEmbellish) emit embellish("", "ImageView::loadImage");
        else pmItem->setGraphicsEffect(nullptr);

        // qDebug() << "ImageView::loadImage panToFocus =" << panToFocus;

        // focus prediction
        if (panToFocus) {
            predictPanToFocus();
        }

        // the scene reset above dropped the crop tool's pan room
        shownFrame = (G::operationMode == G::OperationMode::Develop)
                     ? ShownFrame::Decode : ShownFrame::BrowseDecode;
        cropRestorePanRoom();
        cropUpdateCanvasReady();

        // update viewpoint box in IconViewDelegate
        bool adjustCenter = panToFocus;
        bool refresh = false;
        // showNormalizedViewport(adjustCenter, refresh, srcFun);
    }

    isBusy = false;

    if (isLoaded) {
        isLoadingImage = false;
        return true;
    }
    else {
        if (isDebug)
            qDebug() << "ImageView::loadImage isLoaded = false";
        /*  A miss on the image already on screen keeps what is shown: the Develop
            interim stand-in, or the full image when a forced reload (replace) finds it
            gone from the cache -- an invalidation or a late refresh. Blanking it would
            show black until the decode lands, which repaints it. Any other miss shows
            nothing, and says so (LoupeShown). */
        const LoupeShown::Kind before = loupeShown.state();
        const bool keepShown = loupeShown.noteMiss(fPath);
        placeholderChipCheck(before);
        if (keepShown) {
            isLoadingImage = false;
            return false;
        }
        // set null pixmap
        QPixmap nullPm;
        pmItem->setPixmap(nullPm);
        /*
        qDebug() << "ImageView::loadImage failed"
                 << "isFirstImageNewInstance =" << isFirstImageNewInstance
                 << "row =" << sfRow; //*/
        isLoadingImage = false;
        return false;
    }
}

bool ImageView::loadImageInterim(QString fPath, const QImage &substitute)
{
/*
    Show the embedded JPG preview immediately as a placeholder while the slow
    scene-linear RAW decode runs (Develop mode). The caller (MW::fileSelectionChange)
    reaches here only on a genuine image-cache miss, so this fills the otherwise-blank
    loupe until the developed image lands (MW::refreshViewsOnCacheChange -> loadImage).
    Sourced from the embedded JPG (Pixmap::load), not the sensor decode, so it is cheap
    -- or from `substitute`, the cached develop preview, when the caller has one.
    The real load runs with replace=true and refits, so this need not leave the fit
    machinery in any special state. Returns false (shows nothing) if the preview can't
    be read, preserving prior behaviour.
*/
    if (G::isLogger) G::log("ImageView::loadImageInterim", fPath);
    if (fPath.isEmpty()) return false;

    /* A cached develop preview, when we have one, is strictly better than the camera's
       embedded JPG: it is what the image actually looks like with the user's edits. Both
       are low-resolution stand-ins, so the framing maths below is unchanged. */
    QImage preview = substitute;
    if (preview.isNull()) {
        if (!pixmap->load(fPath, preview, "ImageView::loadImageInterim") || preview.isNull())
            return false;
    }

    /* Capture the zoom/pan in effect (from the outgoing image) BEFORE the pixmap swap, so
       the developed image can restore it -- see setDevelopPreview. MW normally captures
       before calling here; only capture if it did not (the live scroll state is still
       that of the outgoing image at this point). */
    dropCompare();      // a real load supersedes a Browse compare
    if (developCaptureForPath != fPath) captureDevelopView(fPath);

    /* Reframing the interim preview must not overwrite the capture. */
    developCaptureLocked = true;

    currentImagePath = fPath;
    const LoupeShown::Kind before = loupeShown.state();
    loupeShown.noteInterim(fPath);
    placeholderChipCheck(before);
    pmItem->setPixmap(QPixmap::fromImage(preview));
    pmItem->setVisible(true);
    setSceneRect(scene->itemsBoundingRect());

    updateShootingInfo();

    /* Mirror loadImage's fit logic so the placeholder is framed like the real image. */
    const qreal fullZoomFit = zoomFit;      // fit zoom of the full size image being left
    zoomFit = getFitScaleFactor(rect(), pmItem->boundingRect());
    /* The preview is a fraction of the sensor resolution, so the same zoom number would
       show much more of the picture (and could even make the placeholder unscrollable,
       swallowing a pan). Scale the zoom by the change in fit zoom -- the ratio of the
       image dimensions -- so the placeholder frames the same content as the developed
       image will. Divided back out in refreshDevelopCapture. */
    if (fullZoomFit > 0 && zoomFit > 0) interimZoomScale = zoomFit / fullZoomFit;
    else interimZoomScale = 1.0;
    if (!isFit) zoom *= interimZoomScale;
    if (G::isFirstImageNewInstance || zoom < 0.1) {
        isFit = true;
        G::isFirstImageNewInstance = false;
        developCaptureIsFit = true;   // first image in folder -> fit, no view to restore
    }
    if (isFit) setFitZoom();
    scale(true);
    if (!isFit && isScrollable) setScrollBars(developCaptureScrollPct);   // keep the pan
    pmItem->setGraphicsEffect(nullptr);
    shownFrame = substitute.isNull() ? ShownFrame::Embedded : ShownFrame::DevPreview;
    cropRestorePanRoom();           // the scene reset above dropped the crop's pan room
    cropUpdateCanvasReady();
    developCaptureLocked = false;   // resume tracking (thumb click pan, zoom, scroll)
    return true;
}

bool ImageView::loadImagePlaceholder(const QString &fPath, const QImage &thumb,
                                     QSize fullSize)
{
/*
    A MISS IS NOT BLACK (C16, Documentation 4.4.14). Every fast arrow past the cache
    used to paint an empty pixmap until the decode landed. The thumbnail is already in
    memory (IconStore), so show that, scaled up, instead.

    It is presented at the full image's size (ScaledPixmapItem holds the small pixmap
    and stretches it at paint time), so the fit zoom, a 1:1 zoom and the pan are all in
    full-image terms and nothing jumps when the real image replaces it. Only the long
    side is taken from the metadata, and the aspect from the thumbnail, which is
    already oriented; without a size the thumbnail's own is used and fit scales it.

    G::isFirstImageNewInstance is left for the real load, which owns the first-image
    framing. LoupeShown says Placeholder, so loadImage never skips the real pixels.
*/
    if (G::isLogger) G::log("ImageView::loadImagePlaceholder", fPath);
    if (fPath.isEmpty() || thumb.isNull()) return false;

    dropCompare();      // a real load supersedes a Browse compare

    QSize logical = thumb.size();
    const int longFull = qMax(fullSize.width(), fullSize.height());
    const int longThumb = qMax(thumb.width(), thumb.height());
    if (longThumb > 0 && longFull > longThumb)
        logical = thumb.size().scaled(longFull, longFull, Qt::KeepAspectRatio);

    currentImagePath = fPath;
    const LoupeShown::Kind before = loupeShown.state();
    loupeShown.notePlaceholder(fPath);
    placeholderChipCheck(before);
    pmItem->setTransformationMode(Qt::SmoothTransformation);
    pmItem->setPixmapScaled(QPixmap::fromImage(thumb), logical);
    pmItem->setVisible(true);
    shownFrame = ShownFrame::None;   // a thumbnail: its geometry is not known here
    cropUpdateCanvasReady();
    setSceneRect(scene->itemsBoundingRect());

    updateShootingInfo();

    // full-image terms: undo an interim's zoom scaling (see loadImageInterim)
    if (!isFit && interimZoomScale > 0) zoom /= interimZoomScale;
    interimZoomScale = 1.0;
    zoomFit = getFitScaleFactor(rect(), pmItem->boundingRect());
    if (G::isFirstImageNewInstance || zoom < 0.1) isFit = true;
    if (isFit) setFitZoom();
    scale(true);
    pmItem->setGraphicsEffect(nullptr);
    cropRestorePanRoom();
    return true;
}

void ImageView::captureDevelopView(const QString &fPath)
{
/*
    Remember the view (fit / zoom / scroll fraction) for a Develop navigation to fPath.
    Called before the outgoing image is replaced, so the live scroll fraction still
    describes the view the user is looking at. The capture is subsequently kept in step
    with the live view by refreshDevelopCapture until the developed image arrives and
    applyDevelopCapturedView consumes it.
*/
    if (G::isLogger) G::log("ImageView::captureDevelopView", fPath);
    developCaptureForPath.clear();
    if (fPath.isEmpty()) return;
    /* First image in a new folder starts at fit -- there is no view to carry over, and a
       capture would pre-empt the fit logic in loadImage. */
    if (G::isFirstImageNewInstance) return;
    developCaptureForPath = fPath;
    developCaptureIsFit = isFit;
    developCaptureZoom = zoom;
    developCaptureScrollPct = isScrollable ? getScrollPct() : scrollPct;
}

void ImageView::refreshDevelopCapture()
{
/*
    Track the live view while the Develop decode for the captured image is in flight.

    Navigation in Develop mode shows the embedded JPG placeholder first, and the user
    (or a thumbnail click, which arrives on mouse release, after the selection change)
    can pan or zoom that placeholder. Without this the developed image would land and
    restore the pre-navigation view, undoing the pan.
*/
    if (developCaptureLocked || isLoadingImage) return;
    if (developCaptureForPath.isEmpty() || developCaptureForPath != currentImagePath) return;
    developCaptureIsFit = isFit;
    developCaptureZoom = interimZoomScale > 0 ? zoom / interimZoomScale : zoom;
    developCaptureScrollPct = isScrollable ? getScrollPct() : scrollPct;
}

void ImageView::setDevelopPreview(const QImage &image, QSize displaySize)
{
/*
    Replace the displayed pixmap with an already-rendered Develop preview. The DISPLAYED
    dimensions match the current image's (only the pixels differ), so we swap the pixmap
    and leave zoom / fit / scene rect untouched -- no refit, no scale reset. Called on the
    GUI thread from MW::renderDevelopPreview while the user drags a Develop slider.

    The interactive tick renders a screen-resolution PROXY. It used to be upscaled to the
    full dimensions by the caller so this "same dimensions" contract held -- a ~200 MB
    QImage::scaled plus QPixmap::fromImage per tick on a 50 MP file. Now the caller passes
    the full size as displaySize and ScaledPixmapItem presents THAT to the scene while
    holding the small pixmap, stretching it once at paint time. Everything downstream
    still sees full image coordinates, so no overlay, hit test or zoom maths changes.
*/
    if (G::isLogger) G::log("ImageView::setDevelopPreview");
    if (image.isNull()) return;
    setDevelopPreviewPixmap(QPixmap::fromImage(image), displaySize);
}

void ImageView::setDevelopPreviewPixmap(const QPixmap &pm, QSize displaySize)
{
    if (pm.isNull()) return;
    const QSize shown = (displaySize.isValid() && !displaySize.isEmpty()) ? displaySize
                                                                          : pm.size();
    /* Compare what the scene SEES, not what the pixmap holds -- a proxy tick changes the
       pixmap size constantly while the displayed size stays put. */
    const QSize oldSize = pmItem->displaySize();
    const bool sizeChanged = (shown != oldSize);
    /*  IS THE FRAME ON SCREEN OUR OWN LAST RENDER OF THIS IMAGE? Then a size change is a
        RE-RENDER -- the raw engine or the Apple decoder version switched, and the
        decoders crop the sensor a few pixels differently (D850: Winnow 8288 x 5520,
        Core Image 8256 x 5504) -- not a new image, and the view the user is in stays.
        It used to re-fit unless a navigation capture happened to exist for the image,
        which the first image after a folder load never has: a re-render at 100% came
        back at fit. The pixmap's cacheKey is the proof, as every other path that
        replaces the pixmap (loadImage, the interim placeholder) changes it. */
    const bool reRender = sizeChanged && !developShownPath.isEmpty()
                          && developShownPath == currentImagePath
                          && pmItem->pixmap().cacheKey() == developShownKey;
    const bool liveIsFit = isFit;
    const qreal liveZoom = zoom;
    const QPointF livePan = isScrollable ? getScrollPct() : scrollPct;
    /* Mid-drag the proxy is stretched fast (matching the old FastTransformation upscale);
       a full-res render needs no stretch at all. */
    pmItem->setTransformationMode(shown == pm.size() ? Qt::SmoothTransformation
                                                     : Qt::FastTransformation);
    pmItem->setPixmapScaled(pm, shown);
    pmItem->setVisible(true);
    shownFrame = ShownFrame::Render;     // geometry: developGeom (setDevelopGeometry)
    // the render of the image whose stand-in was up: the loupe now shows the real thing
    {
        const LoupeShown::Kind before = loupeShown.state();
        loupeShown.noteRender(currentImagePath);
        placeholderChipCheck(before);
    }
    developShownPath = currentImagePath;
    developShownKey = pmItem->pixmap().cacheKey();
    if (sizeChanged) {
        imAspect = shown.height() ? double(shown.width()) / shown.height() : 1.0;
        const double oldAspect =
            oldSize.height() ? double(oldSize.width()) / oldSize.height() : 0.0;
        const bool aspectSame = oldAspect > 0.0 && qAbs(imAspect - oldAspect) < 0.01;
        /* A re-render of the image on screen, same framing: keep the live view. Fit
           re-fits to the new size; a zoom keeps its number (100% stays 100%) and the
           pan keeps its fraction. */
        if (aspectSame && reRender) {
            developCaptureLocked = true;    // not a user reframing to track
            setSceneRect(scene->itemsBoundingRect());
            zoomFit = getFitScaleFactor(rect(), scene->itemsBoundingRect());
            isFit = liveIsFit;
            if (isFit) setFitZoom();
            else zoom = liveZoom;
            scale();
            if (!isFit && isScrollable) setScrollBars(livePan);
            developCaptureLocked = false;
        }
        /* Same framing, higher res AND a captured view for this image: the demosaic
           finished and the developed image is replacing the interim preview -- restore
           the captured zoom/pan so it doesn't jump. Otherwise (aspect changed = crop
           applied/removed, or no capture) treat like a new image and re-fit. */
        else if (!(aspectSame && applyDevelopCapturedView())) {
            interimZoomScale = 1.0;     // full size image again
            resetFitZoom();
        }
        /* Both refits shrink the scene rect to the image, which removes the crop tool's
           pan room. Opening the crop on an already-cropped image does exactly this: the
           render arrives at the full frame, after beginCropEdit. */
        cropRestorePanRoom();
    }
    cropUpdateCanvasReady();             // the crop overlay's canvas may just have landed
}

void ImageView::showCompare(const QImage &image, const QString &label)
{
/*
    Put the current image's OTHER picture on the loupe (see the header). The first call
    keeps what is displayed, so a second showCompare (Camera after Developed, say) still
    restores the cached picture, not the previous compare.

    Presented at the WIDTH of the picture it stands in for, in its own aspect: an embedded
    preview is usually a fraction of the cached image's size, and showing it at its pixel
    size would refit the loupe and lose the zoom. Same aspect (most images) = same
    displayed size, so setDevelopPreview swaps pixels and the view does not move; a
    cropped Developed against an uncropped Camera changes the aspect and refits.
*/
    if (G::isLogger) G::log("ImageView::showCompare", label);
    if (image.isNull() || currentImagePath.isEmpty() || !pmItem) return;
    if (compareShownLabel.isEmpty()) {
        compareSavedPixmap = pmItem->pixmap();
        compareSavedSize = pmItem->displaySize();
        comparePath = currentImagePath;
        compareSavedShownPath = developShownPath;
        compareSavedShownKey = developShownKey;
    }
    QSize shown = image.size();
    if (compareSavedSize.width() > 0 && image.width() > 0) {
        shown = QSize(compareSavedSize.width(),
                      qRound(double(compareSavedSize.width()) * image.height()
                             / image.width()));
        if (qAbs(shown.height() - compareSavedSize.height()) <= 1) shown = compareSavedSize;
    }
    setDevelopPreview(image, shown);
    // a whole picture, not a drag proxy: always smooth
    pmItem->setTransformationMode(Qt::SmoothTransformation);
    compareShownLabel = label;
}

void ImageView::endCompare()
{
    if (G::isLogger) G::log("ImageView::endCompare");
    if (compareShownLabel.isEmpty()) return;
    const QString path = comparePath;
    const QPixmap pm = compareSavedPixmap;
    const QSize size = compareSavedSize;
    const QString shownPath = compareSavedShownPath;
    const qint64 shownKey = compareSavedShownKey;
    dropCompare();
    if (path != currentImagePath || pm.isNull() || !pmItem) return;

    if (pmItem->displaySize() == size) {
        // same framing: swap the pixmap back, the view stays exactly where it is
        pmItem->setTransformationMode(pm.size() == size ? Qt::SmoothTransformation
                                                        : Qt::FastTransformation);
        pmItem->setPixmapScaled(pm, size);
    }
    else {
        // the compare changed the aspect; let setDevelopPreview reframe
        setDevelopPreview(pm.toImage(), size);
    }
    developShownPath = shownPath;
    developShownKey = shownKey;
}

void ImageView::dropCompare()
{
    compareShownLabel.clear();
    comparePath.clear();
    compareSavedPixmap = QPixmap();
    compareSavedSize = QSize();
    compareSavedShownPath.clear();
    compareSavedShownKey = 0;
}

QPointF ImageView::imageToPixmap(const QPointF &imagePt) const
{
/*
    Image (== pmItem item) coordinates -> coordinates in the pixmap actually held.

    They are the same everywhere except during a Develop drag, where the item holds a
    screen-resolution PROXY while still presenting the full image size to the scene (see
    Views/scaledpixmapitem.h). Overlay geometry, hit tests and zoom all work in image
    coordinates and need no mapping; only code that READS PIXELS out of the pixmap does.
*/
    if (!pmItem) return imagePt;
    const QSize disp = pmItem->displaySize();
    const QSize pm   = pmItem->pixmap().size();
    if (disp.isEmpty() || pm.isEmpty() || disp == pm) return imagePt;
    return QPointF(imagePt.x() * pm.width()  / disp.width(),
                   imagePt.y() * pm.height() / disp.height());
}

bool ImageView::applyDevelopCapturedView()
{
    if (G::isLogger) G::log("ImageView::applyDevelopCapturedView");
    if (developCaptureForPath.isEmpty() || developCaptureForPath != currentImagePath)
        return false;
    developCaptureLocked = true;    // restoring: do not track our own reframing
    interimZoomScale = 1.0;         // full size image: zoom is in full size terms again
    setSceneRect(scene->itemsBoundingRect());
    zoomFit = getFitScaleFactor(rect(), scene->itemsBoundingRect());
    isFit = developCaptureIsFit;
    if (!isFit) zoom = developCaptureZoom;
    scale();                                                  // re-applies zoom per isFit
    if (!isFit && isScrollable) setScrollBars(developCaptureScrollPct);   // restore pan
    developCaptureLocked = false;
    return true;
}

/* ============================ Develop mask editing ============================

   A spatial mask tool (Linear Gradient first) is edited directly on the loupe. The dock activates
   it (beginMaskEdit) when its caption is selected; the overlay is shown only while the cursor is
   over the view (maskHover). Geometry is normalized image coords (0..1) so it is independent of
   zoom and of proxy/full render resolution. The red tint previews the mask coverage; it is purely
   an overlay here and does not touch developComposite. Linear end-handle drags rotate the
   gradient about its centre and set its Feather (the handles mark the ramp's extent, so they
   also follow the Feather slider); the centre handle (or the line) translates it.
   ----------------------------------------------------------------------------------------------- */

void ImageView::beginMaskEdit(int tool, int op, bool inverted, const QString &paramsJson, double feather)
{
    if (G::isLogger) G::log("ImageView::beginMaskEdit");
    const bool wasObjectEdit = maskEditMode && maskIsObject();
    /* Another submask with the same tool looks the same here; its outlines tell the
       canvas tool apart (SelectionTool::begin). */
    const bool sameSelection = maskEditMode && maskTool == tool
                               && selectPath == currentImagePath;
    maskTool = tool;
    maskOp = op;
    maskInverted = inverted;
    maskFeather = feather;
    /* Visibility is deliberately NOT reset here. It is the dock's call, made where the
       submask is added: the scope's FIRST submask shows the veil (nothing else on screen
       tells the user the mask exists), a later one starts hidden. See
       DevelopProperties::addMaskTool -> maskTintShowRequested / maskTintHideRequested. */
    if (!parseMaskParams(paramsJson)) {     // missing/invalid -> a sensible default
        if (maskTool == 1) { maskC = QPointF(0.5, 0.5); maskRx = 0.25; maskRy = 0.30; maskAngle = 0; }
        else if (maskTool == 0) { maskP1 = QPointF(0.5, 0.0); maskP2 = QPointF(0.5, 1.0); }
        else if (maskIsBeam()) {
            maskP1 = QPointF(0.5, 0.15); maskP2 = QPointF(0.5, 0.85);
            maskBeamWidth = BeamMask::kDefaultWidth; maskBeamTaper = 0.0;
        }
    }
    /* The panel can't measure the angle (it needs the frame's aspect), so the canvas
       reports it; every panel rebuild ends in a beginMaskEdit, so the slider follows. */
    if (maskTool == 0 || maskIsBeam()) emit maskAngleReported(maskLinearAngle());
    maskPainting = false;
    maskBrushVeilStale = false;
    maskGuide.reset();                                   // recompute the auto-mask guide for this image
    if (maskTool == 2) brushBuildBuffers(paramsJson);    // raster committed strokes into the preview
    if (maskIsObject()) {                                // Object: restore perimeter
        maskObjDrawing = false;
        maskBrushErase = false;
        const QJsonObject o = QJsonDocument::fromJson(paramsJson.toUtf8()).object();
        const QJsonArray built = o.value("strokes").toArray();
        /* Every panel rebuild ends in a beginMaskEdit with the submask's params, which
           hold only the BUILT strokes. Strokes painted since and still waiting for
           Build Mask are kept when it is the same submask on the same image (the built
           list unchanged); anything else -- another submask, image, a History step --
           starts from what the submask holds. */
        const bool keepPending = wasObjectEdit && maskObjBuiltPath == currentImagePath
                                 && built == maskObjBuilt
                                 && maskBrushStrokesJson != maskObjBuilt;
        maskObjBuilt = built;
        maskObjBuiltPath = currentImagePath;
        if (!keepPending) {
            maskBrushStrokesJson = built;
            maskBrushSize = o.value("size").toDouble(8);
        }
        maskBrushW = maskBrushH = 0;                     // force a rebuild for this image
        objEnsureBuffers();                              // re-raster + recompute closure
    }
    if (maskIsContent()) {                               // Range / Subject / Sky: build the tint
        maskRangeParams = paramsJson;
        rebuildContentPreview();
    }
    /* Segmenter: the selection so far, as JSON and as paths. The objects themselves
       (segData) are MW's to push -- it finds them, or hands over the ones it has. */
    segClear();
    if (maskIsSegmenter()) {
        segSelJson = Segmenter::selection(paramsJson);
        for (const QJsonValue &v : segSelJson) segSelPaths << Segmenter::pathFromJson(v.toObject());
        const int level = G::settings ? G::settings->value("Develop/segmenterDetail", 0).toInt() : 0;
        segLevel = std::clamp(level, 0, Segmenter::kLevels - 1);
    }
    else {
        segData.reset();
        segProgress = -1;
        segMessage.clear();
    }
    maskEditMode = true;
    selectPath = currentImagePath;
    selectCanvas->setHidden(pinsHidden);
    selectCanvas->begin(!maskIsSelection() ? SelectionTool::Off
                        : maskTool == int(MaskTool::Lasso) ? SelectionTool::Lasso
                                                           : SelectionTool::Marquee,
                        paramsJson, sameSelection);
    lightCanvas->setHidden(pinsHidden);
    if (maskIsLight()) lightCanvas->begin(paramsJson);
    else lightCanvas->end();
    /* After maskEditMode: objectBuildPending / the stroke count read it, so sent from
       the Object block above, a freshly opened built submask reported "no strokes" and
       the panel asked for an outline that was already there. */
    objNotifyPending();
    syncUnfoldedFrameNeed();
    emit maskTintAvailabilityChanged(true);
    maskHover = underMouse();        // show at once if the cursor is already over view
    maskBrushCursorOn = maskHover && (maskTool == 2 || maskIsObject());
    rangeLoupeOn = false;            // no sampling loupe until the pointer is over image
    if (maskTool == 3) setCursor(dropperCursor);   // the pipette is "in the user's hand"
    if (selectCanvas->isActive() && !spacePanOverride) setCursor(selectCanvas->cursor());
    if (lightCanvas->isActive() && !spacePanOverride) setCursor(lightCanvas->cursor());
    maskDrag = -1;
    viewport()->update();
}

void ImageView::setRefineBrushMode(int mode)
{
    if (refineBrushMode == mode) return;
    refineBrushMode = mode;
    if (maskEditMode && maskBrushCursorOn) viewport()->update();   // the cursor glyph
}

void ImageView::endMaskEdit()
{
    /* The composite tint can be shown with maskEditMode OFF (a committed-mask display, so
       it survives past editing), so ALWAYS drop it here -- else leaving Develop (dock
       hidden) would leave the red tint painted over the image. */
    const bool wasAvailable = maskTintAvailable();
    if (!scopeMaskTint.isNull()) { scopeMaskTint = QImage(); viewport()->update(); }
    setScopeMaskOutline(QImage(), false);
    setRefineAnts(QPainterPath());
    scopeHasMask = false;
    if (!maskEditMode) {
        if (wasAvailable) emit maskTintAvailabilityChanged(false);
        syncUnfoldedFrameNeed();
        return;
    }
    if (G::isLogger) G::log("ImageView::endMaskEdit");
    selectCanvas->end();
    lightCanvas->end();
    maskEditMode = false;
    maskDrag = -1;
    maskPainting = false;
    maskObjDrawing = false;
    maskBrushVeilStale = false;
    maskObjClosed = false;
    maskObjPerim.clear(); maskObjFill.clear();
    /* Strokes still waiting for Build Mask are discarded with the session, as the
       Replace tool's unreplaced paint is (endSpotEdit). */
    maskObjBuilt = QJsonArray();
    maskObjBuiltPath.clear();
    maskBrushStrokesJson = QJsonArray();
    objNotifyPending();
    maskBrushCursorOn = false;
    maskBrushPreview = QImage();
    maskBrushMain.clear(); maskBrushStroke.clear(); maskBrushW = maskBrushH = 0;
    maskRangePreview = QImage();
    maskRangeParams.clear();
    scopeMaskTint = QImage();
    rangeLoupeOn = false;
    segClear();
    segData.reset();
    segProgress = -1;
    segMessage.clear();
    /* Restore the normal loupe cursor. A tool set its own (dropper for Color Range, a
       blank cursor for Brush/Object) that mouseMoveEvent only refreshes on the next move,
       so an Esc collapse while hovering the image would otherwise leave it showing. */
    setCursor(isScrollable ? Qt::OpenHandCursor : Qt::ArrowCursor);
    emit maskTintAvailabilityChanged(false);
    viewport()->update();
    syncUnfoldedFrameNeed();
}

void ImageView::beginSpotEdit()
{
    if (G::isLogger) G::log("ImageView::beginSpotEdit");
    spotEditMode = true;
    syncUnfoldedFrameNeed();
    spotPainting = false;
    spotStrokePts.clear();
    spotPending.clear();
    notifySpotPending();
    spotStrokeErase = false;
    spotCursorOn = false;
    spotHoverPin = -1;
    spotHoverSource = -1;
    spotSourceDrag = -1;
    setCursor(Qt::BlankCursor);         // the brush-size circle IS the cursor
    viewport()->update();
}

/* Replace-tool brush size (diameter % of the long edge) per wheel pixel, and per [ / ]
   press: one nominal wheel notch (angleDelta 120 = 15 wheel pixels), so the keys step
   like a click of the wheel. */
static constexpr double kSpotSizePerWheelPx = 0.02;
static constexpr double kSpotSizeKeyStep    = 15 * kSpotSizePerWheelPx;   // 0.3

bool ImageView::spotToolKey(QKeyEvent *event)
{
/*
    The Replace tool's keys: [ / ] resize the brush; in Fill / Object Enter commits the
    pending painted area as ONE FillSpot; Esc clears pending paint first, then a second
    Esc exits the tool. In the others, which repair as they are used, both exit. Returns
    true when the key was used.

    Called from keyPressEvent AND from MW::developShortcutIntercept: the tool is usually
    chosen from the Replace menu, which leaves focus in the Develop dock, so without the
    arbiter path Esc and Enter never reached the tool until the image was clicked.
*/
    if (!spotToolWants(event)) return false;
    const int key = event->key();
    /* Held [ ] keep resizing; a held Esc or Enter acts once, its repeats swallowed. */
    if (event->isAutoRepeat() && key != Qt::Key_BracketLeft && key != Qt::Key_BracketRight)
        return true;
    if (key == Qt::Key_BracketLeft) {
        setSpotBrushSize(spotBrushSize - kSpotSizeKeyStep);
        return true;
    }
    if (key == Qt::Key_BracketRight) {
        setSpotBrushSize(spotBrushSize + kSpotSizeKeyStep);
        return true;
    }
    if (G::isEnterKey(event)) {
        if (FillSpotGeom::isPaintArea(spotReplaceMode)) commitSpotPaint();
        else if (!spotPainting) emit spotToolExited();
        return true;
    }
    if (key == Qt::Key_Escape) {
        cancelSpotPaint();
        return true;
    }
    return false;
}

void ImageView::commitSpotPaint()
{
/*
    Fill / Object: replace the pending painted area -- every stroke since the last
    commit -- as ONE FillSpot. Return/Enter (spotToolKey) and the Replace panel's
    Replace button. Nothing painted, or a stroke still in progress: nothing to do.
*/
    if (!spotEditMode || spotPainting || spotPending.isEmpty()) return;
    std::vector<FillSpotGeom::Stroke> strokes;
    strokes.reserve(spotPending.size());
    for (const SpotPendingStroke &st : spotPending) {
        FillSpotGeom::Stroke s;
        s.sizeFrac = st.size;
        s.erase    = st.erase;
        s.pts.assign(st.pts.begin(), st.pts.end());
        strokes.push_back(std::move(s));
    }
    spotPending.clear();
    notifySpotPending();
    viewport()->update();
    emit spotStrokeCommitted(FillSpotGeom::toJson(spotFeather, spotReplaceMode, strokes));
}

void ImageView::cancelSpotPaint()
{
    /* Esc and the Replace panel's Cancel: clear pending paint first; with nothing
       painted, turn the tool off. */
    if (!spotEditMode) return;
    if (!spotPending.isEmpty()) {
        spotPending.clear();
        notifySpotPending();
        viewport()->update();
        return;
    }
    emit spotToolExited();
}

bool ImageView::spotLastEnd(QPointF &end) const
{
    /* The last stroke painted: one still waiting for Return, or else the last repair. */
    if (!spotPending.isEmpty() && spotPending.last().pts.size() >= 2) {
        const QVector<double> &pts = spotPending.last().pts;
        const qsizetype k = pts.size() / 2 * 2;
        end = QPointF(pts[k - 2], pts[k - 1]);
        return true;
    }
    if (spotHasEnd) end = spotEnd;
    return spotHasEnd;
}

void ImageView::notifySpotPending()
{
    const bool has = !spotPending.isEmpty();
    if (has == spotPendingNotified) return;
    spotPendingNotified = has;
    emit spotPendingChanged(has);
}

void ImageView::setSpotBrushSize(double size)
{
    const double s = qBound(spotSizeMin(), size, 100.0);
    if (s == spotBrushSize) return;
    spotBrushSize = s;
    viewport()->update();
    emit spotBrushSizeChanged(spotBrushSize);
}

void ImageView::previewSpotBrushSize(double size)
{
    setSpotBrushSize(size);
    if (!spotEditMode || spotCursorOn) return;      // the real cursor ring shows it
    spotSizePreviewOn = true;
    spotSizePreviewTimer.start();
    viewport()->update();
}

bool ImageView::spotToolWants(const QKeyEvent *event) const
{
    /* In Fill / Object, Enter only while a painted area waits; otherwise it falls through
       to its usual action. */
    if (!spotEditMode || G::bareModifiers(event) != Qt::NoModifier) return false;
    const int key = event->key();
    if (key == Qt::Key_Escape || key == Qt::Key_BracketLeft || key == Qt::Key_BracketRight)
        return true;
    /* A held Enter's repeats are swallowed (spotToolKey) even once the first press has
       committed the paint, so they cannot fall through to Enter's global action. */
    if (G::isEnterKey(event) && event->isAutoRepeat()) return true;
    if (G::isEnterKey(event) && !FillSpotGeom::isPaintArea(spotReplaceMode)) return true;
    return G::isEnterKey(event) && !spotPainting && !spotPending.isEmpty();
}

bool ImageView::maskFeatherKeyWants(const QKeyEvent *event) const
{
    /* Shift+[ arrives as Key_BraceLeft on most layouts (the shifted character) and as
       Key_BracketLeft on some, so both are accepted. Auto-repeat too: a held key keeps
       feathering, as a held [ keeps resizing. */
    if (!maskEditMode || !(maskHasHandles() || maskIsBrush())) return false;
    if (isPaintingSky()) return false;  // a sky stroke has no feather
    if (G::bareModifiers(event) != Qt::ShiftModifier) return false;
    const int k = event->key();
    return k == Qt::Key_BraceLeft || k == Qt::Key_BraceRight
           || k == Qt::Key_BracketLeft || k == Qt::Key_BracketRight;
}

void ImageView::maskFeatherKey(const QKeyEvent *event)
{
    if (!maskFeatherKeyWants(event)) return;
    const int k = event->key();
    const bool softer = k == Qt::Key_BraceRight || k == Qt::Key_BracketRight;
    adjustMaskFeather(softer ? 5.0 : -5.0);     // ] = softer, as Lightroom
}

bool ImageView::toolHasPins() const
{
    return spotEditMode || (maskEditMode && maskHasHandles()) || !sampleMarks.isEmpty();
}

void ImageView::setToolPinsHidden(bool hidden)
{
    if (pinsHidden == hidden) return;
    if (G::isLogger) G::log("ImageView::setToolPinsHidden", hidden ? "hidden" : "shown");
    pinsHidden = hidden;
    if (hidden) {                       // nothing stays "hot" under an invisible pin
        spotHoverPin = -1;
        spotHoverSource = -1;
        if (maskEditMode && maskHasHandles() && maskDrag < 0) unsetCursor();
    }
    selectCanvas->setHidden(hidden);
    if (selectCanvas->isActive()) setCursor(selectCanvas->cursor());
    lightCanvas->setHidden(hidden);
    viewport()->update();
}

void ImageView::endSpotEdit()
{
    if (!spotEditMode) return;
    if (G::isLogger) G::log("ImageView::endSpotEdit");
    spotEditMode = false;
    spotPainting = false;
    spotCursorOn = false;
    spotSizePreviewOn = false;
    spotStrokePts.clear();
    spotPending.clear();                // uncommitted Fill paint is discarded
    notifySpotPending();
    spotStrokeErase = false;
    spotHasEnd = false;
    spotPins.clear();
    spotSources.clear();
    spotHoverSource = -1;
    spotSourceDrag = -1;
    unsetCursor();
    viewport()->update();
    syncUnfoldedFrameNeed();
}

void ImageView::beginWbPick()
{
    if (G::isLogger) G::log("ImageView::beginWbPick");
    wbPickMode = true;
    wbLoupeOn = false;                  // no panel until the pointer is over the image
    setCursor(dropperCursor);           // the dropper is now "in the user's hand"
    holdDropper();
    viewport()->update();
}

void ImageView::endWbPick()
{
    if (!wbPickMode) return;
    if (G::isLogger) G::log("ImageView::endWbPick");
    wbPickMode = false;
    wbLoupeOn = false;
    unsetCursor();
    holdDropper();                      // puts the pointer back
    viewport()->update();
}

void ImageView::beginDetailPick()
{
    if (G::isLogger) G::log("ImageView::beginDetailPick");
    detailPickMode = true;
    setCursor(Qt::CrossCursor);         // "click the patch you want to inspect"
    viewport()->update();
}

void ImageView::endDetailPick()
{
    if (!detailPickMode) return;
    if (G::isLogger) G::log("ImageView::endDetailPick");
    detailPickMode = false;
    unsetCursor();
    viewport()->update();
}

void ImageView::beginLensFocusPick()
{
    if (G::isLogger) G::log("ImageView::beginLensFocusPick");
    lensFocusPickMode = true;
    setCursor(Qt::CrossCursor);         // "click where it should be sharp"
    viewport()->update();
}

void ImageView::endLensFocusPick()
{
    if (!lensFocusPickMode) return;
    if (G::isLogger) G::log("ImageView::endLensFocusPick");
    lensFocusPickMode = false;
    unsetCursor();
    viewport()->update();
}

void ImageView::beginPointColorPick()
{
    if (G::isLogger) G::log("ImageView::beginPointColorPick");
    pointColorPickMode = true;
    setCursor(dropperCursor);           // the pipette is now "in the user's hand"
    aimColorSampleAtPointer();
}

void ImageView::endPointColorPick()
{
    if (!pointColorPickMode) return;
    if (G::isLogger) G::log("ImageView::endPointColorPick");
    pointColorPickMode = false;
    colorSampleLoupeOn = false;
    if (!developToolActive())
        setCursor(isScrollable ? Qt::OpenHandCursor : Qt::ArrowCursor);
    holdDropper();                      // puts the pointer back
    viewport()->update();
}

void ImageView::setCursor(const QCursor &cursor)
{
    /* Not while Space pans, nor over the mask chip's action line: a click there is not
       the sampler's. */
    const bool sampler = colorSampleMode && !spacePanOverride && !maskLegendActionHover;
    QGraphicsView::setCursor(sampler ? dropperCursor : cursor);
    applyCursorNow();
}

void ImageView::applyCursorNow()
{
#ifdef Q_OS_MAC
    /* Qt does it itself in the active window. underMouse: a tool can be taken up with the
       pointer over a panel, whose cursor is not ours to change. */
    if (window()->isActiveWindow() || !viewport()->underMouse()) return;
    if (const WId id = effectiveWinId()) Mac::applyCursor(id);
#endif
}

void ImageView::unsetCursor()
{
    if (colorSampleMode) setCursor(Qt::ArrowCursor);
    else {
        QGraphicsView::unsetCursor();
        applyCursorNow();
    }
}

void ImageView::beginColorSample(bool oneShot)
{
    if (G::isLogger) G::log("ImageView::beginColorSample");
    colorSampleMode = true;
    colorSampleOneShot = oneShot;
    colorSampleDrag = 0;
    setCursor(dropperCursor);
    aimColorSampleAtPointer();
}

void ImageView::aimColorSample(QPoint vp)
{
    /* The grid is there wherever a click would take a color, also on a point and while one
       is dragged: what is under the pointer is what the user is choosing. */
    QPointF shown;
    colorSampleVp = vp;
    colorSampleLoupeOn = displayedNormAt(vp, shown);
    colorSampleOver = colorSampleDrag ? colorSampleDrag
                      : colorSampleMode && !colorSampleOneShot ? sampleMarkAt(vp) : 0;
    viewport()->update();
}

void ImageView::aimColorSampleAtPointer()
{
    QPoint vp;
    colorSampleLoupeOn = false;
    colorSampleOver = 0;
    if (pointerOnPhoto(vp)) aimColorSample(vp);
    else viewport()->update();
    holdDropper();
}

bool ImageView::pointerOnPhoto(QPoint &vp, QWidget **other) const
{
    /* From the pointer's place alone. other: the window of Winnow lying over this one
       there, such as Sample Details. A popup message lets the mouse through. */
    const QPoint at = QCursor::pos();
    vp = viewport()->mapFromGlobal(at);
    const QWidgetList windows = QApplication::topLevelWidgets();
    for (QWidget *w : windows)
        if (w != window() && w->isVisible() && !w->isMinimized()
            && !w->objectName().startsWith("sampler")
            && !w->testAttribute(Qt::WA_TransparentForMouseEvents)
            && w->frameGeometry().contains(at)) {
            if (other) *other = w;
            return false;
        }
    return isVisible() && viewport()->rect().contains(vp);
}

void ImageView::holdDropper()
{
/*
    While a dropper is armed the pipette is on the photo, whatever Qt makes of the pointer.
    setCursor is not enough: Qt gives a widget's cursor to the window only when it knows
    the pointer to be over that widget, which it can lose track of when a menu closes, and
    on macOS it shows it at once only in the key window. Taken up from the sampler button's
    menu, the arrow stayed (2026-12-31). So the window is given the cursor directly, on
    every move and by dropperTimer, and gets back what belongs under the pointer when that
    leaves the photo or the dropper is put away.
*/
    const bool armed = dropperArmed();
    if (armed && !dropperTimer->isActive()) dropperTimer->start();
    if (!armed) dropperTimer->stop();
    QWidget *native = window();
    if (const QWidget *p = nativeParentWidget()) native = const_cast<QWidget *>(p);
    QWindow *handle = native ? native->windowHandle() : nullptr;
    /* A menu has the pointer, or a wait cursor is showing: looked at again later. */
    if (!handle || QApplication::activePopupWidget() || QGuiApplication::overrideCursor())
        return;

    QPoint vp;
    QWidget *other = nullptr;
    const bool on = pointerOnPhoto(vp, &other);
    if (armed && on && !spacePanOverride && !maskLegendActionHover) {
        if (!dropperHeld || handle->cursor() != dropperCursor) handle->setCursor(dropperCursor);
#ifdef Q_OS_MAC
        Mac::applyCursor(native->winId());
#endif
        dropperHeld = true;
        /* And the grid, should the moves have gone elsewhere. */
        if (!wbPickMode && (!colorSampleLoupeOn || vp != colorSampleVp)) {
            QPointF shown;
            if (colorSampleLoupeOn || displayedNormAt(vp, shown)) aimColorSample(vp);
        }
        return;
    }
    if (!dropperHeld) return;
    dropperHeld = false;
    const QPoint inWindow = native->mapFromGlobal(QCursor::pos());
    const bool here = !other && native->rect().contains(inWindow);
    const QWidget *under = here ? native->childAt(inWindow) : nullptr;
    handle->setCursor(under ? under->cursor() : QCursor(Qt::ArrowCursor));
#ifdef Q_OS_MAC
    /* Elsewhere on screen the sampler's overlay has the pipette too. */
    if (other) Mac::applyCursor(other->winId());
    else if (here || !colorSampleMode) Mac::applyCursor(native->winId());
#endif
}

void ImageView::endColorSample()
{
    if (!colorSampleMode) return;
    if (G::isLogger) G::log("ImageView::endColorSample");
    colorSampleMode = false;
    colorSampleLoupeOn = false;
    colorSampleDrag = 0;
    resetToolCursor();
    holdDropper();                      // puts the pointer back
    viewport()->update();
}

void ImageView::setSampleMarks(const QVector<SampleMark> &marks)
{
    if (marks.isEmpty() && sampleMarks.isEmpty()) return;
    sampleMarks = marks;
    viewport()->update();
}

int ImageView::sampleMarkAt(QPoint vp) const
{
    if (pinsHidden) return 0;                       // H: not grabbable either
    QPointF shown;
    /* The last drawn is on top. */
    for (int k = int(sampleMarks.size()) - 1; k >= 0; --k)
        if (photoNormToShown(sampleMarks.at(k).at, shown)
            && QLineF(maskNormToViewport(sampleMarks.at(k).at), vp).length() <= 11.0)
            return sampleMarks.at(k).number;
    return 0;
}

bool ImageView::photoNormToShown(QPointF n, QPointF &shown) const
{
    const QRectF br = pmItem ? pmItem->boundingRect() : QRectF();
    if (br.width() <= 0 || br.height() <= 0) return false;
    const QPointF at = maskNormToItem().map(n);
    shown = QPointF(at.x() / br.width(), at.y() / br.height());
    return shown.x() >= 0.0 && shown.x() <= 1.0 && shown.y() >= 0.0 && shown.y() <= 1.0;
}

void ImageView::drawSampleMarks(QPainter &p)
{
    /* The number beside the spot, not over it: what was sampled stays in sight. A dark
       edge under a white one, so a mark reads on any photo. */
    if (pinsHidden || !pmItem || !pmItem->isVisible()) return;
    p.setRenderHint(QPainter::Antialiasing, true);
    QFont f = p.font();
    f.setBold(true);
    p.setFont(f);
    const QFontMetrics fm(f);
    for (const SampleMark &m : std::as_const(sampleMarks)) {
        QPointF shown;
        if (!photoNormToShown(m.at, shown)) continue;       // cropped away
        const QPointF c = maskNormToViewport(m.at);
        const qreal r = m.lit ? 7.0 : 5.5;
        p.setBrush(m.color);
        p.setPen(QPen(QColor(0, 0, 0, 190), m.lit ? 5.0 : 4.0));
        p.drawEllipse(c, r, r);
        p.setPen(QPen(m.lit ? G::appleBlue : QColor(Qt::white), m.lit ? 2.5 : 1.6));
        p.drawEllipse(c, r, r);
        const QString text = QString::number(m.number);
        const QRectF tag(c.x() + r + 5, c.y() - fm.height() / 2.0 - 1,
                         fm.horizontalAdvance(text) + 8, fm.height() + 2);
        p.setPen(Qt::NoPen);
        p.setBrush(m.lit ? G::appleBlue : QColor(0, 0, 0, 170));
        p.drawRoundedRect(tag, 3, 3);
        p.setPen(Qt::white);
        p.drawText(tag, Qt::AlignCenter, text);
    }
}

void ImageView::beginCurvePick()
{
    if (curvePickMode) return;
    if (G::isLogger) G::log("ImageView::beginCurvePick");
    curvePickMode = true;
    /* Only take the cursor if nothing else is holding the canvas -- an armed crop / mask /
       spot / dropper keeps its own glyph, and mouseMoveEvent re-asserts ours as soon as
       that tool lets go. */
    if (curvePickOwnsMouse()) setCursor(Qt::CrossCursor);
    viewport()->update();
}

void ImageView::endCurvePick()
{
    if (!curvePickMode) return;
    if (G::isLogger) G::log("ImageView::endCurvePick");
    curvePickMode = false;
    /* Back to the loupe's own cursor for the current zoom state, not a bare unset: the
       picker can be disarmed with the pointer sitting over the image (the panel is
       collapsed, the mode combo moves), and nothing else would repaint it until the next
       hover. */
    if (!developToolActive())
        setCursor(isScrollable ? Qt::OpenHandCursor : Qt::ArrowCursor);
    viewport()->update();
}

void ImageView::resetToolCursor()
{
    if (developToolActive()) return;
    setCursor(isScrollable ? Qt::OpenHandCursor : Qt::ArrowCursor);
}

void ImageView::setDetailPoint(QPointF n)
{
    if (detailPointOn && n == detailPoint) return;
    detailPoint = n;
    detailPointOn = true;
    viewport()->update();               // redraw the marker at its new home
}

void ImageView::clearDetailPoint()
{
    if (!detailPointOn) return;
    detailPointOn = false;
    viewport()->update();
}

/* The marker showing WHERE the Detail panel's 1:1 preview is looking. Drawn whenever a
   point is set and the Detail panel is showing it, because a magnified patch with no
   indication of its origin is a puzzle rather than a tool. A hairline square the size of
   the ROI would be invisible on a fit view of a 50MP file (300px on an 8000px edge), so
   this is a fixed-size screen marker instead: it says WHERE, and the preview itself says
   WHAT. */
void ImageView::drawDetailPointMarker(QPainter *p)
{
    if (!detailPointOn || !pmItem) return;
    const QPointF vp = maskNormToViewport(detailPoint);
    constexpr qreal kR = 7.0;
    p->save();
    p->setRenderHint(QPainter::Antialiasing, true);
    /* Dark halo under a light stroke, so it reads on both a blown highlight and a
       black shadow -- the same two-pass trick the crop and mask overlays use. */
    p->setBrush(Qt::NoBrush);
    p->setPen(QPen(QColor(0, 0, 0, 160), 3.0));
    p->drawEllipse(vp, kR, kR);
    p->drawLine(QPointF(vp.x() - kR - 4, vp.y()), QPointF(vp.x() - kR + 1, vp.y()));
    p->drawLine(QPointF(vp.x() + kR - 1, vp.y()), QPointF(vp.x() + kR + 4, vp.y()));
    p->drawLine(QPointF(vp.x(), vp.y() - kR - 4), QPointF(vp.x(), vp.y() - kR + 1));
    p->drawLine(QPointF(vp.x(), vp.y() + kR - 1), QPointF(vp.x(), vp.y() + kR + 4));
    p->setPen(QPen(G::accentTealColor, 1.4));
    p->drawEllipse(vp, kR, kR);
    p->drawLine(QPointF(vp.x() - kR - 4, vp.y()), QPointF(vp.x() - kR + 1, vp.y()));
    p->drawLine(QPointF(vp.x() + kR - 1, vp.y()), QPointF(vp.x() + kR + 4, vp.y()));
    p->drawLine(QPointF(vp.x(), vp.y() - kR - 4), QPointF(vp.x(), vp.y() - kR + 1));
    p->drawLine(QPointF(vp.x(), vp.y() + kR - 1), QPointF(vp.x(), vp.y() + kR + 4));
    p->restore();
}

void ImageView::drawSampleLoupe(QPainter &p, QPoint vp, const QString &title,
                                const QString &tip, bool accent, const double *read)
{
/*
    A shared eyedropper loupe: a panel that follows the dropper showing the pixels under
    the tip magnified into a 5x5 grid, with their average as an RGB readout. Modelled on
    Lightroom's, restyled to Winnow's dark overlay look. Used by BOTH the white-balance
    "pick a target neutral" dropper and the Color Range mask sampler; the caller supplies
    the title, the footer tip, and whether the accent (modifier) color is active.

    The grid is EXACTLY the 5x5 patch the samplers read, so what the user sees is what
    gets sampled -- the panel is a preview of the measurement, not a decorative
    magnifier. kWbLoupeCells keeps the two in step.

    The swatches and readout are DISPLAY values (the developed pixels on screen, shown
    0..100% like Lightroom). White balance itself is solved from the pre-develop
    scene-linear WorkingImage, which is the correct input but is not what the user is
    looking at -- so the readout deliberately reports what is on screen.
*/
    if (!pmItem || !pmItem->isVisible()) return;

    const int cells = kWbLoupeCells;
    const int half = cells / 2;
    /* Item coordinates are IMAGE coordinates, which mid-drag are NOT the held pixmap's:
       an interactive tick leaves a screen-resolution proxy in the item (see
       ScaledPixmapItem). Code that reads real pixels must map through imageToPixmap. */
    const QPointF ip = imageToPixmap(maskViewportToImage(vp));
    const int cx = int(std::floor(ip.x()));
    const int cy = int(std::floor(ip.y()));

    /* Pull ONLY the 5x5 neighbourhood, per paint. Caching the whole displayed pixmap as
       a QImage would cost ~180MB on a 45MP raw for 25 pixels of data, and would go stale
       the moment a develop edit re-rendered the preview underneath us. Clamped to the
       pixmap, with the offset kept so cells outside the image can be drawn as empty. */
    const QPixmap &pm = pmItem->pixmap();
    const QRect want(cx - half, cy - half, cells, cells);
    const QRect src = want.intersected(QRect(0, 0, pm.width(), pm.height()));
    QImage patch;
    if (!src.isEmpty())
        patch = pm.copy(src).toImage().convertToFormat(QImage::Format_RGB32);
    if (patch.isNull()) return;

    /* Geometry. Cell size is fixed in SCREEN px so the panel is a constant size whatever
       the zoom -- it magnifies image pixels, it does not track the view transform. */
    const int cell = 40, pad = 8, titleH = 26, readH = 26, tipH = 18;
    const int gridW = cells * cell;
    const int panelW = gridW + pad * 2;
    const int panelH = titleH + gridW + readH * 2 + tipH + pad;   // RGB row + HSL row

    /* Sit below-right of the tip, flipping at the viewport edges so the panel is never
       clipped (and never lands under the pointer). */
    const int gap = 22;
    int px = vp.x() + gap;
    int py = vp.y() + gap;
    if (px + panelW > viewport()->width())  px = vp.x() - gap - panelW;
    if (py + panelH > viewport()->height()) py = vp.y() - gap - panelH;
    px = qBound(4, px, qMax(4, viewport()->width()  - panelW - 4));
    py = qBound(4, py, qMax(4, viewport()->height() - panelH - 4));
    const QRect panel(px, py, panelW, panelH);

    p.setRenderHint(QPainter::Antialiasing, true);

    /* Panel: near-black with a subtle light border, like the other Winnow overlays.
       When the accent (modifier) mode is active the border picks up the accent color, so
       the alternate action the click will take is unmistakable. */
    QPainterPath bg;
    bg.addRoundedRect(QRectF(panel), 7, 7);
    p.fillPath(bg, QColor(18, 18, 18, 235));
    p.setPen(QPen(accent ? G::withAlpha(G::appleBlue, 230) : QColor(255, 255, 255, 45),
                  accent ? 1.6 : 1.0));
    p.drawPath(bg);

    /* Title. */
    QFont f = p.font();
    f.setPointSizeF(f.pointSizeF() * 0.95);
    p.setFont(f);
    p.setPen(QColor(235, 235, 235));
    p.drawText(QRect(panel.x(), panel.y() + 3, panelW, titleH - 3), Qt::AlignCenter, title);

    /* The grid: one image pixel per cell, centre cell = the pixel under the tip. Out-of-
       image cells (near an edge) draw as flat dark so the panel keeps its shape. */
    const int gx = panel.x() + pad;
    const int gy = panel.y() + titleH;
    double sum[3] = {0, 0, 0};
    int counted = 0;
    p.setRenderHint(QPainter::Antialiasing, false);      // crisp swatch edges
    for (int j = 0; j < cells; ++j) {
        for (int i = 0; i < cells; ++i) {
            /* Image pixel -> patch coords (the patch was clipped to the image). */
            const int sx = cx + i - half - src.x();
            const int sy = cy + j - half - src.y();
            const QRect r(gx + i * cell, gy + j * cell, cell, cell);
            if (sx < 0 || sy < 0 || sx >= patch.width() || sy >= patch.height()) {
                p.fillRect(r, QColor(40, 40, 40));       // outside the image
                continue;
            }
            const QRgb c = patch.pixel(sx, sy);
            p.fillRect(r, QColor(qRed(c), qGreen(c), qBlue(c)));
            sum[0] += qRed(c); sum[1] += qGreen(c); sum[2] += qBlue(c);
            ++counted;
        }
    }
    /* Cell separators + grid outline. */
    p.setPen(QPen(QColor(0, 0, 0, 130), 1.0));
    for (int k = 1; k < cells; ++k) {
        p.drawLine(gx + k * cell, gy, gx + k * cell, gy + gridW);
        p.drawLine(gx, gy + k * cell, gx + gridW, gy + k * cell);
    }
    p.setPen(QPen(QColor(0, 0, 0, 180), 1.0));
    p.drawRect(QRect(gx, gy, gridW, gridW));

    /* Crosshair on the centre cell = the pixel under the dropper tip. Drawn in the
       cell's own contrast so it reads on a light or a dark sample. */
    const QRect mid(gx + half * cell, gy + half * cell, cell, cell);
    const int mx = cx - src.x(), my = cy - src.y();
    const QRgb midRgb = (mx >= 0 && my >= 0 && mx < patch.width() && my < patch.height())
                            ? patch.pixel(mx, my) : qRgb(128, 128, 128);
    const int midLuma = qRound(0.2126 * qRed(midRgb) + 0.7152 * qGreen(midRgb)
                               + 0.0722 * qBlue(midRgb));
    p.setRenderHint(QPainter::Antialiasing, true);
    p.setPen(QPen(midLuma > 128 ? QColor(0, 0, 0, 170) : QColor(255, 255, 255, 190), 1.2));
    const QPointF mc = QRectF(mid).center();
    const double arm = 5.0;
    p.drawLine(QPointF(mc.x() - arm, mc.y()), QPointF(mc.x() + arm, mc.y()));
    p.drawLine(QPointF(mc.x(), mc.y() - arm), QPointF(mc.x(), mc.y() + arm));

    /* Readout: the AVERAGE of the grid, i.e. the value that will actually be sampled,
       as a percentage (Lightroom's units). */
    if (counted == 0) return;
    /* `read`: the caller knows the color the sample will have. The pixels here have been
       converted for the display, and on a wide-gamut one their numbers differ. */
    if (read) for (int k = 0; k < 3; ++k) sum[k] = read[k] * 255.0 * counted;
    const double r = sum[0] / counted * 100.0 / 255.0;
    const double g = sum[1] / counted * 100.0 / 255.0;
    const double b = sum[2] / counted * 100.0 / 255.0;

    const int ry = panel.y() + titleH + gridW;
    QFont lf = p.font();
    lf.setBold(true);
    const int colW = gridW / 3;

    /* One readout row: three label/value pairs laid out evenly + a right-aligned unit. */
    auto drawRow = [&](int rowY, const char *const labels[3], const QString vals[3],
                       const QString &unit) {
        for (int k = 0; k < 3; ++k) {
            const QRect col(gx + k * colW, rowY, colW, readH);
            p.setFont(lf);
            p.setPen(QColor(240, 240, 240));
            p.drawText(QRect(col.x(), col.y(), 16, col.height()),
                       Qt::AlignVCenter | Qt::AlignLeft, labels[k]);
            p.setFont(f);
            p.setPen(QColor(200, 200, 200));
            p.drawText(QRect(col.x() + 16, col.y(), col.width() - 16, col.height()),
                       Qt::AlignVCenter | Qt::AlignLeft, vals[k]);
        }
        p.setPen(QColor(150, 150, 150));
        p.drawText(QRect(gx, rowY, gridW, readH), Qt::AlignVCenter | Qt::AlignRight, unit);
    };

    /* RGB row (0..100%, Lightroom's units). */
    const char *const rgbLabels[3] = {"R", "G", "B"};
    const QString rgbVals[3] = {QString::number(r, 'f', 1), QString::number(g, 'f', 1),
                                QString::number(b, 'f', 1)};
    drawRow(ry, rgbLabels, rgbVals, "%");

    /* HSL row below it: hue in degrees, saturation + lightness in percent (same avg). */
    const QColor hsl = QColor::fromRgbF(sum[0] / counted / 255.0, sum[1] / counted / 255.0,
                                        sum[2] / counted / 255.0);
    const int hueDeg = qMax(0, hsl.hslHue());        // -1 (achromatic) -> 0
    const char *const hslLabels[3] = {"H", "S", "L"};
    const QString hslVals[3] = {QString::number(hueDeg),
                                QString::number(hsl.hslSaturationF() * 100.0, 'f', 0),
                                QString::number(hsl.lightnessF() * 100.0, 'f', 0)};
    drawRow(ry + readH, hslLabels, hslVals, QString());

    /* Footer tip: the caller's hint (e.g. a modifier action), advertised permanently
       rather than only while the modifier happens to be held. */
    if (!tip.isEmpty()) {
        QFont tf = f;
        tf.setPointSizeF(f.pointSizeF() * 0.88);
        p.setFont(tf);
        p.setPen(accent ? QColor(120, 175, 240) : QColor(140, 140, 140));
        p.drawText(QRect(gx, panel.y() + titleH + gridW + readH * 2, gridW, tipH),
                   Qt::AlignVCenter | Qt::AlignHCenter, tip);
    }
}

void ImageView::paintEvent(QPaintEvent *event)
{
    /* Grayscale backdrop for the mask overlay ("Gray" chip on the Mask panel's swatch
       row): no overlay color reads well over every subject, so the other half of the
       answer is to take the color out of the PICTURE. Decided here, immediately before
       the scene renders, because the item paints itself grey (Qt has no saturation blend
       mode, so it cannot be done over the top in drawForeground) -- and this is the one
       place every state it depends on is settled. The veil, handles and legend are drawn
       afterwards and keep their color. VIEW ONLY: the render, the sidecar and the
       export are untouched. */
    if (pmItem) pmItem->setGrayscale(maskGrayscaleActive());
    QGraphicsView::paintEvent(event);
    /* Painted here, after the scene and every drawForeground overlay, so the loupe is
       always on top. Shared by the WB dropper and the Color Range mask sampler. */
    if (wbPickMode && wbLoupeOn) {
        QPainter p(viewport());
        drawSampleLoupe(p, wbLoupeVp,
                        wbAltHeld ? "Pick a skin tone:" : "Pick a target neutral:",
                        wbAltHeld ? "Sampling skin tone" : "Opt/Alt-click: skin tone",
                        wbAltHeld);
    }
    else if (maskEditMode && maskTool == 3 && rangeLoupeOn) {
        QPainter p(viewport());
        drawSampleLoupe(p, rangeLoupeVp, "Sample a color:", "Shift-click: add a color", false);
    }
    if (!sampleMarks.isEmpty()) {
        QPainter p(viewport());
        drawSampleMarks(p);
    }
    if ((colorSampleMode || pointColorPickMode) && colorSampleLoupeOn && !spacePanOverride) {
        double rgb[3];
        QPointF n;
        const bool known = readShownColor && displayedNormAt(colorSampleVp, n)
                           && readShownColor(n, rgb);
        QPainter p(viewport());
        drawSampleLoupe(p, colorSampleVp, tr("Sample a color:"),
                        !colorSampleMode     ? tr("Shift-click: add to the point")
                        : colorSampleOneShot ? tr("Esc: cancel")
                        : colorSampleDrag    ? tr("Release: point %1 stays here")
                                                   .arg(colorSampleDrag)
                        : colorSampleOver    ? tr("Drag: move point %1").arg(colorSampleOver)
                                             : tr("Opt/Alt-click: as on screen"),
                        false, known ? rgb : nullptr);
    }
    /* Where the Detail panel's 1:1 preview is looking. Painted here, in viewport coords
       and after the scene, for the same reason the loupe is: drawForeground returns early
       in crop and spot modes, and this marker has to stay visible in all of them. */
    if (detailPointOn && pmItem && pmItem->isVisible()) {
        QPainter p(viewport());
        drawDetailPointMarker(&p);
    }
    /* Last, so it survives drawForeground's early returns (crop and spot modes each own
       the overlay and return before the mask chips are drawn). */
    const QString chip = renderingChipText();
    if (!chip.isEmpty()) {
        QPainter p(viewport());
        drawRenderingHint(p, chip);
    }
    /* The soft proof badge, also last for the same reason. */
    proofBadgeRect = QRect();
    if (!proofBadge.isEmpty() && G::operationMode == G::OperationMode::Develop) {
        QPainter p(viewport());
        drawProofBadge(p);
    }
    /* Greycard A1: the decode compare's timings. */
    if (!compareRows.isEmpty() && G::operationMode == G::OperationMode::Develop) {
        QPainter p(viewport());
        drawCompareTable(p);
    }
}

void ImageView::setCompareTable(const QString &title, const QList<CompareRow> &rows)
{
    bool same = title == compareTitle && rows.size() == compareRows.size();
    for (int k = 0; same && k < rows.size(); ++k) {
        const CompareRow &a = rows.at(k), &b = compareRows.at(k);
        same = a.group == b.group && a.label == b.label && a.value == b.value
               && a.current == b.current && a.dim == b.dim;
    }
    if (same) return;
    compareTitle = title;
    compareRows = rows;
    viewport()->update();
}

void ImageView::drawCompareTable(QPainter &p)
{
/*
    BOTTOM RIGHT, the corner nothing else uses (the proof badge is bottom left, the
    rendering chip and mask legend are along the top). Up to three columns -- a group
    on its first row (no column when no row has one), the choice, its time
    right-aligned -- in the proof badge's dark panel. The selected choice is amber with
    a bullet; a row with nothing to show is grey. Transparent to the pointer: it is a
    readout, the radios are in the Raw panel.
*/
    p.setRenderHint(QPainter::Antialiasing, true);
    QFont f = p.font();
    f.setPointSizeF(f.pointSizeF() > 0 ? f.pointSizeF() : 10.0);
    p.setFont(f);
    const QFontMetrics fm(f);
    const int pad = 8, gap = 12, lineH = fm.height() + 2;
    const QString dot = QString::fromUtf8("● ");
    int groupW = 0, labelW = 0, valueW = 0;
    for (const CompareRow &r : compareRows) {
        groupW = qMax(groupW, fm.horizontalAdvance(r.group));
        labelW = qMax(labelW, fm.horizontalAdvance(dot + r.label));
        valueW = qMax(valueW, fm.horizontalAdvance(r.value));
    }
    const int titleW = fm.horizontalAdvance(compareTitle);
    const int groupCol = groupW > 0 ? groupW + gap : 0;
    const int bodyW = groupCol + labelW + gap + valueW;
    const int w = qMax(bodyW, titleW) + pad * 2;
    const int h = pad * 2 + lineH * (compareRows.size() + 1) + 4;
    const QRect panel(viewport()->width() - w - 12, viewport()->height() - h - 12, w, h);

    p.setPen(QPen(QColor(120, 120, 120), 1.0));
    p.setBrush(QColor(0, 0, 0, 170));
    p.drawRoundedRect(QRectF(panel).adjusted(0.5, 0.5, -0.5, -0.5), 5, 5);

    int y = panel.top() + pad;
    p.setPen(QColor(200, 200, 200));
    p.drawText(QRect(panel.left() + pad, y, w - 2 * pad, lineH),
               Qt::AlignVCenter | Qt::AlignLeft, compareTitle);
    y += lineH + 4;
    const int xGroup = panel.left() + pad;
    const int xLabel = xGroup + groupCol;
    const int xValue = panel.right() - pad - valueW;
    for (const CompareRow &r : compareRows) {
        if (!r.group.isEmpty()) {
            p.setPen(QColor(150, 150, 150));
            p.drawText(QRect(xGroup, y, groupW, lineH), Qt::AlignVCenter | Qt::AlignLeft,
                       r.group);
        }
        const QColor c = r.current ? QColor(235, 190, 90)
                         : r.dim   ? QColor(120, 120, 120)
                                   : QColor(220, 220, 220);
        p.setPen(c);
        const int dotW = fm.horizontalAdvance(dot);
        if (r.current)
            p.drawText(QRect(xLabel, y, dotW, lineH), Qt::AlignVCenter | Qt::AlignLeft, dot);
        p.drawText(QRect(xLabel + dotW, y, labelW - dotW, lineH),
                   Qt::AlignVCenter | Qt::AlignLeft, r.label);
        p.drawText(QRect(xValue, y, valueW, lineH), Qt::AlignVCenter | Qt::AlignRight,
                   r.value);
        y += lineH;
    }
}

void ImageView::setProofBadge(const QString &text)
{
    if (proofBadge == text) return;
    proofBadge = text;
    viewport()->update();
}

void ImageView::drawProofBadge(QPainter &p)
{
/*
    BOTTOM LEFT: the top corners belong to the mask legend (left) and the rendering chip
    (right). Greycard learned to put it on the picture the hard way: a stray proof with
    its gamut warning turned the saturated parts of every frame flat grey and nothing on
    screen said why. It is the one part of the proof that takes the pointer, and a click
    turns the proof off -- the shortest way out of an accidental S.
*/
    p.setRenderHint(QPainter::Antialiasing, true);
    QFont f = p.font();
    f.setPointSizeF(f.pointSizeF() > 0 ? f.pointSizeF() : 10.0);
    p.setFont(f);
    const QFontMetrics fm(f);
    const int pad = 8;
    const int textW = fm.horizontalAdvance(proofBadge);
    const int h = fm.height() + pad * 2 - 2;
    const QRect panel(12, viewport()->height() - h - 12, textW + pad * 2, h);
    proofBadgeRect = panel;

    p.setPen(QPen(QColor(235, 190, 90), 1.0));
    p.setBrush(QColor(0, 0, 0, 170));
    p.drawRoundedRect(QRectF(panel).adjusted(0.5, 0.5, -0.5, -0.5), 5, 5);
    p.setPen(QColor(235, 235, 235));
    p.drawText(panel.adjusted(pad, 0, -pad, 0), Qt::AlignVCenter | Qt::AlignLeft,
               proofBadge);
}

void ImageView::setRenderingHint(const QString &msg)
{
/*
    Show a small "working on it" chip on the loupe. MW raises it while the SLOW parts of a
    Develop render are in flight -- the scene-linear RAW decode on an image switch, and
    the full-resolution settle render -- so the frame on screen is visibly labelled as
    not the final one rather than silently standing in for it. NOT used for the
    sub-second proxy tick, the normal interactive state, which needs no announcement.
*/
    if (renderingHint == msg) return;
    renderingHint = msg;
    viewport()->update();
}

void ImageView::clearRenderingHint()
{
    setRenderingHint(QString());
}

QString ImageView::renderingChipText() const
{
/*
    What the top-right chip says, if anything. MW's Develop hint (setRenderingHint) wins:
    it names the slow stage that is running. Otherwise, while the loupe shows the
    scaled-up thumbnail on a cache miss (LoupeShown::Placeholder, Documentation 4.4.14),
    the chip says so. The thumbnail is soft at any zoom, and without a label it could be
    taken for an out-of-focus image while culling. The chip goes when the real pixels
    replace it (placeholderChipCheck).
*/
    if (!renderingHint.isEmpty()) return renderingHint;
    if (loupeShown.state() == LoupeShown::Placeholder) {
        /*  NOT LOADING, if the file cannot be opened: "loading" would promise a picture
            that is not coming. An Offline image's drive is unplugged (the index kept its
            thumbnail); a Missing one is gone from where the catalog expects it. */
        const int dmRow = dm ? dm->rowFromKey(loupeShown.path()) : -1;
        const int avail = dmRow >= 0
            ? dm->index(dmRow, G::AvailabilityColumn).data().toInt()
            : int(Catalog::Availability::Present);
        if (avail == int(Catalog::Availability::Offline))
            return tr("Offline thumbnail - connect its drive for the full image");
        if (avail == int(Catalog::Availability::Missing))
            return tr("Thumbnail - the file was not found");
        /*  In the cloud: opening it started its download (File/clouddownload.h). */
        if (avail == int(Catalog::Availability::InCloud)) {
            const QString key = loupeShown.path();
            const QString provider = CloudRoots::providerOf(VersionKey::sourceOf(key));
            const QString failed = CloudDownload::instance().failure(key);
            if (!failed.isEmpty())
                return tr("Thumbnail - could not download from %1: %2").arg(provider, failed);
            if (CloudDownload::instance().isPending(key))
                return tr("Thumbnail - downloading from %1").arg(provider);
            return tr("Thumbnail - in %1, not downloaded").arg(provider);
        }
        /*  On a network share: read whole first (File/netfetch.h). */
        {
            const QString src = VersionKey::sourceOf(loupeShown.path());
            qint64 done = 0, total = 0;
            QString err;
            const NetFetch::State st = NetFetch::instance().stateOf(src, &done, &total, &err);
            const QString from = st == NetFetch::State::None
                                     ? QString() : NetServers::instance().serverOf(src);
            switch (st) {
            case NetFetch::State::Reading:
                return tr("Thumbnail - reading the full image from %1: %2 of %3 MB")
                    .arg(from).arg(done >> 20).arg(total >> 20);
            case NetFetch::State::Waiting:
                return tr("Thumbnail - waiting to read the full image from %1").arg(from);
            case NetFetch::State::Stopped:
                return tr("Thumbnail - reading from %1 was stopped; select the image "
                          "again to read it").arg(from);
            case NetFetch::State::Failed:
                return tr("Thumbnail - could not read from %1: %2").arg(from, err);
            case NetFetch::State::None:
                break;
            }
        }
        return tr("Thumbnail - loading full image");
    }
    return QString();
}

void ImageView::placeholderChipCheck(LoupeShown::Kind before)
{
/*
    Called after every LoupeShown change. When the Placeholder state starts or ends,
    the chip appears or goes, so the corner is repainted. A scene change repaints only
    the pixmap's dirty region, which may not reach the top-right corner (a portrait image
    letterboxed in a wide loupe).
*/
    const bool was = before == LoupeShown::Placeholder;
    const bool is = loupeShown.state() == LoupeShown::Placeholder;
    if (was != is) viewport()->update();
}

void ImageView::drawRenderingHint(QPainter &p, const QString &text)
{
    /* TOP-RIGHT: the mask legend chip (drawMaskLegend) owns the top-left, and the two are
       shown together whenever a settle render lands during mask editing. */
    p.setRenderHint(QPainter::Antialiasing, true);
    QFont f = p.font();
    f.setPointSizeF(f.pointSizeF() > 0 ? f.pointSizeF() : 10.0);
    p.setFont(f);
    const QFontMetrics fm(f);
    const int pad = 8, dot = 7;
    const int textW = fm.horizontalAdvance(text);
    const QRect panel(viewport()->width() - (textW + dot + pad * 3) - 12, 12,
                      textW + dot + pad * 3, fm.height() + pad * 2 - 2);

    p.setPen(Qt::NoPen);
    p.setBrush(QColor(0, 0, 0, 150));
    p.drawRoundedRect(panel, 5, 5);

    /* A filled dot reads as "in progress" without animating -- an animated spinner would
       need a timer repainting the whole loupe while the render is already loading it. */
    p.setBrush(QColor(235, 190, 90));
    p.drawEllipse(QPoint(panel.left() + pad + dot / 2, panel.center().y()),
                  dot / 2, dot / 2);

    p.setPen(QColor(235, 235, 235));
    p.drawText(QRect(panel.left() + pad * 2 + dot, panel.top() + pad - 1,
                     textW, fm.height()),
               Qt::AlignVCenter | Qt::AlignLeft, text);
}

void ImageView::setSpotReplaceMode(int mode)
{
    spotReplaceMode = qBound(0, mode, FillSpotGeom::kLastKind);
    spotPainting = false;               // a mode switch cancels any stroke in progress
    spotStrokePts.clear();
    spotPending.clear();                // and discards uncommitted Fill paint
    notifySpotPending();
    spotStrokeErase = false;
    if (spotEditMode) viewport()->update();
}

void ImageView::setSpotPins(const QStringList &spotParams)
{
    spotPins.clear();
    spotSources.clear();
    spotHasEnd = false;
    for (const QString &json : spotParams) {
        const FillSpotGeom::Parsed p = FillSpotGeom::parse(json);
        const std::vector<double> &endPts = p.strokes.empty() ? p.pts : p.strokes.back().pts;
        spotHasEnd = endPts.size() >= 2;
        if (spotHasEnd) {
            const size_t k = endPts.size() / 2 * 2;
            spotEnd = QPointF(endPts[k - 2], endPts[k - 1]);
        }
        double cx = 0.5, cy = 0.5;
        if (p.valid()) FillSpotGeom::centroid(p, cx, cy);   // add-coverage centroid
        spotPins.append(QPointF(cx, cy));
        SpotSourceInfo info;
        if (FillSpotGeom::usesSource(p.kind) && p.hasSrc) {
            info.hasSource = true;
            info.offset = QPointF(p.srcDx, p.srcDy);
            if (!p.strokes.empty()) {
                for (const FillSpotGeom::Stroke &st : p.strokes)
                    info.strokes.append({st.sizeFrac, st.erase,
                                         QVector<double>(st.pts.begin(), st.pts.end())});
            }
            else {
                info.strokes.append({p.sizeFrac, false,
                                     QVector<double>(p.pts.begin(), p.pts.end())});
            }
        }
        spotSources.append(info);
    }
    spotHoverPin = -1;                  // indices may have shifted (e.g. after a remove)
    spotHoverSource = -1;
    if (spotSourceDrag >= spotPins.size()) spotSourceDrag = -1;
    if (spotEditMode) viewport()->update();
}

/* Index of the committed spot pin under vp (within a small viewport radius), or -1. */
int ImageView::spotPinHitTest(QPoint vp) const
{
    if (pinsHidden) return -1;          // H: a hidden pin is not clickable either
    for (int i = 0; i < spotPins.size(); ++i)
        if (QLineF(QPointF(vp), maskNormToViewport(spotPins[i])).length() <= 9.0) return i;
    return -1;
}

/* Where spot i's source pin sits (normalized): its centroid moved by the source offset. */
QPointF ImageView::spotSourcePoint(int i) const
{
    if (i < 0 || i >= spotPins.size() || i >= spotSources.size()) return QPointF();
    return spotPins[i] + spotSources[i].offset;
}

/* Index of the Heal / Clone source pin under vp, or -1. Tested before the spot pins, so
   a source sitting on another spot's pin is still grabbable. */
int ImageView::spotSourceHitTest(QPoint vp) const
{
    if (pinsHidden) return -1;          // H: a hidden source is not draggable either
    for (int i = 0; i < spotSources.size(); ++i) {
        if (!spotSources[i].hasSource) continue;
        if (QLineF(QPointF(vp), maskNormToViewport(spotSourcePoint(i))).length() <= 9.0)
            return i;
    }
    return -1;
}

/* Minimum spot size as a % of the long edge = a ~3 px diameter on the displayed image
   (spotBrushSize is diameter/long-edge * 100). Lets tiny blemishes be targeted. */
double ImageView::spotSizeMin() const
{
    const QRectF br = pmItem ? pmItem->boundingRect() : QRectF();
    const double longE = std::max(br.width(), br.height());
    if (longE <= 0) return 0.05;
    return std::clamp(300.0 / longE, 0.02, 100.0);      // 3px / longE, as a percent
}

/* A Develop tool (crop / mask / spot) owns the canvas -- gate the default loupe mouse
   behaviour (click-to-zoom, pan, pick) so a tool gesture can't also toggle zoom etc. Only
   mask tools that actually consume a mouse gesture count (maskToolUsesMouse); the AI
   masks (Subject/Sky/Background/Depth) and the Luminance Range tool have no canvas
   interaction, so with one active a click behaves like the normal loupe (zoom / pan). */
bool ImageView::developToolActive() const
{
    return cropActive() || kaleidoActive() || maskToolUsesMouse() || spotEditMode
           || layerCanvas->isActive() || wbPickMode || detailPickMode || curvePickMode
           || pointColorPickMode || lensFocusPickMode || colorSampleMode;
}

/* See the header: a tool or picker taken up while a Lasso or Marquee is open has the
   canvas until it is put down. */
bool ImageView::selectionOwnsMouse() const
{
    return maskEditMode && selectCanvas->isActive() && !cropActive() && !kaleidoActive()
           && !spotEditMode && !layerCanvas->isActive() && !wbPickMode && !detailPickMode
           && !pointColorPickMode && !lensFocusPickMode && !colorSampleMode;
}

bool ImageView::lightOwnsMouse() const
{
    return maskEditMode && lightCanvas->isActive() && !cropActive() && !kaleidoActive()
           && !spotEditMode && !layerCanvas->isActive() && !wbPickMode && !detailPickMode
           && !pointColorPickMode && !lensFocusPickMode && !colorSampleMode;
}

bool ImageView::lightWants(const QKeyEvent *event) const
{
    return lightOwnsMouse() && lightCanvas->wants(event);
}

bool ImageView::selectionWants(const QKeyEvent *event) const
{
    return selectionOwnsMouse() && selectCanvas->wants(event);
}

/* See the header: the Curves picker is a toggle, not a one-shot tool, so it defers to
   anything the user picked up deliberately. */
bool ImageView::curvePickOwnsMouse() const
{
    return curvePickMode && !cropActive() && !kaleidoActive() && !maskToolUsesMouse()
           && !spotEditMode && !layerCanvas->isActive() && !wbPickMode
           && !detailPickMode && !pointColorPickMode && !lensFocusPickMode && !colorSampleMode;
}

/* See the header: DISPLAYED (post-geometry) normalized coords, the space
   developShownImage is indexed in. */
bool ImageView::displayedNormAt(QPoint vp, QPointF &n) const
{
    if (!pmItem->isVisible()) return false;
    const QRectF br = pmItem->boundingRect();
    if (br.width() <= 0 || br.height() <= 0) return false;
    const QPointF itemPt = pmItem->mapFromScene(mapToScene(vp));
    if (!br.contains(itemPt)) return false;
    n = QPointF(itemPt.x() / br.width(), itemPt.y() / br.height());
    return true;
}

/* Hold Space in Develop mode to temporarily borrow the loupe zoom/pan gesture over the
   active mask / spot / crop tool: the tool's mouse branches are skipped so the base
   pan/zoom path runs (click toggles zoom, drag pans a zoomed image). Releasing Space
   restores the tool with no state lost. MW's global event filter calls this on Space
   press/release because ImageView usually lacks keyboard focus in Develop. A change that
   arrives while a stroke/drag is in flight is deferred and applied on the next release,
   so a partly-painted stroke isn't corrupted.

   The plain crop tool is the exception: a drag inside its frame pans already, so Space
   cancels that instead, and the drag draws a new frame inside the old one. */
void ImageView::setSpacePanOverride(bool on)
{
    if (!on && cropPanCancelled) {
        cropPanCancelled = false;
        if (cropActive() && !isLeftMouseBtnPressed)
            cropUpdateHoverCursor(viewport()->mapFromGlobal(QCursor::pos()));
    }
    /* The override is on for a pan inside the crop frame, not for Space: Space's own
       state takes over when that pan ends. */
    if (cropInsidePan) { spacePanDeferred = true; spacePanDeferredVal = on; return; }
    if (on == spacePanOverride) { spacePanDeferred = false; return; }
    if (on && cropOwnsCanvas()) {
        spacePanDeferred = false;
        cropPanCancelled = true;
        /* Mid-gesture the drag owns the cursor. */
        if (!isLeftMouseBtnPressed)
            cropUpdateHoverCursor(viewport()->mapFromGlobal(QCursor::pos()));
        return;
    }
    const bool gestureInFlight = isLeftMouseBtnPressed || maskPainting || spotPainting
                              || maskObjDrawing || maskDrag >= 0 || cropDrag >= 0 || kaleidoDrag >= 0
                              || cropLevelDragging || layerCanvas->isDragging()
                              || itemCanvas->isDragging() || selectCanvas->isDown()
                              || lightCanvas->isDown();
    if (gestureInFlight) { spacePanDeferred = true; spacePanDeferredVal = on; return; }
    spacePanDeferred = false;
    spacePanOverride = on;
    if (on) {
        /* Suppress the tool's brush/spot cursor circle and show the loupe hand cursor. */
        maskBrushCursorOn = false;
        spotCursorOn = false;
        layerCanvas->leave();
        itemCanvas->leave();
        selectCanvas->leave();
        lightCanvas->leave();
        /* The crop pads the scene so the image can always pan under the frame. */
        setCursor(isScrollable || cropActive() ? Qt::OpenHandCursor : Qt::ArrowCursor);
    }
    else {
        /* Restore the tool cursor; the next hover in mouseMoveEvent refines it. */
        if (cropActive()) cropUpdateHoverCursor(viewport()->mapFromGlobal(QCursor::pos()));
        else if (spotEditMode) setCursor(Qt::BlankCursor);   // brush-size circle is the cursor
        else if (layerCanvas->isActive()) setCursor(layerCanvas->cursor());
        else if (selectCanvas->isActive()) setCursor(selectCanvas->cursor());
        else if (lightCanvas->isActive()) setCursor(lightCanvas->cursor());
        else if (isScrollable) setCursor(Qt::OpenHandCursor);
        else setCursor(Qt::ArrowCursor);
    }
    viewport()->update();
}

/* A Space state change that landed mid-gesture was stashed; apply it now that we are at a
   gesture edge (mouse press / hover, no button down). setSpacePanOverride re-defers if a
   gesture is still in flight, so this is safe to call unconditionally. */
void ImageView::applyDeferredSpacePan()
{
    if (!spacePanDeferred) return;
    const bool v = spacePanDeferredVal;
    spacePanDeferred = false;
    setSpacePanOverride(v);
}

/* The button is up after a pan that began inside the crop frame: the crop tool has the
   mouse again. Space, if it went down meanwhile, cancels the next pan. */
void ImageView::endCropInsidePan()
{
    if (!cropInsidePan) return;
    cropInsidePan = false;
    spacePanOverride = false;
    applyDeferredSpacePan();
    if (cropActive() && !spacePanOverride)
        cropUpdateHoverCursor(viewport()->mapFromGlobal(QCursor::pos()));
}

/*
    Spot-mode overlay (viewport coords): committed pins (click to remove), the live stroke
    path while painting, and the brush-size circle cursor. Mirrors the brush/object size-
    cursor idiom (drawObjectMask): reset transform, project the image radius to viewport px.
*/
void ImageView::drawSpotOverlay(QPainter *painter, const QRectF &br)
{
    painter->save();
    painter->resetTransform();
    painter->setRenderHint(QPainter::Antialiasing, true);
    painter->setBrush(Qt::NoBrush);

    QPen halo(QColor(0, 0, 0, 160)); halo.setWidthF(3.0); halo.setCosmetic(true);

    /* Stroke widths are a fraction of the MASK frame's long edge (spots, like masks, are
       stored pre-geometry), measured here in displayed px. Viewport px per image px is
       measured over a long baseline: mapFromScene returns integer QPoints, so a 1px
       baseline rounds to ~0 at fit zoom and collapsed the painted width to a hairline. */
    const double imgLong = maskNormLongEdgeItemPx();
    const double scale = !pmItem ? 1.0 :
        QLineF(mapFromScene(pmItem->mapToScene(QPointF(0, 0))),
               mapFromScene(pmItem->mapToScene(QPointF(1000, 0)))).length() / 1000.0;

    /* Heal / Clone sources: a ring where the pixels come from, joined to its spot pin by a
       dashed line. Hovering either pin, or dragging the source, also outlines the spot's
       painted area at both ends so the source can be lined up. */
    auto footprint = [&](const SpotSourceInfo &info, QPointF shift) {
        QPainterPath area;
        for (const SpotPendingStroke &st : info.strokes) {
            if (st.erase || st.pts.size() < 2) continue;
            const double wVp = std::max(2.0, st.size * imgLong * scale);
            QPainterPath line;
            line.moveTo(maskNormToViewport(QPointF(st.pts[0], st.pts[1]) + shift));
            for (int k = 2; k + 1 < st.pts.size(); k += 2)
                line.lineTo(maskNormToViewport(QPointF(st.pts[k], st.pts[k + 1]) + shift));
            if (st.pts.size() == 2) {
                area.addEllipse(line.currentPosition(), wVp / 2.0, wVp / 2.0);
                continue;
            }
            QPainterPathStroker stroker;
            stroker.setWidth(wVp);
            stroker.setCapStyle(Qt::RoundCap);
            stroker.setJoinStyle(Qt::RoundJoin);
            area = area.united(stroker.createStroke(line));
        }
        return area;
    };
    /* H hides the pins and the source rings (setToolPinsHidden); the live stroke,
       pending paint and brush cursor below still show. */
    const int pinCount = pinsHidden ? 0 : int(spotPins.size());
    for (int i = 0; i < spotSources.size() && i < pinCount; ++i) {
        const SpotSourceInfo &info = spotSources[i];
        if (!info.hasSource) continue;
        const QPointF tgt = maskNormToViewport(spotPins[i]);
        const QPointF src = maskNormToViewport(spotSourcePoint(i));
        const bool hot = i == spotHoverPin || i == spotHoverSource || i == spotSourceDrag;
        if (hot && !info.strokes.isEmpty()) {
            QPen white(QColor(255, 255, 255, 230), 1.2); white.setCosmetic(true);
            for (const QPointF &shift : {QPointF(0, 0), info.offset}) {
                const QPainterPath area = footprint(info, shift);
                painter->setPen(halo);
                painter->drawPath(area);
                painter->setPen(white);
                painter->drawPath(area);
            }
        }
        painter->setPen(halo);
        painter->drawLine(src, tgt);
        QPen dash(QColor(255, 255, 255, hot ? 230 : 170), 1.2, Qt::DashLine);
        dash.setCosmetic(true);
        painter->setPen(dash);
        painter->drawLine(src, tgt);
        painter->setPen(halo);
        painter->drawEllipse(src, 5.0, 5.0);
        painter->setPen(QPen(QColor(255, 255, 255, 240), hot ? 1.8 : 1.4));
        painter->drawEllipse(src, 5.0, 5.0);
    }

    for (int i = 0; i < pinCount; ++i) {                // committed pins
        const QPointF v = maskNormToViewport(spotPins[i]);
        const bool hot = (i == spotHoverPin);           // cursor over it -> delete hint
        painter->setPen(halo);
        painter->drawEllipse(v, 5.0, 5.0);
        painter->setPen(QPen(hot ? QColor(255, 80, 80, 255) : QColor(120, 200, 255, 240),
                             hot ? 1.8 : 1.4));
        painter->drawEllipse(v, 5.0, 5.0);
        if (hot) {                                       // red "X" == click to delete
            painter->drawLine(v + QPointF(-3, -3), v + QPointF(3, 3));
            painter->drawLine(v + QPointF(-3, 3),  v + QPointF(3, -3));
        } else {                                         // "+" marker
            painter->drawLine(v + QPointF(-3, 0), v + QPointF(3, 0));
            painter->drawLine(v + QPointF(0, -3), v + QPointF(0, 3));
        }
    }

    /* Fill / Object: the pending painted area (accumulated strokes + the one being
       drawn) as a teal tint at true brush width; erase strokes punch holes
       (CompositionMode Clear), so the tint shows the area Enter will fill (edges hard
       here; the render feathers them). Heal / Clone: the stroke being drawn, the same
       way. Painted into an ARGB layer first so overlapping strokes don't double the
       opacity. */
    const bool livePaint = spotPainting && spotStrokePts.size() >= 2;
    if (spotReplaceMode != FillSpotGeom::Spot && (!spotPending.isEmpty() || livePaint)
        && br.width() > 0) {
        QImage layer(viewport()->size(), QImage::Format_ARGB32_Premultiplied);
        layer.fill(Qt::transparent);
        QPainter lp(&layer);
        lp.setRenderHint(QPainter::Antialiasing, true);
        const QColor tint = G::withAlpha(G::accentTealColor, 100);   // panel-accent teal
        auto paintStroke = [&](const QVector<double> &pts, double sizeFrac, bool erase) {
            if (pts.size() < 2) return;
            const double wVp = std::max(1.0, sizeFrac * imgLong * scale);
            lp.setCompositionMode(erase ? QPainter::CompositionMode_Clear
                                        : QPainter::CompositionMode_SourceOver);
            if (pts.size() == 2) {                 // single click -> filled dot
                lp.setPen(Qt::NoPen);
                lp.setBrush(erase ? QColor(0, 0, 0, 255) : tint);
                lp.drawEllipse(maskNormToViewport(QPointF(pts[0], pts[1])),
                               wVp / 2.0, wVp / 2.0);
                return;
            }
            QPolygonF poly;
            for (int i = 0; i + 1 < pts.size(); i += 2)
                poly << maskNormToViewport(QPointF(pts[i], pts[i + 1]));
            QPen pen(erase ? QColor(0, 0, 0, 255) : tint, wVp,
                     Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin);
            lp.setPen(pen);
            lp.setBrush(Qt::NoBrush);
            lp.drawPolyline(poly);
        };
        for (const SpotPendingStroke &st : spotPending)
            paintStroke(st.pts, st.size, st.erase);
        if (livePaint)
            paintStroke(spotStrokePts, spotBrushSize / 100.0, spotStrokeErase);
        lp.end();
        painter->drawImage(0, 0, layer);
    }

    /* Brush-size circle: at the cursor, or (spotSizePreviewOn, the panel's Size slider)
       at the view centre while the pointer is off the image. */
    if ((spotCursorOn || spotSizePreviewOn) && br.width() > 0) {
        const QPoint ringVp = spotCursorOn ? spotCursorVp : viewport()->rect().center();
        const double rImg = (qBound(0.0, spotBrushSize, 100.0) / 200.0) * imgLong;
        const QPointF cImg = pmItem->mapFromScene(mapToScene(ringVp));
        const QPointF cVp(ringVp);
        const double rVp =
            QLineF(cVp, mapFromScene(pmItem->mapToScene(cImg + QPointF(rImg, 0)))).length();

        /* Each ring: dark halo under a white line so it reads on light AND dark. */
        auto ring = [&](double r, double w, int alpha) {
            painter->setPen(halo);
            painter->drawEllipse(cVp, r, r);
            painter->setPen(QPen(QColor(255, 255, 255, alpha), w));
            painter->drawEllipse(cVp, r, r);
        };
        /* One ring = the brush size = exactly what gets replaced. No feather ring: the
           brush has no feather -- the heal engine derives its own transition band at
           composite time (lamafill.cpp featherFromHole). */
        ring(rVp, 1.4, 235);

        /* Center glyph: a subtle white + marking the exact heal centre, or -- in the
           paint-area modes (Fill, Inpaint), where Opt strokes ERASE the pending area --
           a red minus while the stroke will erase. spotStrokeErase is latched at the
           press; on hover predict it from the Opt key held right now (the same test the
           press uses). Same glyph idiom as the mask brush cursor. */
        const bool eraseNow = spotPainting
            ? spotStrokeErase
            : (spotCursorOn && FillSpotGeom::isPaintArea(spotReplaceMode)
               && (QGuiApplication::queryKeyboardModifiers() & Qt::AltModifier));
        if (eraseNow) {
            const double arm = qBound(3.0, rVp * 0.25, 7.0);
            const QLineF hLine(cVp - QPointF(arm, 0), cVp + QPointF(arm, 0));
            QPen pen(QColor(0, 0, 0, 150), 3.6);
            pen.setCapStyle(Qt::RoundCap);
            painter->setPen(pen);                                   // halo
            painter->drawLine(hLine);
            pen.setColor(QColor(255, 80, 80, 245));
            pen.setWidthF(2.0);
            painter->setPen(pen);                                   // red minus
            painter->drawLine(hLine);
        } else {
            const QPointF hL(-3.5, 0), hR(3.5, 0), vT(0, -3.5), vB(0, 3.5);
            painter->setPen(QPen(QColor(0, 0, 0, 140), 2.0));       // halo
            painter->drawLine(cVp + hL, cVp + hR);
            painter->drawLine(cVp + vT, cVp + vB);
            painter->setPen(QPen(QColor(255, 255, 255, 200), 1.0)); // subtle white
            painter->drawLine(cVp + hL, cVp + hR);
            painter->drawLine(cVp + vT, cVp + vB);
        }
    }
    painter->restore();
}

void ImageView::setScopeMaskTint(const QImage &tint)
{
    /* The whole-mask composite coverage tint (all Add/Subtract tools), built by MW and shown under
       the active tool's handles while any tool is expanded. */
    const bool wasAvailable = maskTintAvailable();
    scopeMaskTint = tint;
    maskBrushVeilStale = false;     // this veil includes the last released stroke
    if (maskTintAvailable() != wasAvailable) emit maskTintAvailabilityChanged(!wasAvailable);
    viewport()->update();       // may be a committed-mask display (not in maskEditMode)
}

void ImageView::setScopeMaskOutline(const QImage &outline, bool flash)
{
    /* Flash, not steady: full strength for ~0.7 s, then a ~0.5 s fade. The veil shows
       only the outcome (MW::updateMaskOverlayTint), so this line marks the moment the
       selection changes, and hovering a submask's row shows its footprint; the line is
       not left sitting on the edge being painted. */
    if (!outlineFade) {
        outlineFade = new QVariantAnimation(this);
        outlineFade->setDuration(1200);
        outlineFade->setStartValue(1.0);
        outlineFade->setKeyValueAt(0.6, 1.0);
        outlineFade->setEndValue(0.0);
        connect(outlineFade, &QVariantAnimation::valueChanged, this,
                [this](const QVariant &v) {
            scopeMaskOutlineOpacity = v.toReal();
            viewport()->update();
        });
    }
    scopeMaskOutline = outline;
    if (outline.isNull()) {
        outlineFade->stop();
        if (scopeMaskOutlineOpacity > 0.0) {
            scopeMaskOutlineOpacity = 0.0;
            viewport()->update();
        }
        return;
    }
    if (flash) {
        outlineFade->stop();
        scopeMaskOutlineOpacity = 1.0;
        outlineFade->start();
    }
    if (scopeMaskOutlineOpacity > 0.0) viewport()->update();
}

void ImageView::setRefineAnts(const QPainterPath &path)
{
    if (path.isEmpty() && refineAnts.isEmpty()) return;
    refineAnts = path;
    if (!refineAntsTimer) {
        refineAntsTimer = new QTimer(this);
        refineAntsTimer->setInterval(80);
        connect(refineAntsTimer, &QTimer::timeout, this, [this] {
            ++refineAntsStep;
            viewport()->update();
        });
    }
    if (path.isEmpty()) refineAntsTimer->stop();
    else if (!refineAntsTimer->isActive()) refineAntsTimer->start();
    viewport()->update();
}

void ImageView::drawRefineAnts(QPainter *painter)
{
    /* White dashes marching over a dark line, so they read on any photo and over the
       overlay. The pens are cosmetic: the same width and pace at every zoom. A cosmetic
       width is in DEVICE pixels, hence the ratio: without it they are half size on a
       Retina screen. */
    if (refineAnts.isEmpty() || !pmItem || !pmItem->isVisible()) return;
    painter->save();
    QPainterPath clip;
    clip.addPolygon(pmItem->mapToScene(pmItem->boundingRect()));
    painter->setClipPath(clip);
    painter->setWorldTransform(maskNormToItem() * pmItem->sceneTransform(), true);
    painter->setRenderHint(QPainter::Antialiasing, true);
    QPen pen(QColor(0, 0, 0, 220));
    pen.setCosmetic(true);
    pen.setWidthF(1.2 * viewport()->devicePixelRatioF());
    painter->strokePath(refineAnts, pen);
    pen.setColor(QColor(255, 255, 255, 245));
    pen.setCapStyle(Qt::FlatCap);
    pen.setDashPattern({4.0, 4.0});                 // in pen widths
    pen.setDashOffset(-(refineAntsStep % 8));
    painter->strokePath(refineAnts, pen);
    painter->restore();
}

void ImageView::clearScopeMaskTint()
{
    /* MW's "nothing to tint" path: no mask on the active scope (or no image), so the
       availability goes with the veil. */
    maskBrushVeilStale = false;
    setScopeMaskOutline(QImage(), false);
    const bool wasAvailable = maskTintAvailable();
    scopeHasMask = false;
    if (!scopeMaskTint.isNull()) {
        scopeMaskTint = QImage();
        viewport()->update();
    }
    if (wasAvailable && !maskTintAvailable()) emit maskTintAvailabilityChanged(false);
    syncUnfoldedFrameNeed();
}

void ImageView::setScopeHasMask(bool hasMask)
{
    if (hasMask == scopeHasMask) return;
    const bool wasAvailable = maskTintAvailable();
    scopeHasMask = hasMask;
    if (maskTintAvailable() != wasAvailable) emit maskTintAvailabilityChanged(!wasAvailable);
    syncUnfoldedFrameNeed();
}

void ImageView::setSharpenMaskImage(const QImage &mask)
{
    /* Sharpening mask preview (Detail panel). Independent of the mask veil and of its
       "M"/"O" hide state: it is a momentary, modifier-held preview of a GLOBAL op, not
       part of mask editing, so nothing here touches maskTintAvailable. */
    sharpenMaskImage = mask;
    viewport()->update();
}

void ImageView::setClipOverlayImage(const QImage &overlay)
{
    clipOverlayImage = overlay;
    viewport()->update();
}

void ImageView::clearClipOverlayImage()
{
    if (clipOverlayImage.isNull()) return;
    clipOverlayImage = QImage();
    viewport()->update();
}

void ImageView::clearSharpenMaskImage()
{
    if (sharpenMaskImage.isNull()) return;
    sharpenMaskImage = QImage();
    viewport()->update();
}

void ImageView::setMaskLegend(const QString &submaskName, int op, bool showHint,
                              const QString &action)
{
    maskLegendAction  = action;
    maskLegendSubmask = submaskName;
    maskLegendOp      = op;
    maskLegendHint    = showHint;
    if (maskEditMode) viewport()->update();
}

void ImageView::drawMaskLegend(QPainter *painter)
{
/*
    A compact chip, top-left of the view, naming the operation the overlay is CURRENTLY
    previewing -- "Add: Brush Mask" with no modifier held, "Subtract: ..." while Opt is
    held, "Intersect: ..." while Shift+Opt is. The veil itself shows the outcome (one
    color, G::maskOverlayColor), so there is no color key to give; with the commit
    button gone this chip is the ONLY place the op is named in words, which is why it
    also carries the modifier reminder below. A dim second line reminds the user of
    the two modifiers, suppressed on the first submask (nothing to combine with). Drawn in
    viewport coords, over the overlay, only while a submask is being defined.
*/
    if (maskLegendOp < 0 || maskLegendSubmask.isEmpty()) return;

    /* A Refine Brush is named by its mode: Subtract and Intersect both mean Remove to
       it, and Fix Edge neither adds nor removes. */
#ifdef Q_OS_MAC
    const QString optKey = "Opt";
#else
    const QString optKey = "Alt";
#endif
    const QString opName = refineBrushMode == 3 ? "Refine Edge"
                         : refineBrushMode == 2 ? "Fix Edge"
                         : refineBrushMode >= 0 ? (maskLegendOp > 0 ? "Remove" : "Add")
                         : maskLegendOp == 1    ? "Subtract"
                         : maskLegendOp == 2    ? "Intersect"
                                                : "Add";
    const QString dot = " " + QString(QChar(0x00B7)) + " ";
    const QString line = isPaintingSky() ? tr("Paint missed sky")
                                         : opName + ": " + maskLegendSubmask;
    const QString hint = isPaintingSky()
                       ? optKey + " erase" + dot + "[ ] brush size" + dot + "Esc finish"
                       : maskLegendHint
                       ? optKey + " subtract" + dot + "Shift+" + optKey + " intersect"
                       : QString();
    const QString action = isPaintingSky() ? QString() : maskLegendAction;

    painter->save();
    painter->resetTransform();
    painter->setRenderHint(QPainter::Antialiasing, true);
    QFont f = painter->font();
    f.setPointSizeF(f.pointSizeF() > 0 ? f.pointSizeF() : 10.0);
    painter->setFont(f);
    const QFontMetrics fm(f);
    QFont hf = f;
    hf.setPointSizeF(f.pointSizeF() * 0.88);
    const QFontMetrics hfm(hf);
    const int pad = 8, rowH = fm.height() + 2;
    const int hintH = hint.isEmpty() ? 0 : hfm.height() + 2;

    int wMax = fm.horizontalAdvance(line);
    if (!hint.isEmpty()) wMax = qMax(wMax, hfm.horizontalAdvance(hint));
    const int actionH = action.isEmpty() ? 0 : fm.height() + 6;
    if (!action.isEmpty()) wMax = qMax(wMax, fm.horizontalAdvance(action));
    const QRect panel(12, 12, wMax + 2 * pad, rowH + hintH + actionH + 2 * pad - 2);

    painter->setPen(Qt::NoPen);
    painter->setBrush(QColor(0, 0, 0, 150));
    painter->drawRoundedRect(panel, 5, 5);

    painter->setPen(QColor(235, 235, 235));
    painter->drawText(QRect(panel.left() + pad, panel.top() + pad, wMax, rowH),
                      Qt::AlignVCenter | Qt::AlignLeft, line);
    if (!hint.isEmpty()) {
        painter->setFont(hf);
        painter->setPen(QColor(150, 150, 150));
        painter->drawText(QRect(panel.left() + pad, panel.top() + pad + rowH,
                                wMax, hintH),
                          Qt::AlignVCenter | Qt::AlignLeft, hint);
    }
    if (!action.isEmpty()) {
        /* Underlined and blue, so it reads as something to click; the chip's whole line
           takes the click (mousePressEvent). */
        const QRect text(panel.left() + pad, panel.top() + pad + rowH + hintH, wMax,
                         actionH);
        f.setUnderline(true);
        painter->setFont(f);
        painter->setPen(maskLegendActionHover ? QColor(200, 226, 255)
                                              : QColor(120, 185, 255));
        painter->drawText(text, Qt::AlignVCenter | Qt::AlignLeft, action);
        maskLegendActionRect = text.adjusted(-pad, 0, pad, pad - 2);
    }
    painter->restore();
}

void ImageView::toggleMaskTint()
{
    /* "M"/"O": flip the mask overlay tint hidden/shown so the user can see the image
       without the red coverage. Works while editing a mask AND while a committed-mask
       tint is displayed (maskEditMode off but a tint is present). */
    if (!maskTintAvailable()) return;
    maskTintHidden = !maskTintHidden;
    emit maskTintVisibilityChanged(!maskTintHidden);
    viewport()->update();
    syncUnfoldedFrameNeed();
}

void ImageView::hideMaskTint()
{
    /* An adjustment slider (Basic/Color/Effects) was changed; get the red coverage out of
       the way so the user sees the effect on the masked pixels. Re-shown only by an
       explicit toggle ("M"/"O", the tint button, the scope menu). Applies to the
       committed-mask display too. */
    if (maskTintHidden || !maskTintAvailable()) return;
    maskTintHidden = true;
    emit maskTintVisibilityChanged(false);
    viewport()->update();
    syncUnfoldedFrameNeed();
}

void ImageView::showMaskTint()
{
    /* Un-hide the tint. The overlay starts hidden and is shown by an explicit toggle
       (toggleMaskTint) or here, when a new submask is chosen in the mask tools menu
       (DevelopProperties::maskOverlayShowRequested). The scope-selection auto-show
       (maskTintShowRequested) has been disconnected since 2026-10-07. */
    if (!maskTintHidden) return;
    maskTintHidden = false;
    emit maskTintVisibilityChanged(true);
    viewport()->update();
    syncUnfoldedFrameNeed();
}

void ImageView::setMaskTintPeek(bool on)
{
    if (maskTintPeek == on) return;
    maskTintPeek = on;
    viewport()->update();
    syncUnfoldedFrameNeed();
}

void ImageView::setMaskFeather(double feather)
{
    if (isPaintingSky()) return;        // the Sky submask's Feather, not the brush's
    maskFeather = feather;
    if (maskIsContent()) rebuildContentPreview();   // feather softens the tint edge
    /* Content tints stay visible without hover, so repaint on any edit-mode change (the dock has the
       pointer while adjusting Feather); geometric tools only matter under the cursor. */
    if (maskEditMode && (maskHover || maskIsContent())) viewport()->update();
}

void ImageView::setMaskLinearAngle(double deg)
{
/*
    Rotate p1->p2 about the centre to `deg` on screen (mask-frame px). The span is
    rescaled so it keeps the same fraction of the frame's extent along the new direction
    (|ux| + |uy| in normalized coords, as in maskLinearDragEnd): Feather keeps meaning
    "this % of the frame" at every angle rather than drifting as the gradient turns.
*/
    if (!maskEditMode || (maskTool != 0 && !maskIsBeam())) return;
    const QSizeF fr = maskNormFrameSize();
    const double fw = fr.width() > 0 ? fr.width() : 1.0;
    const double fh = fr.height() > 0 ? fr.height() : 1.0;
    const QPointF c = (maskP1 + maskP2) / 2.0;
    const QPointF d = maskP2 - maskP1;
    const double dl = std::hypot(d.x(), d.y());
    if (dl <= 1e-9) return;
    if (maskIsBeam()) {
        /* The Beam keeps its spine's ON-SCREEN length: its taper is a slope along that
           length, so rescaling it the Linear way would change the beam's shape. */
        const double rad = qDegreesToRadians(deg);
        const double halfPx = std::hypot(d.x() * fw, d.y() * fh) / 2.0;
        const QPointF h(-std::sin(rad) * halfPx / fw, std::cos(rad) * halfPx / fh);
        maskP1 = c - h;
        maskP2 = c + h;
        viewport()->update();
        emit maskGeometryChanged(maskParamsJson());
        return;
    }
    const double fullOld = (std::abs(d.x()) + std::abs(d.y())) / dl;
    const double rad = qDegreesToRadians(deg);
    QPointF u(-std::sin(rad) / fw, std::cos(rad) / fh);  // px direction -> normalized
    const double ul = std::hypot(u.x(), u.y());
    if (ul <= 1e-12) return;
    u /= ul;
    const double span = dl / fullOld * (std::abs(u.x()) + std::abs(u.y()));
    maskP1 = c - u * (span / 2.0);
    maskP2 = c + u * (span / 2.0);
    viewport()->update();
    emit maskGeometryChanged(maskParamsJson());     // store + history + re-composite
}

double ImageView::maskLinearAngle() const
{
    const QSizeF fr = maskNormFrameSize();
    const double fw = fr.width() > 0 ? fr.width() : 1.0;
    const double fh = fr.height() > 0 ? fr.height() : 1.0;
    const double dx = (maskP2.x() - maskP1.x()) * fw;
    const double dy = (maskP2.y() - maskP1.y()) * fh;
    if (std::abs(dx) + std::abs(dy) <= 1e-12) return 0.0;
    return qRadiansToDegrees(std::atan2(-dx, dy));
}

void ImageView::setMaskInverted(bool inverted)
{
    maskInverted = inverted;
    if (maskTool == 2) brushRebuildPreview();    // invert is baked into the tint image
    if (maskIsContent()) rebuildContentPreview();   // invert flips the tint coverage
    if (maskEditMode && (maskHover || maskIsContent())) viewport()->update();
}

void ImageView::setMaskRangeParams(const QString &paramsJson)
{
    /* Depth (lo/hi) and Lighting come this way too. */
    if (!maskIsRange() && !maskIsDepth() && !maskIsLight()) return;
    maskRangeParams = paramsJson;
    if (maskIsLight()) lightCanvas->setParams(paramsJson);
    rebuildContentPreview();
    if (maskEditMode && (maskHover || maskIsContent())) viewport()->update();
}

QColor ImageView::maskTintColor() const
{
    /* The submask's own live preview (mid-drag / mid-stroke, before the composite
       rebuilds). The overlay speaks ONE color: the op is read off the veil, which
       previews the OUTCOME (MW::updateMaskOverlayTint), and off the op-indicator chip --
       never off the color. Same color as the veil so nothing flickers on release. */
    return G::maskOverlayColor;
}

void ImageView::setMaskBrushSettings(double size, double feather, double flow, bool autoMask)
{
    maskBrushSize = size;
    maskFeather = feather;
    maskBrushFlow = flow;
    maskBrushAutoMask = autoMask;
    if (maskEditMode && maskHover) viewport()->update();   // cursor preview (Stage 2)
}

/* ========================= Develop crop editing (Transform panel) =========================
   The crop tool NEVER changes the view transform (no zoom, no auto-pan): the user keeps full
   control of zoom/pan. cropN (normalized image coords) is the source of truth; cropFrameVp (the
   on-screen frame) is derived from it. Handles resize the frame over a STATIC canvas; the crop is
   repositioned by PANNING the canvas under the fixed frame (normal pan; cropN recomputed as the
   image slides). When the user zooms or the window resizes, the frame tracks the same content
   (cropSyncFrameFromN). beginCropEdit/endCropEdit only toggle the overlay -- they leave the image
   exactly where the user had it. */

/* Same frame SHAPE: the crop / straighten / warp a frame was made with. Left out:
   cropAspect (the ratio CHOSEN, not the frame -- a full-frame crop saved under "3 x 2"
   is the same frame as no crop), renderFolds (pixels, not shape) and show (already
   applied in the geometry a render reports). */
static bool sameFrameGeometry(const Geometry &a, const Geometry &b)
{
    if (a.cropX != b.cropX || a.cropY != b.cropY ||
        a.cropW != b.cropW || a.cropH != b.cropH ||
        a.straighten != b.straighten || a.hasWarp != b.hasWarp) return false;
    if (a.hasWarp)
        for (int i = 0; i < 8; ++i) if (a.quad[i] != b.quad[i]) return false;
    return true;
}

void ImageView::beginCropEdit(double aspect, bool locked, bool flipped, QRectF initialCrop)
{
    if (G::isLogger) G::log("ImageView::beginCropEdit");
    if (!pmItem) return;

    cropAspect = aspect;
    cropAspectLocked = locked;
    cropAspectFlipped = flipped;
    cropSeat(initialCrop);

    cropEditMode = true;
    cropWarp = false;                 // always start as a plain rectangle crop
    cropPanCancelled = false;
    cropAltHeld = cropCmdHeld = cropShiftHeld = false;
    cropLevelMode = cropLevelDragging = false;
    cropDrag = -1;
    cropDrawStarted = false;
    syncUnfoldedFrameNeed();          // a Rectify's quad is gone: the pattern comes back
    cropFlipPrevN = cropFlipResultN = QRectF();   // no flip stash into a new session
    cropPendingRefit = false;
    cropConfirmed = false;
    /* Not on screen yet (a cropped frame, another image, the frame before a warp or
       straighten): the session is open but the overlay waits for its canvas -- drawing
       it now would put the frame in the wrong place. cropUpdateCanvasReady seats and
       shows it when the canvas lands. */
    cropCanvasPending = !cropCanvasMatches();
    if (cropCanvasPending) {
        viewport()->update();
        return;
    }
    cropConfirmed = true;
    /* Give the view room to pan even at fit zoom (so the image can be dragged under the fixed
       frame, with parts moving off the central widget) WITHOUT changing the zoom: only the
       scrollable area grows, not the transform. Restored in endCropEdit. */
    cropSetPanSceneRect();
    cropSyncFrameFromN();             // derive the on-screen frame from cropN (no transform change)
    cropSyncModifiers();              // picks the crop / level / handle cursor under the pointer
    viewport()->update();
    cropEmitChanged();
}

void ImageView::cropSeat(QRectF initialCrop)
{
    /* Start from the stored crop (re-entering an already-cropped image), else the full
       image (or the aspect-constrained largest inscribed rect). */
    cropSeatFromN = initialCrop;
    cropSeatAspect = cropAspect;
    cropN = (initialCrop.isValid() && !initialCrop.isNull()) ? initialCrop
                                                             : QRectF(0.0, 0.0, 1.0, 1.0);
    if (cropN == QRectF(0.0, 0.0, 1.0, 1.0)) cropFitLargestToAspect();
    if (cropAspect < 0.0) cropResolveCustomAspect();
    /* A locked ratio is enforced from the start: a stored crop composed under another
       ratio (or freely) is reshaped about its centre before the user touches it. */
    else if (cropAspectLocked) {
        const qreal r = cropFrameAspect(), t = cropLockedAspect();
        if (r > 0.0 && t > 0.0 && qAbs(r / t - 1.0) > 0.005) cropRefitToAspect();
    }
    cropSeatResultN = cropN;
    const QSizeF c = cropCanvasSize();
    cropSeatCanvasAspect = (c.height() > 0.0) ? c.width() / c.height() : 0.0;
}

void ImageView::cropReseatIfCanvasChanged()
{
/*
    The fit in cropSeat is made in NORMALIZED coords against the canvas on screen, so it
    is only right if that canvas is this image. It may not be. A loupe miss leaves the
    PREVIOUS picture up (loadImage paints nothing until the decode lands), and R can be
    pressed in that gap. Seen 2026-11-16 going from a 16 x 9-cropped image (Browse shows
    its cropped devPreview) to an uncropped 3:2 one: 16 x 9 fitted to a 16 x 9 canvas is
    the whole frame, (0,0,1,1), so when the 3:2 picture landed the locked crop read as
    "As shot". E then R worked because the image was cached by then.

    So when the canvas changes shape under a frame the user has not touched (cropN is
    still what seating produced), seat it again against the real image. Called from
    cropRestorePanRoom, which every pixmap swap during a crop session goes through.
*/
    if (!cropSeatResultN.isValid() || cropWarp) return;
    const QSizeF c = cropCanvasSize();
    if (c.height() <= 0.0 || cropSeatCanvasAspect <= 0.0) return;
    const qreal a = c.width() / c.height();
    if (qAbs(a / cropSeatCanvasAspect - 1.0) <= 0.005) return;   // same shape
    if (cropN != cropSeatResultN) {          // the user has reshaped it: theirs now
        cropSeatResultN = QRectF();
        return;
    }
    if (G::isLogger) G::log("ImageView::cropReseatIfCanvasChanged");
    if (cropSeatAspect < 0.0) cropAspect = cropSeatAspect;   // Custom: re-resolve
    cropSeat(cropSeatFromN);
    cropFlipPrevN = cropFlipResultN = QRectF();
    /* Commit the corrected frame (cropSettled), but not from inside the pixmap swap
       that got us here. */
    QTimer::singleShot(0, this, [this]{ if (cropActive()) cropEmitChanged(); });
}

void ImageView::setCropCanvas(const QString &path, const Geometry &canvas,
                              const Geometry &stored, const Geometry &browse)
{
    cropCanvasPath = path;
    cropCanvasGeom = canvas;
    cropStoredGeom = stored;
    cropBrowseGeom = browse;
}

Geometry ImageView::cropShownGeometry() const
{
    switch (shownFrame) {
    case ShownFrame::Render:       return developGeom;
    case ShownFrame::DevPreview:   return cropStoredGeom;
    case ShownFrame::BrowseDecode: return cropBrowseGeom;
    default:                       return Geometry();     // Decode, Embedded: the file
    }
}

bool ImageView::cropCanvasMatches() const
{
/*
    The loupe shows the crop-free canvas of the image being cropped. Not the PREVIOUS
    image (a loupe miss leaves it up), and not a frame of this one with a different
    geometry: the cropped result or cropped devPreview when R opens on a cropped image,
    the unwarped frame while a Rectify renders. Without a target (setCropCanvas never
    called) the frame on screen is trusted, as it always was.
*/
    if (!pmItem || !pmItem->isVisible()) return false;
    if (cropCanvasPath.isEmpty()) return true;
    if (currentImagePath != cropCanvasPath) return false;
    if (shownFrame == ShownFrame::None) return false;
    return sameFrameGeometry(cropShownGeometry(), cropCanvasGeom);
}

void ImageView::cropUpdateCanvasReady()
{
/*
    Called after every pixmap swap (setDevelopPreview, loadImage, loadImageInterim) and
    on a change of image. Latches cropCanvasPending. On the canvas arriving the overlay
    is seated (cropSeat again, if the user has not reshaped the frame -- they cannot while
    it is hidden), given its pan room and shown, and the frame is committed on the next
    tick. On the canvas going away the overlay hides until the next one lands.
*/
    if (!cropEditMode) return;
    const bool ready = cropCanvasMatches();
    if (ready != cropCanvasPending) return;                // no change
    cropCanvasPending = !ready;
    if (!ready) {
        cropDrag = -1;
        cropDrawStarted = false;
        cropLevelDragging = false;
        viewport()->update();
        return;
    }
    if (G::isLogger) G::log("ImageView::cropUpdateCanvasReady");
    if (cropSeatResultN.isValid() && cropN == cropSeatResultN) {
        if (cropSeatAspect < 0.0) cropAspect = cropSeatAspect;   // Custom: re-resolve
        cropSeat(cropSeatFromN);
    }
    else if (cropPendingRefit) {
        /* An aspect or flip chosen while hidden, on a frame not seated by
           beginCropEdit (a navigation): apply it as setCropAspect would have. */
        if (cropAspect < 0.0) cropResolveCustomAspect();
        if (cropAspect <= 0.0) cropFitLargestToAspect();
        else                   cropRefitToAspect();
    }
    cropPendingRefit = false;
    cropConfirmed = true;
    const QPointF c = mapToScene(viewport()->rect().center());
    cropSetPanSceneRect();
    centerOn(c);
    cropSyncFrameFromN();
    cropSyncModifiers();
    viewport()->update();
    QTimer::singleShot(0, this, [this]{ if (cropActive()) cropEmitChanged(); });
}

void ImageView::cropPaintResult(const QRectF &n, const Geometry &committed)
{
/*
    Closing the crop: put the committed crop of the frame ALREADY ON SCREEN up at once.
    The cropped render takes a proxy tick or more, and until it lands the loupe showed
    the whole uncropped frame -- the flash on R, the Transform eye, or leaving Develop.
    Cropping the canvas is exactly what the render's crop stage does (a copy, after
    straighten / warp, which the canvas already carries), so the render that replaces
    this is the same picture: at most it pops in sharper. Paired with the committed
    geometry so the mask overlays map through the crop meanwhile.
*/
    const QPixmap pm = pmItem->pixmap();
    const QSize disp = pmItem->displaySize();
    if (pm.isNull() || disp.isEmpty()) return;
    const QRectF nn = n.intersected(QRectF(0.0, 0.0, 1.0, 1.0));
    if (nn.isEmpty() || nn == QRectF(0.0, 0.0, 1.0, 1.0)) return;   // nothing to crop
    const QRect src = QRect(qRound(nn.x() * pm.width()), qRound(nn.y() * pm.height()),
                            qRound(nn.width() * pm.width()),
                            qRound(nn.height() * pm.height())) & pm.rect();
    if (src.isEmpty()) return;
    const QSize shown(qMax(1, qRound(nn.width() * disp.width())),
                      qMax(1, qRound(nn.height() * disp.height())));
    if (G::isLogger) G::log("ImageView::cropPaintResult");
    setDevelopGeometry(committed, developGeomSrc);
    setDevelopPreviewPixmap(pm.copy(src), shown);
}

void ImageView::cropSetPanSceneRect()
{
    /* Pad the scene by one image size on every side so the canvas can be panned under the
       fixed crop frame even at fit zoom. Anything that resets the scene rect to the image
       bounds while cropping (a refit when the render changes size) must call this again. */
    const QRectF imgScene = pmItem->mapToScene(pmItem->boundingRect()).boundingRect();
    setSceneRect(imgScene.adjusted(-imgScene.width(), -imgScene.height(),
                                    imgScene.width(),  imgScene.height()));
}

void ImageView::cropRestorePanRoom()
{
/*
    Re-pad the scene after a pixmap swap reset it to the image bounds while the crop tool
    is open. Without the pad the scroll range is 0 at fit zoom and dragging the image
    under the frame does nothing -- seen when a loupe reload (loadImage from an image
    cache refresh) lands mid-crop: a landscape crop on a portrait image could not be
    moved up or down. Keeps the scene point at the viewport centre, so a zoomed view
    does not jump; at fit that point is the image centre.
*/
    if (!cropActive()) return;
    cropReseatIfCanvasChanged();     // the frame may have been fitted to the last picture
    const QPointF c = mapToScene(viewport()->rect().center());
    cropSetPanSceneRect();
    centerOn(c);
    cropSyncFrameFromN();
    viewport()->update();
}

void ImageView::endCropEdit(const Geometry *committed)
{
    if (!cropEditMode) return;
    if (G::isLogger) G::log("ImageView::endCropEdit");
    /* Only a frame that is the session's canvas can be cropped to the result: a hidden
       overlay means the loupe shows something else, and an untraced quad is no crop.
       The result must also be a crop OF that canvas: a cancel restores the straighten
       and warp from before the session, which the canvas may no longer carry. */
    bool paintResult = committed && committed->show && !cropCanvasPending
                       && !cropWarp && pmItem && pmItem->isVisible();
    if (paintResult) {
        Geometry uncropped = *committed;
        uncropped.cropX = uncropped.cropY = 0.0;
        uncropped.cropW = uncropped.cropH = 1.0;
        uncropped.cropAspect = 0.0;
        paintResult = sameFrameGeometry(uncropped, cropShownGeometry());
    }
    if (cropInsidePan) {             // closed mid-pan: the override goes with the tool
        cropInsidePan = false;
        spacePanOverride = false;
    }
    cropEditMode = false;
    cropWarp = false;
    cropPanCancelled = false;
    cropSeatResultN = QRectF();      // no re-seat outside a session
    cropCanvasPending = false;
    cropConfirmed = false;
    cropPendingRefit = false;
    cropAltHeld = cropCmdHeld = cropShiftHeld = false;
    cropLevelMode = cropLevelDragging = false;
    cropDrag = -1;
    cropDrawStarted = false;
    syncUnfoldedFrameNeed();
    /* Restore the normal scrollable area and re-centre the (possibly panned) image. Zoom is left
       as the user set it. */
    setSceneRect(scene->itemsBoundingRect());
    centerOn(pmItem);
    setCursor(isScrollable ? Qt::OpenHandCursor : Qt::ArrowCursor);
    viewport()->update();            // clear the overlay; the view transform is untouched
    if (paintResult)
        cropPaintResult(QRectF(committed->cropX, committed->cropY,
                               committed->cropW, committed->cropH), *committed);
    // drop the live "Cropped: WxH" (a cancel leaves no saved crop to refresh it)
    emit updateStatus(true, "", "ImageView::endCropEdit");
}

void ImageView::beginKaleido(QPointF centreN, double angleDeg, int segments,
                             double diskRadius)
{
/*
    Arm (or re-sync) the Kaleido overlay. The loupe is showing the RENDERED kaleidoscope
    here (MW leaves the crop overlay and applies the whole geometry), so the handles sit
    in displayed-image coords and need no geometry mapping.
*/
    if (G::isLogger) G::log("ImageView::beginKaleido");
    const bool wasActive = kaleidoMode && kaleidoKind == 0;
    kaleidoKind = 0;
    kaleidoShowCentre = kaleidoShowSpoke = true;
    kaleidoMode = true;
    kaleidoC = centreN;
    kaleidoAngleDeg = angleDeg;
    kaleidoSegs = segments;
    kaleidoDisk = diskRadius;
    if (!wasActive) {
        kaleidoDrag = -1;
        setCursor(Qt::CrossCursor);
    }
    viewport()->update();
}

void ImageView::beginBlurHandles(QPointF centreN, double angleDeg, int type,
                                 double bandHalf, double bandRamp)
{
    if (G::isLogger) G::log("ImageView::beginBlurHandles");
    const bool wasActive = kaleidoMode && kaleidoKind == 1;
    kaleidoKind = 1;
    kaleidoMode = true;
    kaleidoC = centreN;
    kaleidoAngleDeg = angleDeg;
    kaleidoSegs = 0;
    kaleidoDisk = 0.0;
    /* ArtBlur::Type: 1 Motion, 2 Spin, 3 Zoom, 4 Tilt-shift. */
    kaleidoShowCentre = (type == 2 || type == 3 || type == 4);
    kaleidoShowSpoke  = (type == 1 || type == 4);
    blurBandHalf = (type == 4) ? bandHalf : 0.0;
    blurBandRamp = (type == 4) ? bandRamp : 0.0;
    if (!wasActive) {
        kaleidoDrag = -1;
        setCursor(Qt::CrossCursor);
    }
    viewport()->update();
}

QPointF ImageView::effNormToVp(QPointF n) const
{
    if (kaleidoKind == 1) return maskNormToViewport(n);
    const QRectF br = pmItem->boundingRect();
    const QPointF item(br.left() + n.x() * br.width(), br.top() + n.y() * br.height());
    return QPointF(mapFromScene(pmItem->mapToScene(item)));
}

bool ImageView::effVpToNorm(QPointF vp, QPointF &n) const
{
    const QRectF br = pmItem->boundingRect();
    if (br.width() <= 0 || br.height() <= 0) return false;
    if (kaleidoKind == 1) n = maskViewportToNorm(vp.toPoint());
    else {
        const QPointF item = pmItem->mapFromScene(mapToScene(vp.toPoint()));
        n = QPointF((item.x() - br.left()) / br.width(), (item.y() - br.top()) / br.height());
    }
    n = QPointF(qBound(0.0, n.x(), 1.0), qBound(0.0, n.y(), 1.0));
    return true;
}

QPointF ImageView::effDirVp(double angleDeg) const
{
    /* The kaleidoscope's angle IS a screen angle (its space is the displayed image).
       The blur's is an angle in its FRAME's pixels, so a straightened or warped
       geometry turns it on screen: map a short step through the geometry. */
    const double a = angleDeg * 0.017453292519943295;
    if (kaleidoKind != 1) return QPointF(std::cos(a), std::sin(a));
    const QSizeF fs = maskNormFrameSize();
    if (fs.isEmpty()) return QPointF(std::cos(a), std::sin(a));
    const double step = 0.05 * std::max(fs.width(), fs.height());
    const QPointF n2 = kaleidoC + QPointF(std::cos(a) * step / fs.width(),
                                          std::sin(a) * step / fs.height());
    const QPointF d = effNormToVp(n2) - effNormToVp(kaleidoC);
    const double len = std::hypot(d.x(), d.y());
    return len > 1e-9 ? d / len : QPointF(std::cos(a), std::sin(a));
}

double ImageView::effAngleAt(QPointF vp) const
{
    if (kaleidoKind != 1) {
        const QPointF d = vp - kaleidoCentreVp();
        return std::atan2(d.y(), d.x()) * 57.29577951308232;
    }
    /* In frame pixels, so it is the angle the render uses. */
    const QSizeF fs = maskNormFrameSize();
    const QPointF n = maskViewportToNorm(vp.toPoint());
    return std::atan2((n.y() - kaleidoC.y()) * fs.height(),
                      (n.x() - kaleidoC.x()) * fs.width()) * 57.29577951308232;
}

void ImageView::emitEffectEdited(bool finished)
{
    if (kaleidoKind == 1)
        emit blurHandlesEdited(kaleidoC.x(), kaleidoC.y(), kaleidoAngleDeg, finished);
    else
        emit kaleidoEdited(kaleidoC.x(), kaleidoC.y(), kaleidoAngleDeg, finished);
}

void ImageView::endKaleido()
{
    if (!kaleidoMode) return;
    if (G::isLogger) G::log("ImageView::endKaleido");
    kaleidoMode = false;
    kaleidoDrag = -1;
    setCursor(isScrollable ? Qt::OpenHandCursor : Qt::ArrowCursor);
    viewport()->update();
}

QPointF ImageView::kaleidoCentreVp() const
{
    return effNormToVp(kaleidoC);
}

QPointF ImageView::kaleidoSpokeVp() const
{
    /* A fixed SCREEN distance, so the handle is grabbable at any zoom. */
    const double kSpokePx = 80.0;
    return kaleidoCentreVp() + effDirVp(kaleidoAngleDeg) * kSpokePx;
}

int ImageView::kaleidoHitTest(QPoint vp) const
{
    const double kGrabPx = 10.0;
    if (kaleidoShowSpoke && QLineF(kaleidoSpokeVp(), QPointF(vp)).length() <= kGrabPx)
        return 1;
    if (kaleidoShowCentre && QLineF(kaleidoCentreVp(), QPointF(vp)).length() <= kGrabPx)
        return 0;
    return -1;
}

void ImageView::kaleidoDrawOverlay(QPainter *painter)
{
    const QRectF br = pmItem->boundingRect();
    if (br.width() <= 0 || br.height() <= 0) return;
    painter->save();
    painter->resetTransform();
    painter->setRenderHint(QPainter::Antialiasing, true);

    const QPointF c = kaleidoCentreVp();
    /* Seams: one faint line per wedge edge, out to the image's on-screen bounds (long
       enough to leave it from any centre; clipped to the image). */
    const QRectF imgVp = QRectF(mapFromScene(pmItem->mapToScene(br.topLeft())),
                                mapFromScene(pmItem->mapToScene(br.bottomRight())))
                             .normalized();
    const double reach = std::hypot(imgVp.width(), imgVp.height()) * 2.0;
    painter->setClipRect(imgVp);
    if (kaleidoSegs >= 2) {
        QPen seam(QColor(255, 255, 255, 70));
        seam.setWidthF(1.0); seam.setCosmetic(true); seam.setStyle(Qt::DashLine);
        painter->setPen(seam);
        for (int k = 1; k < kaleidoSegs; ++k) {
            const double a = (kaleidoAngleDeg + 360.0 * k / kaleidoSegs) * 0.017453292519943295;
            painter->drawLine(c, c + QPointF(std::cos(a), std::sin(a)) * reach);
        }
    }
    /* Hyperbolic: the disk's rim (the seams run on through it: diameters are
       geodesics, so they mirror the whole tiling). Polar: the planet's edge, where
       the top of the photo lies. */
    if (kaleidoKind == 0 && kaleidoDisk > 0.0) {
        const double r = kaleidoDisk * 0.5 * std::min(imgVp.width(), imgVp.height());
        QPen rim(QColor(255, 255, 255, 110));
        rim.setWidthF(1.0); rim.setCosmetic(true); rim.setStyle(Qt::DashLine);
        painter->setPen(rim);
        painter->setBrush(Qt::NoBrush);
        painter->drawEllipse(c, r, r);
    }
    /* Tilt-shift: the sharp band's two edges (solid) and where the blur reaches full
       strength (dashed), along the band's direction through the centre. */
    if (kaleidoKind == 1 && blurBandHalf > 0.0) {
        const QSizeF fs = maskNormFrameSize();
        if (!fs.isEmpty()) {
            const double L = std::max(fs.width(), fs.height());
            const double a = kaleidoAngleDeg * 0.017453292519943295;
            const QPointF nrm(-std::sin(a) * L / fs.width(), std::cos(a) * L / fs.height());
            const QPointF dir = effDirVp(kaleidoAngleDeg);
            auto edge = [&](double off, bool dashed) {
                const QPointF p = effNormToVp(kaleidoC + nrm * off);
                QPen pen(QColor(255, 255, 255, dashed ? 90 : 170));
                pen.setWidthF(1.0); pen.setCosmetic(true);
                if (dashed) pen.setStyle(Qt::DashLine);
                painter->setPen(pen);
                painter->drawLine(p - dir * reach, p + dir * reach);
            };
            for (double sgn : {-1.0, 1.0}) {
                edge(sgn * blurBandHalf, false);
                edge(sgn * (blurBandHalf + blurBandRamp), true);
            }
        }
    }
    painter->setClipping(false);

    QPen halo(QColor(0, 0, 0, 160)); halo.setWidthF(3.0); halo.setCosmetic(true);
    QPen line(QColor(255, 235, 90, 240)); line.setWidthF(1.4); line.setCosmetic(true);
    /* The spoke: the seam the angle handle sits on, drawn solid to the handle. */
    const QPointF h = kaleidoSpokeVp();
    if (kaleidoShowSpoke) {
        painter->setPen(halo); painter->drawLine(c, h);
        painter->setPen(line); painter->drawLine(c, h);
    }

    /* Handles: a ring + crosshair at the centre, a dot at the spoke's end. */
    const double rc = 8.0, rh = 5.5;
    if (kaleidoShowCentre) {
        painter->setBrush(Qt::NoBrush);
        painter->setPen(halo);
        painter->drawEllipse(c, rc, rc);
        painter->drawLine(c - QPointF(rc + 4, 0), c + QPointF(rc + 4, 0));
        painter->drawLine(c - QPointF(0, rc + 4), c + QPointF(0, rc + 4));
        QPen white(QColor(255, 255, 255, 240)); white.setWidthF(1.4); white.setCosmetic(true);
        painter->setPen(white);
        painter->drawEllipse(c, rc, rc);
        painter->drawLine(c - QPointF(rc + 4, 0), c + QPointF(rc + 4, 0));
        painter->drawLine(c - QPointF(0, rc + 4), c + QPointF(0, rc + 4));
    }
    else if (kaleidoShowSpoke) {
        /* A Motion spoke has no centre to drag: a small anchor dot says where it starts. */
        painter->setPen(halo);
        painter->setBrush(QColor(255, 255, 255, 200));
        painter->drawEllipse(c, 3.0, 3.0);
    }
    if (kaleidoShowSpoke) {
        painter->setPen(halo);
        painter->setBrush(QColor(255, 235, 90, 240));
        painter->drawEllipse(h, rh, rh);
    }
    painter->restore();
}

void ImageView::syncUnfoldedFrameNeed()
{
    const bool need = needsUnfoldedFrame();
    if (need == lastNeedsUnfolded) return;
    lastNeedsUnfolded = need;
    emit unfoldedFrameNeedChanged();
}

void ImageView::cropClampN()
{
    if (cropN.left()   < 0.0) cropN.moveLeft(0.0);
    if (cropN.top()    < 0.0) cropN.moveTop(0.0);
    if (cropN.right()  > 1.0) cropN.moveRight(1.0);
    if (cropN.bottom() > 1.0) cropN.moveBottom(1.0);
}

QSizeF ImageView::cropCanvasSize() const
{
/*
    The frame cropN is normalized in: the geometry stage's output with the crop REMOVED
    (straighten / warp kept), which is what the loupe shows once the crop session's own
    render has landed.

    NOT pmItem WHILE THE LOUPE STILL SHOWS THE CROPPED RENDER. Pressing R on a cropped
    image starts the overlay before the full-frame render arrives, so pmItem is the old
    16 x 9 crop result. Fitting a stored 16 x 9 crop of a 3:2 frame against that pixmap
    read it as the wrong ratio, cropRefitToAspect grew it to the whole pixmap (0,0,1,1),
    and when the 3:2 frame arrived the overlay showed the uncropped frame. developGeom
    is still the geometry that render was made with, so the uncropped canvas is
    recomputed from it. Only the aspect is used by the callers that need this.
*/
    if (!developGeomSrc.isEmpty() && !developGeom.cropIsIdentity()) {
        Geometry g = developGeom;
        g.cropX = g.cropY = 0.0;
        g.cropW = g.cropH = 1.0;
        if (g.isIdentity()) return QSizeF(developGeomSrc);
        QSizeF out;
        CropTransform::geometryTransform(developGeomSrc.width(), developGeomSrc.height(),
                                         g, &out);
        if (!out.isEmpty()) return out;
        return QSizeF(developGeomSrc);
    }
    return pmItem ? pmItem->boundingRect().size() : QSizeF();
}

qreal ImageView::cropFrameAspect() const
{
    const QSizeF br = cropCanvasSize();
    const qreal h = cropN.height() * br.height();
    return (h > 0.0) ? cropN.width() * br.width() / h : 0.0;
}

void ImageView::cropResolveCustomAspect()
{
    const qreal r = cropFrameAspect();
    if (r <= 0.0) { cropAspect = 0.0; return; }   // no image yet: behave as "As shot"
    cropAspect = cropAspectFlipped ? 1.0 / r : r;
}

void ImageView::cropFitLargestToAspect()
{
    /* Grow the crop to the LARGEST rect of the (flip-aware) target aspect that fits the
       image, keeping the current centre. For "As shot" unflipped that is the whole frame,
       which is what picking it has to give back. */
    const double a = cropTargetAspect();
    if (a <= 0.0 || !pmItem) return;
    const QSizeF br = cropCanvasSize();
    if (br.width() <= 0.0 || br.height() <= 0.0) return;
    const double imgA = br.width() / br.height();
    const QPointF c = cropN.center();
    double w = 1.0, h = 1.0;
    if (a > imgA) h = imgA / a;   // wider than the image -> limit height
    else          w = a / imgA;   // taller -> limit width
    cropN = QRectF(c.x() - w / 2.0, c.y() - h / 2.0, w, h);
    cropClampN();
}

void ImageView::cropRefitToAspect()
{
    /* Re-fit the current crop centre to the (flip-aware) chosen aspect, shrinking to
       stay inside the image. No-op when the aspect is free ("As shot", unlocked). */
    const double a = cropTargetAspect();
    if (a <= 0.0 || !pmItem) return;
    const QSizeF br = cropCanvasSize();
    if (br.width() <= 0.0 || br.height() <= 0.0) return;
    const QPointF c = cropN.center();
    /* Keep the current crop width, derive height from the aspect (in image-px, then
       back to normalized), then clamp into the image. */
    double w = cropN.width();
    double h = (w * br.width() / a) / br.height();
    if (h > 1.0) { h = 1.0; w = (h * br.height() * a) / br.width(); }
    cropN = QRectF(c.x() - w / 2.0, c.y() - h / 2.0, w, h);
    cropClampN();
}

void ImageView::setCropAspect(double aspect, bool locked, bool flipped, bool refit)
{
    cropAspect = aspect;
    cropAspectLocked = locked;
    cropAspectFlipped = flipped;
    if (!cropEditMode) return;
    /* Hidden (the canvas has not landed): fitting now would fit the wrong picture. The
       choice is applied when it lands (cropUpdateCanvasReady). */
    if (cropCanvasPending) {
        cropSeatAspect = aspect;
        if (refit) cropPendingRefit = true;
        return;
    }
    if (cropAspect < 0.0) cropResolveCustomAspect();   // Custom: keep the frame's ratio
    cropFlipPrevN = cropFlipResultN = QRectF();   // aspect/lock change breaks the pairing
    /* Releasing a ratio (refit == false) is not the same as choosing one: the constraint
       is gone, so dragging is free from here on, but the frame itself is left untouched --
       it is still the crop the user composed under the ratio that has just been deleted. */
    if (refit) {
        cropWarp = false;             // choosing an aspect implies a rectangle: leave warp mode
        syncUnfoldedFrameNeed();
        /* "As shot" means the frame as shot: grow back to the whole image (or the largest
           native-ratio rect, when flipped to portrait). A CHOSEN ratio instead reshapes the
           crop where it stands -- keeping its width -- so picking 16 x 9 for a tight crop
           does not blow it back up to full size. */
        if (cropAspect <= 0.0) cropFitLargestToAspect();
        else                   cropRefitToAspect();
    }
    cropSyncFrameFromN();
    viewport()->update();
    cropEmitChanged();
}

void ImageView::setCropAspectFlip(bool flipped)
{
    cropAspectFlipped = flipped;
    if (!cropEditMode || !pmItem) return;
    if (cropCanvasPending) { cropPendingRefit = true; return; }   // see setCropAspect
    cropWarp = false;
    syncUnfoldedFrameNeed();

    const QRectF before = cropN;
    /* If the crop is unchanged since the last flip, this is a straight flip-back: restore
       the exact pre-flip rect so alternating orientations does not shrink the crop. A
       manual edit in between moves cropN away from cropFlipResultN, so we recompute. */
    auto rectsClose = [](const QRectF &a, const QRectF &b) {
        return qAbs(a.x() - b.x()) < 1e-6 && qAbs(a.y() - b.y()) < 1e-6 &&
               qAbs(a.width()  - b.width())  < 1e-6 &&
               qAbs(a.height() - b.height()) < 1e-6;
    };
    const bool canRestore = cropFlipPrevN.isValid() && cropFlipResultN.isValid() &&
                            rectsClose(before, cropFlipResultN);
    if (canRestore) {
        cropN = cropFlipPrevN;
    } else {
        /* Rotate the crop box 90 degrees by swapping its pixel width and height (new
           width = old height, etc.), keeping the centre and scaling down uniformly to
           stay inside the image. A locked crop already sits at the ratio, so this lands
           on the inverted ratio; a free crop just swaps its own dimensions. */
        const QRectF br = pmItem->boundingRect();
        if (br.width() > 0.0 && br.height() > 0.0) {
            const QPointF c = cropN.center();
            double w = cropN.height() * br.height() / br.width();
            double h = cropN.width()  * br.width()  / br.height();
            double s = 1.0;
            if (w > 1.0) s = qMin(s, 1.0 / w);
            if (h > 1.0) s = qMin(s, 1.0 / h);
            w *= s; h *= s;
            cropN = QRectF(c.x() - w / 2.0, c.y() - h / 2.0, w, h);
            cropClampN();
        }
    }
    cropFlipPrevN   = before;   // this orientation; the next flip-back restores it
    cropFlipResultN = cropN;    // detect an intervening manual edit before the next flip
    cropSyncFrameFromN();
    viewport()->update();
    cropEmitChanged();
}

QRectF ImageView::cropImageOnScreenRect() const
{
    /* The image's bounding rect in viewport px, clipped to the visible viewport. */
    const QRectF imgVp = mapFromScene(pmItem->mapToScene(pmItem->boundingRect())).boundingRect();
    return imgVp.intersected(QRectF(viewport()->rect()));
}

QRectF ImageView::cropNToVpRect(const QRectF &n) const
{
    /* normalized image rect -> viewport px (tracks the current user zoom/pan). */
    const QRectF br = pmItem->boundingRect();
    const QPointF tl = mapFromScene(pmItem->mapToScene(
                           QPointF(n.left()  * br.width(), n.top()    * br.height())));
    const QPointF brp = mapFromScene(pmItem->mapToScene(
                           QPointF(n.right() * br.width(), n.bottom() * br.height())));
    return QRectF(tl, brp).normalized();
}

QPointF ImageView::cropVpToN(QPointF vp) const
{
    const QRectF br = pmItem->boundingRect();
    if (br.width() <= 0 || br.height() <= 0) return QPointF();
    const QPointF ip = pmItem->mapFromScene(mapToScene(vp.toPoint()));
    return QPointF(ip.x() / br.width(), ip.y() / br.height());
}

QPointF ImageView::cropNToVp(QPointF n) const
{
    const QRectF br = pmItem->boundingRect();
    return mapFromScene(pmItem->mapToScene(QPointF(n.x() * br.width(), n.y() * br.height())));
}

void ImageView::cropEnterWarp()
{
    /* Seed the free quad from the current rectangle (corners TL,TR,BR,BL). */
    cropQuadN[0] = cropN.topLeft();   cropQuadN[1] = cropN.topRight();
    cropQuadN[2] = cropN.bottomRight(); cropQuadN[3] = cropN.bottomLeft();
    for (int i = 0; i < 4; ++i) cropQuadVp[i] = cropNToVp(cropQuadN[i]);
    cropWarp = true;
}

QRectF ImageView::cropFrameBBoxVp() const
{
    if (!cropWarp) return cropFrameVp;
    return QPolygonF(QVector<QPointF>(cropQuadVp, cropQuadVp + 4)).boundingRect();
}

void ImageView::cropSyncFrameFromN()
{
    if (!cropActive()) return;
    if (cropWarp) { for (int i = 0; i < 4; ++i) cropQuadVp[i] = cropNToVp(cropQuadN[i]); }
    else            cropFrameVp = cropNToVpRect(cropN);
}

void ImageView::cropEmitChanged()
{
    if (cropWarp) {
        /* No rectangle while warping; emit the quad's bounding box so the persistence hook still
           gets a sane value (the real quad geometry lands with the warp engine). */
        const QRectF b = QPolygonF(QVector<QPointF>(cropQuadN, cropQuadN + 4))
                             .boundingRect().intersected(QRectF(0, 0, 1, 1));
        emit cropChanged(b.x(), b.y(), b.width(), b.height());
        return;
    }
    cropN = cropN.intersected(QRectF(0, 0, 1, 1));
    emit cropChanged(cropN.x(), cropN.y(), cropN.width(), cropN.height());
    if (!isLeftMouseBtnPressed) emit cropSettled();     // mid-drag ticks are not commits
}

void ImageView::cropSetRect(QRectF n)
{
    if (!cropEditMode) return;
    const QRectF stored = (n.isValid() && !n.isNull()) ? n.intersected(QRectF(0, 0, 1, 1))
                                                       : QRectF(0.0, 0.0, 1.0, 1.0);
    /* Seat it exactly as R does (cropSeat), so a locked aspect holds across navigation:
       an uncropped image gets the largest frame of the locked ratio, not the whole
       frame (seen 2026-11-16: 16 x 9 locked, step to an uncropped image, frame read
       As shot). The fit is made against the canvas on screen, which is usually still
       the image being left, so cropUpdateCanvasReady seats it again when this image
       lands -- the user cannot reshape it while it is hidden. */
    cropSeat(stored);
    cropWarp = false;                 // an untraced quad belonged to the image being left
    syncUnfoldedFrameNeed();
    cropDrag = -1;
    cropDrawStarted = false;
    cropFlipPrevN = cropFlipResultN = QRectF();   // the flip stash was the other image's
    cropPendingRefit = false;
    /* The stored crop is valid on any canvas of the image, so it may be committed at
       once. A frame seating CHANGED was fitted to a canvas that may not be this image:
       it waits for the real one (commitDevelopCrop skips it until then). */
    cropConfirmed = (cropN == stored);
    /* Usually hidden now: the loupe still shows the image being left. */
    cropUpdateCanvasReady();
    /* Not pending = this image's canvas is already on screen (cropUpdateCanvasReady
       returns early when that did not change), so the seat above was made against it:
       confirm and commit it, as the canvas landing would have. */
    if (!cropCanvasPending && !cropConfirmed) {
        cropConfirmed = true;
        QTimer::singleShot(0, this, [this]{ if (cropActive()) cropEmitChanged(); });
    }
    cropSyncFrameFromN();
    viewport()->update();
}

void ImageView::cropQuad(double q[8]) const
{
    for (int i = 0; i < 4; ++i) { q[i * 2] = cropQuadN[i].x(); q[i * 2 + 1] = cropQuadN[i].y(); }
}

QRectF ImageView::computeRectifyCrop() const
{
    if (!cropActive() || !cropWarp || !pmItem) return QRectF();
    const QImage cur = pmItem->pixmap().toImage();
    if (cur.isNull()) return QRectF();
    QPointF quadPx[4];
    for (int i = 0; i < 4; ++i)
        quadPx[i] = QPointF(cropQuadN[i].x() * cur.width(), cropQuadN[i].y() * cur.height());
    /* The crop becomes the traced quad, squared up: what the user outlined is what they
       keep (the largest inscribed rect would also keep whatever lies around it). */
    QRectF inscribed, quadNorm;
    const QImage warped = CropTransform::rectifyPerspective(cur, quadPx, inscribed, &quadNorm);
    if (warped.isNull()) return QRectF();       // degenerate quad
    return quadNorm.isValid() ? quadNorm : inscribed;
}

QRectF ImageView::cropVpRectToN(const QRectF &vp) const
{
    const QRectF br = pmItem->boundingRect();
    if (br.width() <= 0 || br.height() <= 0) return QRectF();
    const QPointF a = pmItem->mapFromScene(mapToScene(vp.topLeft().toPoint()));
    const QPointF b = pmItem->mapFromScene(mapToScene(vp.bottomRight().toPoint()));
    return QRectF(a.x() / br.width(), a.y() / br.height(),
                  (b.x() - a.x()) / br.width(), (b.y() - a.y()) / br.height());
}

int ImageView::cropHitTest(QPoint vp) const
{
    const qreal g = 14.0;       // grab radius, px
    if (cropWarp) {
        /* Warp: only the 4 free corners are handles (0..3); 8 = inside the quad (pan). */
        for (int i = 0; i < 4; ++i)
            if (QLineF(vp, cropQuadVp[i]).length() <= g) return i;
        if (QPolygonF(QVector<QPointF>(cropQuadVp, cropQuadVp + 4)).containsPoint(vp, Qt::OddEvenFill))
            return 8;
        return -1;
    }
    /* Rectangle handles 0..7: 0 TL,1 TR,2 BR,3 BL corners; 4 T,5 R,6 B,7 L edge mids. 8 = inside. */
    const QRectF f = cropFrameVp;
    if (!f.isValid()) return -1;
    const QPointF pts[8] = {
        f.topLeft(), f.topRight(), f.bottomRight(), f.bottomLeft(),
        QPointF(f.center().x(), f.top()), QPointF(f.right(), f.center().y()),
        QPointF(f.center().x(), f.bottom()), QPointF(f.left(), f.center().y())
    };
    /* Opt held = the warp tool: only the corners are handles (the side handles are not
       drawn in the red "transform" style, so they must not be grabbable either). */
    const int nHandles = cropAltHeld ? 4 : 8;
    for (int i = 0; i < nHandles; ++i)
        if (QLineF(vp, pts[i]).length() <= g) return i;
    if (f.contains(vp)) return 8;
    return -1;
}

bool ImageView::cropOwnsCanvas() const
{
/*
    The plain crop tool has the mouse: not while tracing a warp or drawing a level line,
    nor while another tool has the canvas.
*/
    if (!cropActive() || cropWarp || cropLevelMode) return false;
    return !(wbPickMode || detailPickMode || curvePickMode || pointColorPickMode
             || lensFocusPickMode || colorSampleMode || spotEditMode || kaleidoActive()
             || layerCanvas->isActive());
}

bool ImageView::cropPansAt(QPoint vp, Qt::KeyboardModifiers m) const
{
/*
    A plain press at vp runs the loupe gesture (drag pans the picture under the frame,
    click toggles the zoom): the crop tool has the canvas, vp is inside the crop frame, off
    its handles, neither Space nor a modifier is down, and the frame is smaller than the
    picture. Round the whole picture there is nothing to move, and a drag draws the first
    crop.
*/
    if (!cropOwnsCanvas() || cropPanCancelled) return false;
    if (m & (Qt::ShiftModifier | Qt::ControlModifier | Qt::AltModifier | Qt::MetaModifier))
        return false;
    if (cropHitTest(vp) != 8) return false;
    /* Measured on screen: a frame dragged to the picture's edges can be a rounded pixel
       short of them. */
    const QSizeF pic =
        mapFromScene(pmItem->mapToScene(pmItem->boundingRect())).boundingRect().size();
    return (1.0 - cropN.width()) * pic.width() > 1.5
           || (1.0 - cropN.height()) * pic.height() > 1.5;
}

void ImageView::cropUpdateHoverCursor(QPoint vp)
{
/*
    The crop tool's hover cursor. Cmd (Ctrl) held, or a level line being drawn = the
    level glyph. Over a handle = resize. Opt (Alt) held off a corner = arrow: the warp tool only
    drags corners, so there is nothing to start there. Inside a frame smaller than the
    picture = the open hand, because a drag there pans (cropPansAt). Anywhere else = the
    crop glyph, because a drag there draws a new crop.
*/
    if (cropLevelMode || cropCmdHeld) { setCursor(levelCursor); return; }
    const int h = cropHitTest(vp);
    const int maxHandle = (cropWarp || cropAltHeld) ? 3 : 7;
    if (h >= 0 && h <= maxHandle) setCursor(Qt::SizeAllCursor);
    else if (cropAltHeld)         setCursor(Qt::ArrowCursor);
    else if (cropPansAt(vp, QGuiApplication::queryKeyboardModifiers()))
                                  setCursor(Qt::OpenHandCursor);
    else                          setCursor(cropCursor);
}

void ImageView::cropSyncModifiers()
{
    if (!cropActive()) return;
    /* The key event's own modifiers lag the key being pressed/released, so read the live
       state. On macOS Qt maps Cmd to ControlModifier, so this is Cmd there and Ctrl on
       Windows/Linux -- the platform-native "command" key in both cases. */
    const Qt::KeyboardModifiers m = QGuiApplication::queryKeyboardModifiers();
    const bool alt = m & Qt::AltModifier;
    const bool cmd = m & Qt::ControlModifier;
    const bool shift = m & Qt::ShiftModifier;
    if (alt == cropAltHeld && cmd == cropCmdHeld && shift == cropShiftHeld) return;
    cropShiftHeld = shift;
    cropAltHeld = alt;
    cropCmdHeld = cmd;
    /* Mid-gesture the drag owns the cursor; only a hover is re-evaluated. */
    if (!spacePanOverride && !isLeftMouseBtnPressed)
        cropUpdateHoverCursor(viewport()->mapFromGlobal(QCursor::pos()));
    viewport()->update();
    syncUnfoldedFrameNeed();          // level / warp trace on the photo, not the pattern
}

qreal ImageView::cropRatio() const
{
    if (cropWarp || cropAspect <= 0.0) return 0.0;
    const qreal a = cropAspectFlipped ? 1.0 / cropAspect : cropAspect;
    const qreal f = cropFrameAspect();
    if (f <= 0.0 || std::abs(f / a - 1.0) > 1e-3) return 0.0;
    return a;
}

qreal ImageView::cropLockedAspect() const
{
    if (!cropAspectLocked) return 0.0;
    return cropTargetAspect();
}

qreal ImageView::cropTargetAspect() const
{
    qreal base = cropAspect;
    if (base <= 0.0) {
        /* "As shot" is a RATIO like any other -- the displayed image's native w/h -- not
           an absence of one. (Its on-screen w/h is the uniformly-scaled image, so it
           equals the image-pixel aspect.) The padlock decides whether DRAGGING is free;
           it must not decide whether picking "As shot" reshapes the crop. */
        const QSizeF br = cropCanvasSize();
        base = (br.height() > 0.0) ? br.width() / br.height() : 0.0;
    }
    if (base <= 0.0) return 0.0;
    return cropAspectFlipped ? 1.0 / base : base;
}

void ImageView::cropResizeFromHandle(QPoint vp)
{
    /* Move the active handle to vp over a STATIC image (no transform change); rebuild cropN from
       the frame rect. The part of the frame opposite the dragged handle is the anchor (stays put).
       With the aspect locked the free dimension follows so the frame keeps its ratio. The handle is
       clamped to the image's on-screen rect so the crop can never exceed the image. */
    const QRectF vr = cropImageOnScreenRect();
    const qreal x = qBound(vr.left(), qreal(vp.x()), vr.right());
    const qreal y = qBound(vr.top(),  qreal(vp.y()), vr.bottom());

    /* Warp: drag a single quad corner freely (no aspect, no opposite-anchor coupling). */
    if (cropWarp) {
        if (cropDrag < 0 || cropDrag > 3) return;
        cropQuadVp[cropDrag] = QPointF(x, y);
        cropQuadN[cropDrag]  = cropVpToN(cropQuadVp[cropDrag]);
        cropEmitChanged();
        return;
    }

    const QRectF f0 = cropFrameVp;
    const qreal a = cropLockedAspect();
    const qreal minSz = 16.0;
    QRectF f = f0;

    if (cropDrag <= 3) {                             // ---- corner ----
        /* Anchor = opposite corner. */
        QPointF anchor;
        switch (cropDrag) {
        case 0: anchor = f0.bottomRight(); break;    // TL drags
        case 1: anchor = f0.bottomLeft();  break;    // TR
        case 2: anchor = f0.topLeft();     break;    // BR
        default: anchor = f0.topRight();   break;    // BL
        }
        qreal w = qMax(minSz, std::abs(x - anchor.x()));
        qreal h = (a > 0.0) ? w / a : qMax(minSz, std::abs(y - anchor.y()));
        if (a > 0.0) {
            /* The height follows the width, so it can run off the image: cap it at the room
               on the drag side, else the clip below would break the locked ratio. */
            const qreal roomH = (y < anchor.y()) ? anchor.y() - vr.top() : vr.bottom() - anchor.y();
            if (h > roomH) h = roomH;
            w = h * a;
        }
        const qreal left = (x < anchor.x()) ? anchor.x() - w : anchor.x();
        const qreal top  = (y < anchor.y()) ? anchor.y() - h : anchor.y();
        f = QRectF(left, top, w, h);
    }
    else {                                           // ---- edge ----
        if (cropDrag == 5 || cropDrag == 7) {        // R / L edge: width changes
            const qreal anchorX = (cropDrag == 5) ? f0.left() : f0.right();
            qreal w = qMax(minSz, std::abs(x - anchorX));
            qreal h = (a > 0.0) ? w / a : f0.height();
            if (a > 0.0) {
                // the height grows about the centre: cap it at twice the nearer room
                const qreal cy = f0.center().y();
                const qreal roomH = 2.0 * qMin(cy - vr.top(), vr.bottom() - cy);
                if (h > roomH) { h = roomH; w = h * a; }
            }
            const qreal left = (x < anchorX) ? anchorX - w : anchorX;
            const qreal top = (a > 0.0) ? f0.center().y() - h / 2.0 : f0.top();
            f = QRectF(left, top, w, h);
        } else {                                     // T / B edge: height changes
            const qreal anchorY = (cropDrag == 6) ? f0.top() : f0.bottom();
            qreal h = qMax(minSz, std::abs(y - anchorY));
            qreal w = (a > 0.0) ? h * a : f0.width();
            if (a > 0.0) {
                // the width grows about the centre: cap it at twice the nearer room
                const qreal cx = f0.center().x();
                const qreal roomW = 2.0 * qMin(cx - vr.left(), vr.right() - cx);
                if (w > roomW) { w = roomW; h = w / a; }
            }
            const qreal top  = (y < anchorY) ? anchorY - h : anchorY;
            const qreal left = (a > 0.0) ? f0.center().x() - w / 2.0 : f0.left();
            f = QRectF(left, top, w, h);
        }
    }

    cropFrameVp = f.normalized().intersected(vr);
    cropN = cropVpRectToN(cropFrameVp);
    cropEmitChanged();
}

void ImageView::cropDrawNewFrom(QPoint vp)
{
    /* Rubber-band a brand-new crop from the press anchor to vp, clamped to the image's on-screen
       rect. With the aspect locked, the height follows the dragged width. */
    const QRectF vr = cropImageOnScreenRect();
    const qreal ax = qBound(vr.left(), qreal(cropDrawAnchorVp.x()), vr.right());
    const qreal ay = qBound(vr.top(),  qreal(cropDrawAnchorVp.y()), vr.bottom());
    const qreal bx = qBound(vr.left(), qreal(vp.x()), vr.right());
    const qreal by = qBound(vr.top(),  qreal(vp.y()), vr.bottom());
    qreal w = std::abs(bx - ax);
    qreal h = std::abs(by - ay);
    const qreal a = cropLockedAspect();
    if (a > 0.0) {
        /* The height follows the width; cap it at the room on the drag side so the clip
           below never breaks the locked ratio. */
        h = w / a;
        const qreal roomH = (by < ay) ? ay - vr.top() : vr.bottom() - ay;
        if (h > roomH) { h = roomH; w = h * a; }
    }
    const qreal left = (bx < ax) ? ax - w : ax;
    const qreal top  = (by < ay) ? ay - h : ay;

    cropFrameVp = QRectF(left, top, w, h).intersected(vr);
    cropN = cropVpRectToN(cropFrameVp);
    cropEmitChanged();
}

void ImageView::cropDrawOverlay(QPainter *painter, const QRectF &br)
{
    Q_UNUSED(br);
    painter->save();
    painter->resetTransform();                 // draw in viewport coords (constant on-screen size)
    painter->setRenderHint(QPainter::Antialiasing, true);

    /* "Transform" rubber band: while warping, OR while Alt/Opt is held over a rectangle crop (a
       corner drag will then pull a free perspective quad), use a RED border with CIRCULAR corner
       handles and NO intermediate side handles. The plain rectangle crop is white with square
       corner + side handles. */
    const bool transformStyle = cropWarp || cropAltHeld;
    const qreal hs = 5.0;
    const QColor gridCol(255, 255, 255, 90);
    const QColor borderCol = transformStyle ? QColor(230, 40, 40, 235) : QColor(255, 255, 255, 220);
    const QColor handleFill = transformStyle ? QColor(230, 40, 40, 240) : QColor(255, 255, 255, 235);

    auto drawHandle = [&](QPointF c) {
        if (transformStyle) painter->drawEllipse(c, hs + 1.0, hs + 1.0);   // circular
        else                painter->drawRect(QRectF(c.x() - hs, c.y() - hs, hs * 2, hs * 2));
    };

    if (cropWarp) {
        /* ---- Warp quad (TL,TR,BR,BL) ---- */
        const QPointF *q = cropQuadVp;
        QPolygonF poly(QVector<QPointF>(q, q + 4));

        QPainterPath outside; outside.addRect(QRectF(viewport()->rect()));
        QPainterPath inside;  inside.addPolygon(poly); inside.closeSubpath();
        painter->fillPath(outside.subtracted(inside), QColor(0, 0, 0, 140));

        /* A bilinear 3x3 guide grid (interpolated along the edges). */
        auto lerp = [](QPointF a, QPointF b, qreal t){ return a + (b - a) * t; };
        QPen gp(gridCol); gp.setWidthF(1.0); gp.setCosmetic(true); painter->setPen(gp);
        for (int k = 1; k <= 2; ++k) {
            const qreal t = k / 3.0;
            painter->drawLine(lerp(q[0], q[1], t), lerp(q[3], q[2], t));
            painter->drawLine(lerp(q[0], q[3], t), lerp(q[1], q[2], t));
        }
        QPen bp(borderCol); bp.setWidthF(1.5); bp.setCosmetic(true);
        painter->setPen(bp); painter->setBrush(Qt::NoBrush);
        painter->drawPolygon(poly);

        painter->setBrush(handleFill); painter->setPen(Qt::NoPen);
        for (int i = 0; i < 4; ++i) drawHandle(q[i]);
        painter->restore();
        return;
    }

    /* ---- Rectangle crop ---- */
    const QRectF f = cropFrameVp;
    if (!f.isValid()) { painter->restore(); return; }

    QPainterPath outside;
    outside.addRect(QRectF(viewport()->rect()));
    QPainterPath inside; inside.addRect(f);
    outside = outside.subtracted(inside);
    painter->fillPath(outside, QColor(0, 0, 0, 140));

    /* Rule-of-thirds grid + frame border. */
    QPen grid(gridCol); grid.setWidthF(1.0); grid.setCosmetic(true);
    painter->setPen(grid);
    for (int k = 1; k <= 2; ++k) {
        const qreal x = f.left() + f.width()  * k / 3.0;
        const qreal y = f.top()  + f.height() * k / 3.0;
        painter->drawLine(QPointF(x, f.top()), QPointF(x, f.bottom()));
        painter->drawLine(QPointF(f.left(), y), QPointF(f.right(), y));
    }
    QPen border(borderCol); border.setWidthF(1.5); border.setCosmetic(true);
    painter->setPen(border);
    painter->setBrush(Qt::NoBrush);
    painter->drawRect(f);

    /* Handles: corners always; intermediate side handles only in the plain (non-transform) style. */
    painter->setBrush(handleFill);
    painter->setPen(Qt::NoPen);
    const QPointF corners[4] = { f.topLeft(), f.topRight(), f.bottomRight(), f.bottomLeft() };
    for (const QPointF &c : corners) drawHandle(c);
    if (!transformStyle) {
        const QPointF mids[4] = {
            QPointF(f.center().x(), f.top()), QPointF(f.right(), f.center().y()),
            QPointF(f.center().x(), f.bottom()), QPointF(f.left(), f.center().y())
        };
        for (const QPointF &m : mids)
            painter->drawRect(QRectF(m.x() - hs, m.y() - hs, hs * 2, hs * 2));
    }

    cropDrawSizeLabel(painter, f);
    painter->restore();
}

QSize ImageView::cropPixelSize() const
{
/*
    The crop in the pixels it will produce, NOT the pixels on screen: the loupe shows a
    proxy, so pmItem's size is only a fallback. While the crop tool is open the render
    suppresses the crop but keeps straighten/warp, so cropN is normalized in the
    geometry stage's output canvas (developGeomOut) when there is one, else the oriented
    full frame.
*/
    QSizeF full;
    if (!developGeomOut.isEmpty())      full = developGeomOut;
    else if (!developGeomSrc.isEmpty()) full = QSizeF(developGeomSrc);
    else if (pmItem)                    full = pmItem->boundingRect().size();
    if (full.isEmpty()) return QSize();
    /* The render's own rounding (CropTransform::cropPixelRect), so the label is the size
       the crop renders and exports at, the chosen ratio included. */
    Geometry g;
    g.cropX = cropN.x(); g.cropY = cropN.y();
    g.cropW = cropN.width(); g.cropH = cropN.height();
    g.cropAspect = cropRatio();
    const QSize px = CropTransform::cropPixelRect(qRound(full.width()), qRound(full.height()),
                                                  g).size();
    return QSize(qMax(1, px.width()), qMax(1, px.height()));
}

void ImageView::cropDrawSizeLabel(QPainter *painter, const QRectF &frameVp)
{
/*
    "2032 × 2415" chip centred under the crop frame (or just inside its bottom edge when
    the frame reaches the bottom of the viewport). Painter is in viewport coords. Updated
    on every repaint, so it tracks handle drags, aspect changes and flips live.
*/
    const QSize px = cropPixelSize();
    if (px.isEmpty()) return;
    const QString text = QString("%1 %2 %3").arg(px.width()).arg(QChar(0x00D7)).arg(px.height());

    QFont font = painter->font();
    font.setPointSizeF(qMax(9.0, font.pointSizeF() > 0 ? font.pointSizeF() : 11.0));
    painter->setFont(font);
    const QFontMetricsF fm(font);
    const qreal padX = 7.0, padY = 3.0, gap = 8.0;
    const QSizeF chip(fm.horizontalAdvance(text) + 2 * padX, fm.height() + 2 * padY);

    const QRectF vr(viewport()->rect());
    qreal y = frameVp.bottom() + gap;
    if (y + chip.height() > vr.bottom() - 2.0) y = frameVp.bottom() - gap - chip.height();
    qreal x = frameVp.center().x() - chip.width() / 2.0;
    x = qBound(vr.left() + 2.0, x, vr.right() - 2.0 - chip.width());
    const QRectF r(QPointF(x, y), chip);

    painter->setPen(Qt::NoPen);
    painter->setBrush(QColor(0, 0, 0, 170));
    painter->drawRoundedRect(r, 4.0, 4.0);
    painter->setPen(QColor(255, 255, 255, 235));
    painter->drawText(r, Qt::AlignCenter, text);
}

bool ImageView::parseMaskParams(const QString &json)
{
    QJsonParseError err;
    const QJsonDocument doc = QJsonDocument::fromJson(json.toUtf8(), &err);
    if (err.error != QJsonParseError::NoError || !doc.isObject()) return false;
    const QJsonObject o = doc.object();
    if (maskTool == 2) {            // Brush: current settings (strokes handled in Stage 2)
        maskBrushSize = o.value("size").toDouble(20);
        maskBrushFlow = o.value("flow").toDouble(100);
        maskBrushAutoMask = o.value("autoMask").toBool(false);
        return true;
    }
    if (maskTool == 1) {            // Radial
        if (!o.contains("cx") || !o.contains("cy") || !o.contains("rx") || !o.contains("ry"))
            return false;
        maskC = QPointF(o["cx"].toDouble(), o["cy"].toDouble());
        maskRx = o["rx"].toDouble();
        maskRy = o["ry"].toDouble();
        maskAngle = o["angle"].toDouble();
        return true;
    }
    if (!o.contains("x1") || !o.contains("y1") || !o.contains("x2") || !o.contains("y2"))
        return false;               // Linear, Beam
    maskP1 = QPointF(o["x1"].toDouble(), o["y1"].toDouble());
    maskP2 = QPointF(o["x2"].toDouble(), o["y2"].toDouble());
    if (maskIsBeam()) {
        maskBeamWidth = o.value("width").toDouble(BeamMask::kDefaultWidth);
        maskBeamTaper = o.value("taper").toDouble(0.0);
    }
    return true;
}

QString ImageView::maskParamsJson() const
{
    QJsonObject o;
    if (maskTool == 1) {            // Radial
        o["cx"] = maskC.x(); o["cy"] = maskC.y();
        o["rx"] = maskRx;    o["ry"] = maskRy;
        o["angle"] = maskAngle;
    }
    else {                          // Linear, Beam
        o["x1"] = maskP1.x(); o["y1"] = maskP1.y();
        o["x2"] = maskP2.x(); o["y2"] = maskP2.y();
        if (maskIsBeam()) {
            o["width"] = maskBeamWidth;
            o["taper"] = maskBeamTaper;
        }
    }
    return QString::fromUtf8(QJsonDocument(o).toJson(QJsonDocument::Compact));
}

void ImageView::setDevelopGeometry(const Geometry &g, QSize orientedSrcSize)
{
    /* Called on EVERY develop render tick, including each tick of a brush or slider drag,
       so an unchanged geometry must cost nothing: the invalidation below re-rasters the
       overlay buffers and the auto-mask guide. */
    if (orientedSrcSize == developGeomSrc && sameFrameGeometry(g, developGeom)
        && g.cropAspect == developGeom.cropAspect) return;

    developGeom = g;
    developGeomSrc = orientedSrcSize;
    developGeomFwd = QTransform();
    developGeomOut = QSizeF();
    if (!g.isIdentity() && !orientedSrcSize.isEmpty())
        developGeomFwd = CropTransform::geometryTransform(orientedSrcSize.width(),
                                                          orientedSrcSize.height(),
                                                          g, &developGeomOut);
    /* The overlays' buffers are rasterized in mask space and sized from its aspect, so a
       geometry change invalidates them. */
    maskBrushW = maskBrushH = 0;
    maskRangePreview = QImage();
    maskGuide.reset();
    if (maskEditMode) viewport()->update();
}

QSizeF ImageView::maskNormFrameSize() const
{
    if (!developGeomSrc.isEmpty()) return QSizeF(developGeomSrc);
    const QRectF br = pmItem ? pmItem->boundingRect() : QRectF();
    return br.size();
}

QTransform ImageView::maskNormToItem() const
{
    /* mask-normalized -> geometry-input px -> geometry-output px -> displayed px.
       pmItem's boundingRect IS the geometry output (at whatever resolution is
       displayed), so the last step is the ratio between the two. */
    const QRectF br = pmItem ? pmItem->boundingRect() : QRectF();
    QTransform t;
    if (br.width() <= 0 || br.height() <= 0) return t;
    if (developGeom.isIdentity() || developGeomSrc.isEmpty() || developGeomOut.isEmpty()) {
        t.scale(br.width(), br.height());
        return t;
    }
    QTransform pre;
    pre.scale(developGeomSrc.width(), developGeomSrc.height());
    QTransform post;
    post.scale(br.width() / developGeomOut.width(), br.height() / developGeomOut.height());
    return pre * developGeomFwd * post;
}

QTransform ImageView::maskItemToNorm() const
{
    bool ok = false;
    const QTransform inv = maskNormToItem().inverted(&ok);
    return ok ? inv : QTransform();
}

double ImageView::maskNormLongEdgeItemPx() const
{
    /* A radius stored as a fraction of the mask frame's long edge, measured on screen.
       Taken from the transform's own scale so a crop (which magnifies the displayed
       image relative to the mask frame) enlarges the cursor to match the render. */
    const QSizeF f = maskNormFrameSize();
    if (f.isEmpty()) return 0.0;
    const QTransform t = maskNormToItem();
    const QPointF o = t.map(QPointF(0.0, 0.0));
    const double sx = QLineF(o, t.map(QPointF(1.0, 0.0))).length();   // frame w, item px
    const double sy = QLineF(o, t.map(QPointF(0.0, 1.0))).length();   // frame h, item px
    /* The brush is a circle in mask-frame pixels, so magnify the frame's long edge by the
       average of the two axes' displayed-px-per-frame-px. */
    const double mag = (sx / f.width() + sy / f.height()) / 2.0;
    return std::max(f.width(), f.height()) * mag;
}

void ImageView::maskDrawSpaceImage(QPainter *painter, const QImage &img,
                                   const QRectF &roi) const
{
    /* `roi`: the part of mask space the image covers (the whole of it by default; the
       Object Mask's buffers cover only a box around the trace). */
    if (img.isNull() || img.width() <= 0 || img.height() <= 0 || !pmItem) return;
    const QTransform toNorm(roi.width() / img.width(), 0, 0,    // buffer px -> mask norm
                            roi.height() / img.height(), roi.x(), roi.y());
    painter->save();
    painter->setRenderHint(QPainter::SmoothPixmapTransform, true);
    QPainterPath clip;
    clip.addPolygon(pmItem->mapToScene(pmItem->boundingRect()));
    painter->setClipPath(clip);
    painter->setWorldTransform(toNorm * maskNormToItem() * pmItem->sceneTransform(), true);
    painter->drawImage(0, 0, img);
    painter->restore();
}

QPointF ImageView::maskNormToViewport(QPointF n) const
{
    return mapFromScene(pmItem->mapToScene(maskNormToItem().map(n)));
}

QPointF ImageView::maskViewportToNorm(QPoint vp) const
{
    const QRectF br = pmItem->boundingRect();
    if (br.width() <= 0 || br.height() <= 0) return QPointF();
    return maskItemToNorm().map(pmItem->mapFromScene(mapToScene(vp)));
}

QPointF ImageView::photoNormToView(QPointF n) const
{
    return viewportTransform().map(pmItem->mapToScene(maskNormToItem().map(n)));
}

QPointF ImageView::viewToPhotoNorm(QPointF vp) const
{
    const QRectF br = pmItem->boundingRect();
    if (br.width() <= 0 || br.height() <= 0) return QPointF();
    const QPointF scene = viewportTransform().inverted().map(vp);
    return maskItemToNorm().map(pmItem->mapFromScene(scene));
}

QPointF ImageView::viewCenterNorm() const
{
    /* The middle of what is VISIBLE: zoomed out, a view larger than the photo would
       otherwise put it off the edge when the photo is panned aside. */
    const QRectF br = pmItem->boundingRect();
    if (br.width() <= 0 || br.height() <= 0) return QPointF(0.5, 0.5);
    const QRectF seen = pmItem->mapRectFromScene(
        mapToScene(viewport()->rect()).boundingRect()).intersected(br);
    const QPointF at = seen.isEmpty() ? br.center() : seen.center();
    const QPointF n = maskItemToNorm().map(at);
    return QPointF(qBound(0.0, n.x(), 1.0), qBound(0.0, n.y(), 1.0));
}

void ImageView::setLayerTool(int mode, const PixelContent &content, const QSizeF &frame)
{
    if (G::isLogger) G::log("ImageView::setLayerTool", QString::number(mode));
    layerFrame = frame;
    if (mode == LayerTool::Off || frame.isEmpty()) {
        /* It may have put itself down already (Return, Esc): the cursor is still its. */
        if (layerCanvas->isActive()) layerCanvas->end();
        setCursor(isScrollable ? Qt::OpenHandCursor : Qt::ArrowCursor);
    }
    else {
        layerCanvas->begin(mode, content);
        setCursor(layerCanvas->cursor());
    }
    viewport()->update();
}

void ImageView::setLayerContent(const PixelContent &content)
{
    if (layerCanvas->isActive()) layerCanvas->setContent(content);
}

void ImageView::setLayerItems(const PixelContent &content, const QVector<int> &selected,
                              const QVector<LayerItems::Layer> &others, const QSizeF &frame)
{
    layerFrame = frame;
    const bool was = itemCanvas->isOver();
    itemCanvas->setContent(content, selected, others);
    if (!was) return;
    if (itemCanvas->isOver()) setCursor(itemCanvas->cursor());      // selected, or not now
    else resetToolCursor();                                 // deleted, or another layer
}

bool ImageView::grabItem(QMouseEvent *event, bool justSelected)
{
    if (event->button() != Qt::LeftButton || spacePanOverride || !showsItems()) return false;
    itemCanvas->cancel();
    if (!itemCanvas->grab(event->position(), justSelected)) return false;
    /* Should the drag be taken from it (another photo), the release is no click either. */
    suppressClickZoom = true;
    setCursor(itemCanvas->cursor());
    event->accept();
    return true;
}

void ImageView::pressInText(QPointF at)
{
    /* A click has opened a text: the press goes on in it. Only if it is over it: beside
       it, it would start a new one. */
    const TextTool *text = layerCanvas->textTool();
    if (!text->isActive() || !text->isOver(at)) return;
    layerCanvas->press(at, Qt::NoModifier);
    setCursor(layerCanvas->cursor());
}

bool ImageView::openItem(QMouseEvent *event)
{
    /* With Cmd / Ctrl it is two clicks, which add it and take it out again. */
    if (event->button() != Qt::LeftButton || spacePanOverride || !showsItems() ||
        event->modifiers() & Qt::ControlModifier)
        return false;
    const QPointF at = event->position();
    if (!itemCanvas->open(at)) return false;
    suppressClickZoom = true;               // also when the tool could not be picked up
    pressInText(at);
    event->accept();
    return true;
}

void ImageView::panToShow(const QPolygonF &photoNorm)
{
    /* With the scrollbars, not centerOn: see wheelZoom. They stop at the photo's edge. */
    if (G::isLogger) G::log("ImageView::panToShow");
    if (!isScrollable || photoNorm.isEmpty()) return;
    QPolygonF at;
    for (const QPointF &p : photoNorm) at << photoNormToView(p);
    const QPoint by = ToolBox::scrollToShow(at.boundingRect(),
                                            QRectF(viewport()->rect())).toPoint();
    if (by.isNull()) return;
    horizontalScrollBar()->setValue(horizontalScrollBar()->value() + by.x());
    verticalScrollBar()->setValue(verticalScrollBar()->value() + by.y());
    /* What was under the pointer is somewhere else now. The next move finds what is. */
    if (itemCanvas->isOver()) {
        itemCanvas->leave();
        resetToolCursor();
    }
}

bool ImageView::showsItems() const
{
    return itemCanvas->isActive() && !developToolActive() && pmItem->isVisible()
           && G::operationMode == G::OperationMode::Develop;
}

QPointF ImageView::maskViewportToImage(QPoint vp) const
{
    return pmItem->mapFromScene(mapToScene(vp));     // image-pixel (pmItem) coords
}

void ImageView::maskRadialAxisHandles(const QRectF &br, QPointF h[4]) const
{
    /* Axis-end handles in displayed (pmItem) coords: centre +/- semi-axis along the
       rotated x and y axes (rx is a fraction of the mask frame's width, ry of its
       height). The ellipse is built in MASK-frame pixels -- where the render defines it,
       and where the rotation is meaningful -- then mapped onto the photo. */
    Q_UNUSED(br)
    const QSizeF fr = maskNormFrameSize();
    if (fr.isEmpty()) { for (int i = 0; i < 4; ++i) h[i] = QPointF(); return; }
    const double fw = fr.width(), fh = fr.height();
    const double a = maskAngle * 0.017453292519943295;
    const double ca = std::cos(a), sa = std::sin(a);
    const QPointF c(maskC.x()*fw, maskC.y()*fh);
    const double ax = maskRx * fw, ay = maskRy * fh;
    const QPointF ux(ca*ax,  sa*ax);     // rotated +x axis * rx
    const QPointF uy(-sa*ay, ca*ay);     // rotated +y axis * ry
    const QTransform toItem = maskNormToItem();
    auto place = [&](QPointF pFrame) {
        return toItem.map(QPointF(pFrame.x() / fw, pFrame.y() / fh));
    };
    h[0] = place(c + ux); h[1] = place(c - ux);      // +x, -x  (resize rx)
    h[2] = place(c + uy); h[3] = place(c - uy);      // +y, -y  (resize ry)
}

bool ImageView::maskRadialCoreContains(QPoint vp) const
{
    /* The CORE is the solid middle of the ellipse -- everything inside the dashed
       half-coverage ring drawn by drawRadialMask -- as opposed to the feathered falloff
       between that ring and the nominal boundary. Worked in MASK-frame px (where rx/ry
       and the angle are defined), so a crop / straighten doesn't skew the test. */
    if (maskTool != 1) return false;
    const QSizeF fr = maskNormFrameSize();
    if (fr.isEmpty()) return false;
    const double fw = fr.width(), fh = fr.height();
    const double ax = qMax(1.0, maskRx*fw), ay = qMax(1.0, maskRy*fh);
    const double k = (maskFeather > 0.0) ? MaskFalloff::shapeFor(maskFeather).h : 1.0;
    if (k <= 0.0) return false;
    const QPointF n = maskViewportToNorm(vp);
    const double dx = n.x()*fw - maskC.x()*fw, dy = n.y()*fh - maskC.y()*fh;
    const double a = maskAngle * 0.017453292519943295;
    const double ca = std::cos(a), sa = std::sin(a);
    const double lx =  dx*ca + dy*sa, ly = -dx*sa + dy*ca;   // un-rotated local px
    const double u = lx / (k*ax), v = ly / (k*ay);
    return (u*u + v*v) <= 1.0;
}

void ImageView::adjustRadialSize(double factor)
{
    /* Wheel / two-finger drag inside the core: the same PROPORTIONAL resize as a
       Shift + axis-handle drag (both semi-axes scaled by one factor, centre and angle
       fixed), so an on-screen circle stays a circle even when the frame is not square.
       Clamped in frame px at both ends: never smaller than the 2 px floor the drag path
       uses, never larger than four frame diagonals. */
    const QSizeF fr = maskNormFrameSize();
    if (fr.isEmpty() || factor <= 0.0) return;
    const double fw = fr.width(), fh = fr.height();
    const double diag = std::hypot(fw, fh);
    double ax = qMax(2.0, maskRx*fw) * factor;
    double ay = qMax(2.0, maskRy*fh) * factor;
    /* One clamp for the PAIR -- clamping them independently would change the aspect. */
    double lim = 1.0;
    if (ax < 2.0 || ay < 2.0)               lim = qMax(2.0/ax, 2.0/ay);
    else if (ax > 4*diag || ay > 4*diag)    lim = qMin(4*diag/ax, 4*diag/ay);
    ax *= lim; ay *= lim;
    const double rx = ax / fw, ry = ay / fh;
    if (rx == maskRx && ry == maskRy) return;
    maskRx = rx; maskRy = ry;
    viewport()->update();
    maskEmitLiveGeometry(LiveEmit::Wheel);
}

QPointF ImageView::maskRadialRotateHandleVp(const QRectF &br) const
{
    /* A constant on-screen stub beyond the +x axis handle (viewport coords) so it stays grabbable
       at any zoom and any ellipse size. */
    QPointF h[4];
    maskRadialAxisHandles(br, h);
    const QPointF cv = maskNormToViewport(maskC);
    const QPointF hx = mapFromScene(pmItem->mapToScene(h[0]));   // +x handle in viewport
    QPointF dir = hx - cv;
    const double len = std::hypot(dir.x(), dir.y());
    dir = (len > 1e-6) ? dir / len : QPointF(1, 0);
    return hx + dir * 24.0;              // 24 px beyond the +x handle
}

int ImageView::maskHitTest(QPoint vp) const
{
    if (!maskHandlesEditable()) return -1;
    if (pinsHidden && maskHasHandles()) return -1;    // H: hidden handles are not grabbable
    if (maskTool == 2 || maskIsObject()) return -1;   // Brush/Object paint, no drag handles
    if (maskIsSegmenter()) return -1;                 // clicks, no handles
    if (maskIsSelection()) return -1;                 // selectCanvas has its own
    if (maskIsLight()) return -1;                     // and lightCanvas
    const double rHandle = 11;          // px pick radius
    const QPointF p(vp);

    if (maskTool == 1) {                // Radial: 0 centre(move), 1..4 axis handles, 5 outline(rotate)
        const QRectF br = pmItem->boundingRect();
        const QPointF c = maskNormToViewport(maskC);
        if (QLineF(p, c).length() <= rHandle) return 0;
        if (QLineF(p, maskRadialRotateHandleVp(br)).length() <= rHandle) return 5;   // rotate stub
        QPointF h[4];
        maskRadialAxisHandles(br, h);
        for (int i = 0; i < 4; ++i)
            if (QLineF(p, mapFromScene(pmItem->mapToScene(h[i]))).length() <= rHandle) return 1 + i;
        return -1;
    }

    if (maskIsBeam()) {                 // 0/1 ends, 5/6 taper knobs, 3/4 width, 2 move
        QPointF h[7];
        maskBeamHandles(h);
        /* The taper knobs before the width handles they hang off (44 px apart, so the
           pick circles never overlap); the spine ends first as always. */
        for (int i : {0, 1, 5, 6, 3, 4, 2})
            if (QLineF(p, h[i]).length() <= rHandle) return i;
        const QPointF d = h[1] - h[0];
        const double len2 = d.x()*d.x() + d.y()*d.y();
        if (len2 > 1e-6) {
            const QPointF ph = p - h[0];
            const double t = qBound(0.0, (ph.x()*d.x() + ph.y()*d.y()) / len2, 1.0);
            if (QLineF(p, h[0] + t * d).length() <= rHandle) return 2;
        }
        return -1;
    }

    /* Linear: 0 the 0% end, 1 the 100% end, 2 move (centre line). */
    QPointF ramp[2], grab[2];
    maskLinearHandles(ramp, grab);
    const QPointF v1 = grab[0];
    const QPointF v2 = grab[1];
    if (QLineF(p, v1).length() <= rHandle) return 0;
    if (QLineF(p, v2).length() <= rHandle) return 1;
    const QPointF d = v2 - v1;
    const double len2 = d.x()*d.x() + d.y()*d.y();
    if (len2 > 1e-6) {
        double t = ((p.x()-v1.x())*d.x() + (p.y()-v1.y())*d.y()) / len2;
        t = qBound(0.0, t, 1.0);
        const QPointF proj = v1 + t * d;
        if (QLineF(p, proj).length() <= rHandle) return 2;
    }
    return -1;
}

void ImageView::drawForeground(QPainter *painter, const QRectF &rect)
{
    QGraphicsView::drawForeground(painter, rect);
    maskLegendActionRect = QRect();         // drawMaskLegend sets it when it draws one
    /* The annotation the pointer is on in the panel's Select menu: whatever tool is up, and
       over what it draws. */
    const auto pointed = qScopeGuard([this, painter] {
        if (!itemCanvas->isPointing() || !pmItem || !pmItem->isVisible()) return;
        painter->save();
        painter->resetTransform();
        itemCanvas->paintPointed(painter);
        painter->restore();
    });
    if (cropActive()) {
        const QRectF br = pmItem->boundingRect();
        if (br.width() > 0 && br.height() > 0) cropDrawOverlay(painter, br);
        /* Level tool: draw the line being dragged (viewport coords, over the crop overlay). */
        if (cropLevelMode && cropLevelDragging) {
            painter->save();
            painter->resetTransform();
            painter->setRenderHint(QPainter::Antialiasing, true);
            QPen halo(QColor(0, 0, 0, 160)); halo.setWidthF(3.0); halo.setCosmetic(true);
            painter->setPen(halo); painter->drawLine(cropLevelP1, cropLevelP2);
            QPen line(QColor(255, 235, 90, 240)); line.setWidthF(1.4); line.setCosmetic(true);
            painter->setPen(line); painter->drawLine(cropLevelP1, cropLevelP2);
            painter->restore();
        }
        return;
    }
    if (kaleidoActive()) { kaleidoDrawOverlay(painter); return; }
    /* Spot-removal mode owns the overlay (pins + live stroke + brush cursor); it is
       mutually exclusive with mask editing (arming it does not set maskEditMode). */
    if (spotEditMode && pmItem && pmItem->isVisible()) {
        const QRectF sbr = pmItem->boundingRect();
        if (sbr.width() > 0 && sbr.height() > 0) drawSpotOverlay(painter, sbr);
        return;
    }
    /* A pixel layer's outline and handles, or the eraser's ring, likewise. */
    if (layerCanvas->isActive() && pmItem && pmItem->isVisible()) {
        painter->save();
        painter->resetTransform();
        layerCanvas->paint(painter);
        painter->restore();
        return;
    }
    /* With no tool: a border round what is selected on the layer, and what the pointer is
       on. */
    if (showsItems()) {
        painter->save();
        painter->resetTransform();
        itemCanvas->paint(painter);
        painter->restore();
    }
    /* Sharpening MASK preview: the edge gate in grayscale, drawn OPAQUELY over the photo
       while Opt is held during a Masking drag (Lightroom's Alt-drag). Built by MW from the
       frame on screen, so it maps 1:1 onto the pixmap and is drawn directly rather than
       through maskDrawSpaceImage (which is for rasters built in the uncropped mask space).
       Drawn before the mask veil so a mask being edited still reads on top. */
    if (!sharpenMaskImage.isNull() && pmItem && pmItem->isVisible()) {
        const QRectF sbr2 = pmItem->boundingRect();
        if (sbr2.width() > 0 && sbr2.height() > 0) {
            painter->save();
            painter->setRenderHint(QPainter::SmoothPixmapTransform, true);
            painter->drawImage(pmItem->mapRectToScene(sbr2), sharpenMaskImage,
                               QRectF(sharpenMaskImage.rect()));
            painter->restore();
        }
    }
    /* The clipping and peaking paint, built from the frame on screen (so 1:1 with
       the pixmap, like the sharpen mask) and transparent where nothing clips. Nearest
       sampling: a clipped pixel must not smear into its neighbors at zoom. */
    if (!clipOverlayImage.isNull() && pmItem && pmItem->isVisible()
        && G::operationMode == G::OperationMode::Develop) {
        const QRectF sbr3 = pmItem->boundingRect();
        if (sbr3.width() > 0 && sbr3.height() > 0) {
            painter->save();
            painter->setRenderHint(QPainter::SmoothPixmapTransform, false);
            painter->drawImage(pmItem->mapRectToScene(sbr3), clipOverlayImage,
                               QRectF(clipOverlayImage.rect()));
            painter->restore();
        }
    }

    /* Whole-mask coverage: while any tool is expanded (maskEditMode), the composite of the
       Add/Subtract tools is shown as a red coverage tint (built by MW). It is NOT hover-gated -- the
       whole mask stays visible whenever a tool is expanded -- and is drawn UNDER the active tool's
       handles. When it is present the per-tool draw skips its own tint (it would double up) and draws
       only its handles/guides/cursor/swatches. */
    /* While an ADD stroke is swiped -- and on until MW's veil catches up with it -- the
       whole-mask composite (scopeMaskTint) lags the brush, so suppress it and let the
       per-brush preview (maskBrushPreview, updated on every move and rebuilt on release)
       show the coverage instead. It must NOT blink back to the pre-stroke veil at mouse-up:
       the user reads the mask he just painted while placing the next stroke.
       NOT for a SUBTRACT/INTERSECT stroke (maskLegendOp > 0): that preview paints the
       overlay color where the mask is being REMOVED, which reads as adding, so the real
       veil -- rebuilt live by MW for exactly this case -- stays on and shows the outcome
       instead. maskLegendOp is -1 when nothing is pending: suppress, as for Add. */
    const bool brushStroking = maskBrushOwnsTint();
    const bool showTint = maskTintShown();     // "M"/"O" toggles; a row hover peeks
    /* The tint is drawn whenever MW has pushed one (its presence == "overlay wanted"), so
       it survives past maskEditMode -- e.g. the combined result stays visible after a
       commit. Edit handles/cursor below stay gated on maskEditMode. */
    const bool haveComposite = !scopeMaskTint.isNull() && pmItem && pmItem->isVisible()
                               && !brushStroking && showTint;
    if (haveComposite) {
        const QRectF cbr = pmItem->boundingRect();
        /* MW builds the veil in MASK space (the uncropped oriented frame), so it goes
           through the geometry map like every other mask raster. */
        if (cbr.width() > 0 && cbr.height() > 0) {
            maskDrawSpaceImage(painter, scopeMaskTint);
            /* The focus submask's outline, while its flash is running. */
            if (!scopeMaskOutline.isNull() && scopeMaskOutlineOpacity > 0.0) {
                painter->save();
                painter->setOpacity(scopeMaskOutlineOpacity);
                maskDrawSpaceImage(painter, scopeMaskOutline);
                painter->restore();
            }
        }
    }
    /* Op-indicator chip: names the submask + the op the veil is previewing. Shown while a
       submask is being defined and the overlay is not toggled off ("O"). */
    if (maskEditMode && showTint) drawMaskLegend(painter);
    drawRefineAnts(painter);

    const bool content = maskIsContent();
    /* The Segmenter's selection is shown whether or not the pointer is over the view
       (it is the submask's contents, like a content tint); only its hover needs it. */
    /* Object strokes waiting for Build Mask show off the image too: the user is on the
       panel's Build Mask button, deciding on exactly this trace. */
    const bool objPending = objectBuildPending();
    /* So is a Lasso outline that is not closed yet. */
    const bool show = (content || maskIsSegmenter() || objPending
                       || selectCanvas->isDrawing())
                      ? (maskEditMode && pmItem && pmItem->isVisible())
                      : maskHandlesEditable();
    if (!show) return;
    const QRectF br = pmItem->boundingRect();
    if (br.width() <= 0 || br.height() <= 0) return;
    const bool tint = showTint && !haveComposite;   // "M" off, or composite already painted -> handles only
    if      (maskTool == 1) drawRadialMask(painter, br, tint);
    else if (maskIsBeam())  drawBeamMask(painter, br, tint);
    else if (maskTool == 2) drawBrushMask(painter, br, tint);
    else if (maskIsObject()) drawObjectMask(painter, br, tint || (objPending && showTint));
    else if (maskIsSegmenter()) { drawSegmenter(painter, tint); drawSegmenterChip(painter); }
    else if (content) {
        drawRangeMask(painter, br, tint);
        /* The sun only with the pointer over the photo, as every handle, or for a moment
           when a slider moves it: the face it lights has to be seen without it. */
        if (maskIsLight() && (maskHandlesEditable() || lightCanvas->isShowing())) {
            painter->save();
            painter->resetTransform();
            lightCanvas->paint(painter);
            painter->restore();
        }
    }
    else if (maskIsSelection()) {               // its coverage is MW's veil
        painter->save();
        painter->resetTransform();
        selectCanvas->paint(painter);
        painter->restore();
    }
    else                    drawLinearMask(painter, br, tint);
}

void ImageView::drawObjectMask(QPainter *painter, const QRectF &br, bool drawTint)
{
/*
    Perimeter-paint overlay. maskBrushPreview (built by objRebuildPreview) tints the boundary
    wall and, once the loop closes, the enclosed fill -- AMBER while the perimeter is still
    open, GREEN once ObjectMask::fillEnclosed reports a closed region. Drawn in scene coords so
    it tracks the image. Skipped when the whole-mask composite tint is already shown
    (drawTint=false, the SAM cutout has landed): only the size cursor remains. Like the brush.
*/
    objEnsureBuffers();             // heal if the pixmap size changed since beginMaskEdit
    if (drawTint && !maskBrushPreview.isNull())
        maskDrawSpaceImage(painter, maskBrushPreview, maskObjRoi);
    /* Brush-size cursor circle (viewport coords, scales with zoom, constant pen width).
       Red while erasing (Alt held during a stroke); white otherwise. */
    if (maskBrushCursorOn) {
        const double imgLong = maskNormLongEdgeItemPx();
        const double rImg = (qBound(0.0, maskBrushSize, 100.0) / 200.0) * imgLong;
        const QPointF cImg = pmItem->mapFromScene(mapToScene(maskBrushCursorVp));
        const QPointF cVp(maskBrushCursorVp);
        const double rVp =
            QLineF(cVp, mapFromScene(pmItem->mapToScene(cImg + QPointF(rImg, 0)))).length();
        painter->save();
        painter->resetTransform();
        painter->setRenderHint(QPainter::Antialiasing, true);
        painter->setBrush(Qt::NoBrush);
        const QColor cur = maskBrushErase ? QColor(255, 170, 170, 235)
                                          : QColor(255, 255, 255, 235);
        QPen halo(QColor(0, 0, 0, 160)); halo.setWidthF(3.0); halo.setCosmetic(true);
        painter->setPen(halo); painter->drawEllipse(cVp, rVp, rVp);
        QPen ring(cur); ring.setWidthF(1.4); ring.setCosmetic(true);
        painter->setPen(ring); painter->drawEllipse(cVp, rVp, rVp);
        painter->restore();
    }
}

/* ------- Segmenter -------
   MW finds the objects (Utilities/segmenter.h) and pushes them here; the canvas shows
   the one under the pointer and a click adds it to the submask or takes a selected one
   back out. The submask's paramsJson is the selected outlines, emitted on every click
   like any other shape edit (maskGeometryChanged). */

void ImageView::setSegmentation(std::shared_ptr<const Segmenter::Segmentation> s)
{
    if (segData == s) return;
    segData = std::move(s);
    segHover = -1;
    /* The pointer may already be resting on an object: show it without waiting for a
       move. */
    if (maskEditMode && maskIsSegmenter() && underMouse())
        segUpdateHover(viewport()->mapFromGlobal(QCursor::pos()));
    if (maskEditMode) viewport()->update();
}

void ImageView::setSegmenterProgress(int pct)
{
    if (segProgress == pct) return;
    segProgress = pct;
    if (maskEditMode && maskIsSegmenter()) viewport()->update();
}

void ImageView::setSegmenterMessage(const QString &msg)
{
    if (segMessage == msg) return;
    segMessage = msg;
    if (maskEditMode && maskIsSegmenter()) viewport()->update();
}

void ImageView::setSegmenterDetail(int level)
{
    level = std::clamp(level, 0, Segmenter::kLevels - 1);
    if (level == segLevel) return;
    segLevel = level;
    if (maskEditMode && maskIsSegmenter() && underMouse())
        segUpdateHover(viewport()->mapFromGlobal(QCursor::pos()));
}

void ImageView::segClear()
{
    segSelJson = QJsonArray();
    segSelPaths.clear();
    segHover = segHoverSel = -1;
    segPressed = false;
}

void ImageView::segUpdateHover(QPoint vp)
{
    int hs = -1, h = -1;
    if (pmItem && pmItem->isVisible()) {
        const QPointF n = maskViewportToNorm(vp);
        if (n.x() >= 0.0 && n.y() >= 0.0 && n.x() < 1.0 && n.y() < 1.0) {
            /* A SELECTED outline first, and the smallest one holding the pointer: a
               selection made at another Detail level must always be reachable, or a
               part chosen under Parts could not be taken back from Objects. */
            double best = 0.0;
            for (int i = 0; i < segSelPaths.size(); ++i) {
                if (!segSelPaths.at(i).contains(n)) continue;
                const QRectF b = segSelPaths.at(i).boundingRect();
                const double a = b.width() * b.height();
                if (hs < 0 || a < best) { hs = i; best = a; }
            }
            if (hs < 0 && segData) h = segData->at(n, segLevel);
        }
    }
    if (hs != segHoverSel || h != segHover) {
        segHoverSel = hs;
        segHover = h;
        viewport()->update();
    }
    /* Re-asserted on every move -- the base view resets the cursor over the canvas. */
    if (segHoverSel >= 0 || segHover >= 0) setCursor(Qt::PointingHandCursor);
    else setCursor(segProgress >= 0 ? Qt::BusyCursor : Qt::ArrowCursor);
}

void ImageView::segToggleAt(QPoint vp)
{
    segUpdateHover(vp);
    if (segHoverSel >= 0) {
        segSelJson.removeAt(segHoverSel);
        segSelPaths.removeAt(segHoverSel);
    }
    else if (segHover >= 0 && segData && segHover < segData->segs.size()) {
        const QJsonObject o = Segmenter::segmentJson(segData->segs.at(segHover));
        segSelJson.append(o);
        /* From the JSON, not the segment's own path: the overlay must show exactly the
           (rounded) outline the render will rasterize. */
        segSelPaths.append(Segmenter::pathFromJson(o));
    }
    else return;
    /* A click shapes the submask like a stroke or a handle drag does, so the combine op
       held right now latches the same way. */
    emit maskOpActionStarted();
    emit maskGeometryChanged(Segmenter::paramsWith(segSelJson));
    segHover = segHoverSel = -1;
    segUpdateHover(vp);           // the pointer is now over what the click changed
    viewport()->update();
}

void ImageView::drawSegmenter(QPainter *painter, bool drawTint)
{
/*
    The submask's selected objects and the one under the pointer, drawn as vector
    outlines in mask space and taken through the geometry map (maskNormToItem), clipped
    to the photo like every mask raster. Pens are cosmetic, so line widths hold at any
    zoom.

      selected   overlay-color outline; filled too unless the whole-mask veil is
                 already painted (drawTint false), which would double the tint
      hover      white outline on a dark halo and a light wash: a click ADDS it
      hover over a selected one: dashed outline on a dark wash: a click REMOVES it
*/
    if (!pmItem) return;
    painter->save();
    QPainterPath clip;
    clip.addPolygon(pmItem->mapToScene(pmItem->boundingRect()));
    painter->setClipPath(clip);
    painter->setWorldTransform(maskNormToItem() * pmItem->sceneTransform(), true);
    painter->setRenderHint(QPainter::Antialiasing, true);

    const QColor oc = G::maskOverlayColor;
    QPen selPen(oc.lighter(130));
    selPen.setCosmetic(true);
    selPen.setWidthF(1.5);
    for (int i = 0; i < segSelPaths.size(); ++i) {
        if (i == segHoverSel) continue;              // drawn below, as "click removes"
        if (drawTint) painter->fillPath(segSelPaths.at(i),
                                        QColor(oc.red(), oc.green(), oc.blue(), 110));
        painter->strokePath(segSelPaths.at(i), selPen);
    }

    QPen halo(QColor(0, 0, 0, 170));
    halo.setCosmetic(true);
    halo.setWidthF(3.5);
    if (segHoverSel >= 0 && segHoverSel < segSelPaths.size()) {
        const QPainterPath &p = segSelPaths.at(segHoverSel);
        painter->fillPath(p, QColor(0, 0, 0, 90));
        painter->strokePath(p, halo);
        QPen dash(QColor(255, 255, 255, 235));
        dash.setCosmetic(true);
        dash.setWidthF(1.6);
        dash.setStyle(Qt::DashLine);
        painter->strokePath(p, dash);
    }
    else if (segHover >= 0 && segData && segHover < segData->segs.size()) {
        const QPainterPath &p = segData->segs.at(segHover).path;
        painter->fillPath(p, QColor(255, 255, 255, 70));
        painter->strokePath(p, halo);
        QPen line(QColor(255, 255, 255, 240));
        line.setCosmetic(true);
        line.setWidthF(1.6);
        painter->strokePath(p, line);
    }
    painter->restore();
}

void ImageView::drawSegmenterChip(QPainter *painter)
{
/*
    "Finding objects... 45%" with a bar while MW's search runs, or a one-line reason when
    it cannot (model not downloaded, failed). Bottom centre of the view: the mask legend
    owns the top-left and the rendering hint the top-right. The search takes a few
    seconds, and the photo is where the user is looking while it does.
*/
    const bool running = segProgress >= 0;
    if (!running && segMessage.isEmpty()) return;
    const QString text = running
        ? tr("Finding objects... %1%").arg(segProgress)
        : segMessage;

    painter->save();
    painter->resetTransform();
    painter->setRenderHint(QPainter::Antialiasing, true);
    QFont f = painter->font();
    f.setPointSizeF(f.pointSizeF() > 0 ? f.pointSizeF() : 10.0);
    painter->setFont(f);
    const QFontMetrics fm(f);
    const int pad = 8, barH = running ? 4 : 0, gap = running ? 5 : 0;
    const int w = qMin(viewport()->width() - 24,
                       qMax(fm.horizontalAdvance(text), running ? 180 : 0) + 2 * pad);
    const int h = fm.height() + gap + barH + 2 * pad - 2;
    const QRect panel((viewport()->width() - w) / 2, viewport()->height() - h - 16, w, h);

    painter->setPen(Qt::NoPen);
    painter->setBrush(QColor(0, 0, 0, 160));
    painter->drawRoundedRect(panel, 5, 5);
    painter->setPen(QColor(235, 235, 235));
    painter->drawText(QRect(panel.left() + pad, panel.top() + pad - 1, w - 2 * pad, fm.height()),
                      Qt::AlignCenter, fm.elidedText(text, Qt::ElideRight, w - 2 * pad));
    if (running) {
        const QRect bar(panel.left() + pad, panel.bottom() - pad - barH + 1, w - 2 * pad, barH);
        painter->setPen(Qt::NoPen);
        painter->setBrush(QColor(255, 255, 255, 50));
        painter->drawRoundedRect(bar, 2, 2);
        QRect done = bar;
        done.setWidth(bar.width() * qBound(0, segProgress, 100) / 100);
        painter->setBrush(QColor(235, 190, 90));
        painter->drawRoundedRect(done, 2, 2);
    }
    painter->restore();
}

void ImageView::drawLinearMask(QPainter *painter, const QRectF &br, bool drawTint)
{
    /* The endpoints are mask-normalized (the geometry stage's input), so they go through
       the geometry map to reach the displayed photo. A perspective warp bends the ramp's
       spacing, not the line: the endpoints land right, the gradient between them stays
       linear on screen. */
    const QTransform toItem = maskNormToItem();
    const QPointF s1 = pmItem->mapToScene(toItem.map(maskP1));
    const QPointF s2 = pmItem->mapToScene(toItem.map(maskP2));

    /* 1) Role tint ramp, in scene coords so it tracks the image. feather widens the
       transition around the centre: 0 = hard step at the midpoint, 100 = full linear ramp
       p1->p2. Skipped when the whole-mask composite tint is already shown
       (drawTint=false): only the handles are drawn. */
    if (drawTint) {
        const double sigma = MaskFalloff::gradientSigma(maskFeather);
        const QColor base = maskTintColor();        // the one overlay color
        QColor clear = base; clear.setAlpha(0);     // mask 0% -> no tint
        QColor full  = base; full.setAlpha(150);    // mask 100% -> tinted
        /* Invert swaps which end of the ramp is covered. */
        const QColor &cLo = maskInverted ? full  : clear;
        const QColor &cHi = maskInverted ? clear : full;
        const int aLo = cLo.alpha(), aHi = cHi.alpha();
        QLinearGradient grad(s1, s2);
        /* Sample the SAME profile the render uses (MaskFalloff::cdf, see evalMaskComp).
           QLinearGradient interpolates linearly between stops, so the curve has to be
           laid down AS stops. At feather 0 that collapses to a step at the midpoint. */
        if (sigma <= 0.0) {
            grad.setColorAt(0.0, cLo);
            grad.setColorAt(0.4999, cLo);
            grad.setColorAt(0.5, cHi);
            grad.setColorAt(1.0, cHi);
        }
        else {
            const int N = 24;
            for (int k = 0; k <= N; ++k) {
                const double s = double(k) / N;
                const double m = MaskFalloff::cdf((s - 0.5) / sigma);
                QColor c = base;
                c.setAlpha(int(aLo + (aHi - aLo) * m + 0.5));
                grad.setColorAt(s, c);
            }
        }
        painter->save();
        painter->setPen(Qt::NoPen);
        painter->setBrush(grad);
        painter->drawPolygon(pmItem->mapToScene(br));   // fills only the image area
        painter->restore();
    }

    if (pinsHidden) return;             // H: tint only, no guides or handles

    /* 2) Centre line, perpendicular end guide ticks, and handles -- drawn in viewport
       coords (identity transform) so they stay a constant on-screen size at any zoom.
       They mark the RAMP, not p1/p2: the ramp runs over the middle feather% of p1->p2,
       so the ticks and end handles spread apart as Feather rises and meet at the centre
       for a hard step (maskLinearHandles). With the Gaussian ramp they are the ~2% and
       ~98% coverage lines (the tails run a little past them). */
    painter->save();
    painter->resetTransform();
    QPointF ramp[2], grab[2];
    maskLinearHandles(ramp, grab);
    const QPointF vc = maskNormToViewport((maskP1 + maskP2) / 2.0);
    QPointF dir = mapFromScene(s2) - mapFromScene(s1);
    const double dlen = QLineF(QPointF(0, 0), dir).length();
    QPointF perp(0, 0);
    if (dlen > 1e-6) { dir /= dlen; perp = QPointF(-dir.y(), dir.x()); }
    const double guide = 46;        // half-length of the perpendicular guide ticks (px)

    QPen guidePen(QColor(255,255,255,210)); guidePen.setWidthF(1.4);
    painter->setPen(guidePen);
    painter->setBrush(Qt::NoBrush);
    painter->drawLine(grab[0], grab[1]);                                 // centre line
    painter->drawLine(ramp[0] - perp*guide, ramp[0] + perp*guide);       // 0% end
    painter->drawLine(ramp[1] - perp*guide, ramp[1] + perp*guide);       // 100% end

    auto handle = [&](const QPointF &c, double r, const QColor &fill) {
        painter->setPen(QPen(QColor(0,0,0,180), 1.2));
        painter->setBrush(fill);
        painter->drawEllipse(c, r, r);
    };
    handle(vc, 4.5, QColor(255,255,255,235));                   // centre (move)
    handle(grab[0], 5.5, QColor(120,200,255,235));              // 0% end
    handle(grab[1], 5.5, QColor(120,200,255,235));              // 100% end
    painter->restore();
}

void ImageView::maskLinearHandles(QPointF ramp[2], QPointF grab[2]) const
{
    const double f = qBound(0.0, maskFeather, 100.0) / 100.0;
    const QPointF c = (maskP1 + maskP2) / 2.0;
    const QPointF vc = maskNormToViewport(c);
    ramp[0] = maskNormToViewport(c + f * (maskP1 - c));
    ramp[1] = maskNormToViewport(c + f * (maskP2 - c));
    QPointF dir = maskNormToViewport(maskP2) - maskNormToViewport(maskP1);
    const double dlen = QLineF(QPointF(0, 0), dir).length();
    const double minPx = 14;        // > the 11 px pick radius, so the centre stays grabbable
    for (int i = 0; i < 2; ++i) {
        grab[i] = ramp[i];
        if (dlen > 1e-6 && QLineF(vc, ramp[i]).length() < minPx)
            grab[i] = vc + (i ? 1.0 : -1.0) * dir / dlen * minPx;
    }
}

void ImageView::maskLinearDragEnd(int handle, QPointF n)
{
/*
    The end handles ARE the ramp's extent, so dragging one sets Feather (and the
    direction), synced to the dock slider. Feather 100 = the ramp spans the whole frame
    along its direction, measured in the render's own normalized metric (where t lives,
    see MW's evalMaskComp): the frame's corners spread |ux| + |uy| along unit u (1 when
    axis-aligned, sqrt 2 on the diagonal). p1->p2 is then sized so feather% of it ends
    exactly under the cursor; past 100 the span itself grows. The render is unchanged:
    it still reads p1, p2 and feather.
*/
    const QPointF c = (maskP1 + maskP2) / 2.0;      // centre stays fixed
    QPointF h = n - c;                              // centre -> grabbed handle
    if (handle == 0) h = -h;                        // as centre -> 100% end
    const double hl = std::hypot(h.x(), h.y());
    QPointF u;
    if (hl > 1e-9) u = h / hl;
    else {
        const QPointF d = maskP2 - maskP1;
        const double dl = std::hypot(d.x(), d.y());
        if (dl <= 1e-9) return;
        u = d / dl;
    }
    const double full = std::abs(u.x()) + std::abs(u.y());
    const double w = 2.0 * hl;                      // ramp width, centre-symmetric
    const int f = qBound(0, int(100.0 * w / full + 0.5), 100);
    const double span = (f > 0) ? w * 100.0 / f : full;   // f 0 = hard step: span is moot
    maskP1 = c - u * (span / 2.0);
    maskP2 = c + u * (span / 2.0);
    if (double(f) != maskFeather) {
        maskFeather = f;
        emit maskFeatherDragged(maskFeather);
    }
    emit maskAngleReported(maskLinearAngle());
}

void ImageView::setMaskBeamShape(const QString &paramsJson)
{
    if (!maskEditMode || !maskIsBeam()) return;
    const QJsonObject o = QJsonDocument::fromJson(paramsJson.toUtf8()).object();
    maskBeamWidth = o.value("width").toDouble(maskBeamWidth);
    maskBeamTaper = o.value("taper").toDouble(maskBeamTaper);
    viewport()->update();           // the tint key changed: drawBeamMask rebuilds it
}

void ImageView::maskBeamHandles(QPointF h[7]) const
{
    const QSizeF fr = maskNormFrameSize();
    const double fw = fr.width() > 0 ? fr.width() : 1.0;
    const double fh = fr.height() > 0 ? fr.height() : 1.0;
    const QPointF c = (maskP1 + maskP2) / 2.0;
    h[0] = maskNormToViewport(maskP1);
    h[1] = maskNormToViewport(maskP2);
    h[2] = maskNormToViewport(c);
    /* Width handles: either side of the centre, where the taper does not reach, so
       they always sit on the drawn edges. Frame px, then back to normalized. */
    const double dx = (maskP2.x() - maskP1.x()) * fw, dy = (maskP2.y() - maskP1.y()) * fh;
    const double len = std::hypot(dx, dy);
    const double hw = maskBeamWidth * std::min(fw, fh);
    const QPointF nrm = (len > 1e-9) ? QPointF(-dy / len, dx / len) : QPointF(1, 0);
    const QPointF off(nrm.x() * hw / fw, nrm.y() * hw / fh);
    h[3] = maskNormToViewport(c + off);
    h[4] = maskNormToViewport(c - off);

    /* Taper knobs: a stem from each width handle pointing OUTWARD, square to its edge,
       ending in a knob -- the Radial's rotate stub. At Taper 0 it continues the line from
       the spine through the width handle; turning the knob tilts the edge about the
       width handle and the stem stays square to it, so the stem's lean IS the taper.
       (Not along the edge: a stem there lies on top of the edge line and cannot be seen.)
       The width is linear along the spine (Develop/beammask.h): w(s) = hw + slope s,
       slope = -k hw / (len/2), k = taper / 100. The edge's direction comes from that
       linear formula unclamped, so the stem is defined even past the apex. A fixed,
       generous on-screen length keeps the knob clear of the width handle and gives the
       turn some leverage at any zoom. */
    const double kStem = 44.0;
    const double halfLen = len / 2.0;
    const double slope = (halfLen > 1e-9)
        ? -qBound(-100.0, maskBeamTaper, 100.0) / 100.0 * hw / halfLen : 0.0;
    const QPointF u = (len > 1e-9) ? QPointF(dx / len, dy / len) : QPointF(0, 1);
    const double step = std::max(1.0, halfLen * 0.5);
    for (int side : {1, -1}) {
        const QPointF wh = h[side > 0 ? 3 : 4];
        const double off = side * (hw + slope * step);
        const QPointF q = c + QPointF((u.x() * step + nrm.x() * off) / fw,
                                      (u.y() * step + nrm.y() * off) / fh);
        QPointF dir = maskNormToViewport(q) - wh;             // along the edge, on screen
        const double dl = std::hypot(dir.x(), dir.y());
        dir = (dl > 1e-6) ? dir / dl : QPointF(1, 0);
        /* Square to the edge, on the side AWAY from the spine (the centre handle). */
        QPointF out(-dir.y(), dir.x());
        const QPointF away = wh - h[2];
        if (out.x() * away.x() + out.y() * away.y() < 0.0) out = -out;
        h[side > 0 ? 5 : 6] = wh + out * kStem;
    }
}

bool ImageView::maskBeamSpineCoords(QPointF n, double &s, double &d, double &hw,
                                    double &halfLen) const
{
    const QSizeF fr = maskNormFrameSize();
    if (fr.isEmpty()) return false;
    const double fw = fr.width(), fh = fr.height();
    const QPointF c = (maskP1 + maskP2) / 2.0;
    const double dx = (maskP2.x() - maskP1.x()) * fw, dy = (maskP2.y() - maskP1.y()) * fh;
    const double len = std::hypot(dx, dy);
    if (len <= 1e-9) return false;
    const double px = (n.x() - c.x()) * fw, py = (n.y() - c.y()) * fh;
    s  = ( px * dx + py * dy) / len;            // along u   = (dx, dy) / len
    d  = (-px * dy + py * dx) / len;            // along nrm = (-dy, dx) / len
    hw = maskBeamWidth * std::min(fw, fh);
    halfLen = len / 2.0;
    return true;
}

void ImageView::maskBeamDragTaper(int handle, QPointF n)
{
/*
    A taper knob turns ITS edge about its width handle, which stays put -- so the centre
    width (Width) is untouched and only the edge's slope, i.e. the taper, changes; the
    other edge mirrors it. In spine coordinates the + edge runs at angle atan(slope) and
    the - edge at atan(-slope), so a side's edge angle a gives slope = side * tan(a).

    RELATIVE: the edge turns by however far the cursor has turned about the width handle
    since the press (maskTaperGrabAngle / maskTaperEdgeAngle), so an off-centre grab
    does not jump. The slope is limited to what Taper +-100 allows: the edges meeting
    exactly at a spine end.
*/
    double s = 0, d = 0, hw = 0, halfLen = 0;
    if (!maskBeamSpineCoords(n, s, d, hw, halfLen) || halfLen <= 1e-9 || hw <= 1e-9) return;
    const double side = (handle == 5) ? 1.0 : -1.0;
    const double grab = std::atan2(d - side * hw, s);
    const double turn = std::remainder(grab - maskTaperGrabAngle, 6.283185307179586);
    const double a = qBound(-1.5, maskTaperEdgeAngle + turn, 1.5);   // under 90 deg
    const double maxSlope = hw / halfLen;
    const double slope = qBound(-maxSlope, side * std::tan(a), maxSlope);
    maskBeamTaper = qBound(-100.0, -slope * halfLen / hw * 100.0, 100.0);
}

void ImageView::maskBeamDragEnd(int handle, QPointF n)
{
/*
    An end handle turns the spine about its fixed centre and sets its length; the other
    end mirrors it. The length matters only to the taper (it narrows to a point at a
    handle at Taper 100), so a short spine is a steep taper. Kept at least a few screen
    pixels long so the two ends stay separately grabbable.
*/
    const QPointF c = (maskP1 + maskP2) / 2.0;
    if (QLineF(maskNormToViewport(c), maskNormToViewport(n)).length() < 16.0) return;
    if (handle == 0) { maskP1 = n; maskP2 = 2.0 * c - n; }
    else             { maskP2 = n; maskP1 = 2.0 * c - n; }
    emit maskAngleReported(maskLinearAngle());
}

void ImageView::maskBeamDragWidth(QPointF n)
{
    /* The half-width is n's distance from the spine line, in frame px, as a fraction of
       the frame's short side (Develop/beammask.h). */
    const QSizeF fr = maskNormFrameSize();
    if (fr.isEmpty()) return;
    const double fw = fr.width(), fh = fr.height();
    const QPointF c = (maskP1 + maskP2) / 2.0;
    const double dx = (maskP2.x() - maskP1.x()) * fw, dy = (maskP2.y() - maskP1.y()) * fh;
    const double len = std::hypot(dx, dy);
    if (len <= 1e-9) return;
    const double px = (n.x() - c.x()) * fw, py = (n.y() - c.y()) * fh;
    const double d = std::abs(-px * dy + py * dx) / len;
    maskBeamWidth = qMax(1.0, d) / std::min(fw, fh);
}

void ImageView::beamEnsureTint()
{
    /* Coverage in mask space at <= 640 px on the long edge, from the SAME BeamMask math
       and MaskFalloff profile the render uses, drawn by maskDrawSpaceImage. The shape is
       resolution-independent (width is a short-side fraction), so it is built directly
       at the buffer's size. */
    const QSizeF fr = maskNormFrameSize();
    if (fr.isEmpty()) { maskBeamTint = QImage(); maskBeamTintKey.clear(); return; }
    const double sc = std::min(1.0, 640.0 / std::max(fr.width(), fr.height()));
    const int w = std::max(1, int(fr.width() * sc + 0.5));
    const int h = std::max(1, int(fr.height() * sc + 0.5));
    const QColor base = maskTintColor();
    const QString key = QString::asprintf("%.6f %.6f %.6f %.6f %.6f %.3f %.2f %d %d %d %u",
        maskP1.x(), maskP1.y(), maskP2.x(), maskP2.y(), maskBeamWidth, maskBeamTaper,
        maskFeather, int(maskInverted), w, h, base.rgb());
    if (key == maskBeamTintKey && !maskBeamTint.isNull()) return;
    maskBeamTintKey = key;

    const BeamMask::Shape b =
        BeamMask::make(maskP1, maskP2, maskBeamWidth, maskBeamTaper, w, h);
    const bool hard = maskFeather <= 0.0;
    MaskFalloff::Lut lut;
    if (!hard) lut.build(maskFeather);
    maskBeamTint = QImage(w, h, QImage::Format_ARGB32_Premultiplied);
    for (int y = 0; y < h; ++y) {
        QRgb *row = reinterpret_cast<QRgb *>(maskBeamTint.scanLine(y));
        for (int x = 0; x < w; ++x) {
            double v = 0.0;
            if (b.valid) {
                const double t = b.t(x + 0.5, y + 0.5);
                v = hard ? (t <= 1.0 ? 1.0 : 0.0) : lut.at(t);
            }
            if (maskInverted) v = 1.0 - v;
            const int a = int(150.0 * v + 0.5);     // 150 = the gradients' full tint
            row[x] = qPremultiply(qRgba(base.red(), base.green(), base.blue(), a));
        }
    }
}

void ImageView::drawBeamMask(QPainter *painter, const QRectF &br, bool drawTint)
{
    /* 1) Tint, in mask space (skipped when the whole-mask composite is already shown). */
    if (drawTint) {
        beamEnsureTint();
        maskDrawSpaceImage(painter, maskBeamTint);
    }

    if (pinsHidden) return;             // H: tint only, no guides or handles

    /* 2) The two edges, the spine between its handles, and the handles -- viewport
       coords, so they keep a constant on-screen size. The edges run across the whole
       frame, stopping where a taper brings them together. Drawn the Radial gradient's way
       (drawRadialMask): a SOLID pair at the nominal boundary (t = 1, through the width
       handles) and, while there is any feather, a DASHED pair at the half-coverage
       distance (MaskFalloff::Shape::h), which is what Shift + wheel visibly moves. With
       feather 0 the two coincide, so only the solid pair is drawn. */
    const QSizeF fr = maskNormFrameSize();
    if (fr.isEmpty()) return;
    const double fw = fr.width(), fh = fr.height();
    const BeamMask::Shape b = BeamMask::make(maskP1, maskP2, maskBeamWidth, maskBeamTaper,
                                             fw, fh);
    QPointF h[7];
    maskBeamHandles(h);

    painter->save();
    painter->resetTransform();
    painter->setRenderHint(QPainter::Antialiasing, true);
    QPainterPath clip;
    clip.addPolygon(mapFromScene(pmItem->mapToScene(br)));
    painter->setClipPath(clip);

    if (b.valid) {
        /* s spans every point of the frame the spine can reach. */
        const double S = std::hypot(fw, fh) + std::hypot(b.cx - fw / 2.0, b.cy - fh / 2.0);
        double sLo = -S, sHi = S;
        if (b.slope < 0.0) sHi = std::min(sHi, -b.hw / b.slope);    // apex toward p2
        if (b.slope > 0.0) sLo = std::max(sLo, -b.hw / b.slope);    // apex toward p1
        /* k scales the local half-width: 1 = the boundary, h = half coverage. */
        auto edgePt = [&](double s, double side, double k) {
            const double off = side * k * std::max(0.0, b.hw + b.slope * s);
            return maskNormToViewport(QPointF((b.cx + b.ux * s - b.uy * off) / fw,
                                              (b.cy + b.uy * s + b.ux * off) / fh));
        };
        QPen edgePen(QColor(255, 255, 255, 210)); edgePen.setWidthF(1.4);
        painter->setPen(edgePen);
        painter->setBrush(Qt::NoBrush);
        for (double side : {1.0, -1.0})
            painter->drawLine(edgePt(sLo, side, 1.0), edgePt(sHi, side, 1.0));

        const double featherK = MaskFalloff::shapeFor(maskFeather).h;
        if (maskFeather > 0.0 && featherK < 0.999) {
            QPen featherPen(QColor(255, 255, 255, 150));
            featherPen.setWidthF(1.1);
            featherPen.setStyle(Qt::DashLine);
            featherPen.setDashPattern({5.0, 4.0});
            painter->setPen(featherPen);
            for (double side : {1.0, -1.0})
                painter->drawLine(edgePt(sLo, side, featherK),
                                  edgePt(sHi, side, featherK));
        }
    }

    QPen spinePen(QColor(255, 255, 255, 210)); spinePen.setWidthF(1.4);
    painter->setPen(spinePen);
    painter->drawLine(h[0], h[1]);

    auto handle = [&](const QPointF &c, double r, const QColor &fill) {
        painter->setPen(QPen(QColor(0,0,0,180), 1.2));
        painter->setBrush(fill);
        painter->drawEllipse(c, r, r);
    };
    handle(h[2], 4.5, QColor(255,255,255,235));                 // centre (move)
    handle(h[0], 5.5, QColor(120,200,255,235));                 // spine ends (turn)
    handle(h[1], 5.5, QColor(120,200,255,235));
    /* Taper stems first, so the width handles they hang off draw over the joint. The
       knob is the Radial's rotate knob: a stub that turns something. */
    painter->setPen(spinePen);
    painter->drawLine(h[3], h[5]);
    painter->drawLine(h[4], h[6]);
    handle(h[3], 4.5, QColor(255,220,120,235));                 // width
    handle(h[4], 4.5, QColor(255,220,120,235));
    handle(h[5], 5.0, QColor(120,255,160,235));                 // taper (turn the edge)
    handle(h[6], 5.0, QColor(120,255,160,235));
    painter->restore();
}

void ImageView::drawRadialMask(QPainter *painter, const QRectF &br, bool drawTint)
{
    /* The ellipse lives in MASK-frame pixels (the geometry stage's input, where the
       render defines it); frameToItem carries that frame onto the displayed photo, so a
       crop or straighten moves the overlay with the content, not the visible edges. */
    const QSizeF fr = maskNormFrameSize();
    if (fr.isEmpty()) return;
    const double fw = fr.width(), fh = fr.height();
    QTransform frameToItem;
    frameToItem.scale(1.0 / fw, 1.0 / fh);
    frameToItem = frameToItem * maskNormToItem();

    const QPointF ci(maskC.x()*fw, maskC.y()*fh);       // centre, mask-frame px
    const double ax = qMax(1.0, maskRx*fw), ay = qMax(1.0, maskRy*fh);

    /* 1) Elliptical tint ramp (scene coords) via a transformed radial gradient: a unit
       circle mapped to the rotated frame ellipse, then to scene. Coverage is 100% at the
       centre and falls outward on the shared MaskFalloff profile, ~8% at the boundary at
       feather 82 (Invert swaps); feather pulls the half-coverage radius inward. Skipped
       when the whole-mask composite tint is already shown (drawTint=false): only the
       handles are drawn. */
    if (drawTint) {
        const QColor base = maskTintColor();        // the one overlay color
        QColor clear = base; clear.setAlpha(0);
        QColor full  = base; full.setAlpha(150);
        const QColor cIn   = maskInverted ? clear : full;   // at the centre
        const QColor cEdge = maskInverted ? full  : clear;  // out past the boundary
        const int aIn = cIn.alpha(), aEd = cEdge.alpha();
        /* The gradient is defined on the unit circle but the profile has a TAIL past it
           (MaskFalloff), so the brush circle is stretched to tMax and the stops laid out
           in those units -- otherwise the tail would be clipped to a hard ring at the
           ellipse. Stops sample the same table the render reads. */
        MaskFalloff::Lut lut;
        const bool hard = maskFeather <= 0.0;
        if (!hard) lut.build(maskFeather);
        const double tMax = hard ? 1.0 : qMax(1e-6, lut.tMax());
        QRadialGradient rg(QPointF(0, 0), 1.0);
        if (hard) {
            rg.setColorAt(0.0, cIn);
            rg.setColorAt(0.9999, cIn);
            rg.setColorAt(1.0, cEdge);
        }
        else {
            const int N = 24;
            for (int k = 0; k <= N; ++k) {
                const double s = double(k) / N;                 // 0..1 of tMax
                QColor c = base;
                c.setAlpha(int(aIn + (aEd - aIn) * (1.0 - lut.at(s * tMax)) + 0.5));
                rg.setColorAt(s, c);
            }
        }
        QBrush brush(rg);
        QTransform E;
        E.translate(ci.x(), ci.y()); E.rotate(maskAngle);
        E.scale(ax * tMax, ay * tMax);
        // unit circle -> mask-frame ellipse -> displayed photo -> scene
        brush.setTransform(E * frameToItem * pmItem->sceneTransform());
        painter->save();
        painter->setPen(Qt::NoPen);
        painter->setBrush(brush);
        painter->drawPolygon(pmItem->mapToScene(br));          // fills only the image area
        painter->restore();
    }

    if (pinsHidden) return;             // H: tint only, no guides or handles

    /* 2) Ellipse outlines + centre/axis handles, viewport coords (constant on-screen
       size). Two outlines are shown: the solid outline through the axis handles (the
       mask's nominal boundary, t = 1) and a dashed ellipse at the HALF-COVERAGE radius
       (MaskFalloff::Shape::h). Half coverage is the only radius the Gaussian profile
       makes a promise about -- there is no "ramp starts here" circle any more, since
       coverage falls from the centre outward -- and it is the same convention the brush
       cursor's inner ring uses. With feather 0 the two coincide, so only the solid one
       is drawn. */
    painter->save();
    painter->resetTransform();
    const double a = maskAngle * 0.017453292519943295;
    const double ca = std::cos(a), sa = std::sin(a);
    auto ellipseVp = [&](double k) {
        QPolygonF poly;
        const int N = 48;
        for (int i = 0; i <= N; ++i) {
            const double t = (6.283185307179586 * i) / N;
            const double lx = k * ax * std::cos(t), ly = k * ay * std::sin(t);
            const QPointF pFrame = ci + QPointF(ca*lx - sa*ly, sa*lx + ca*ly);
            poly << mapFromScene(pmItem->mapToScene(frameToItem.map(pFrame)));
        }
        return poly;
    };
    QPen outline(QColor(255, 255, 255, 210)); outline.setWidthF(1.4);
    painter->setPen(outline); painter->setBrush(Qt::NoBrush);
    painter->drawPolyline(ellipseVp(1.0));                      // outer boundary (0%)

    const double featherK = MaskFalloff::shapeFor(maskFeather).h;
    if (maskFeather > 0.0 && featherK < 0.999) {
        QPen featherPen(QColor(255, 255, 255, 150));
        featherPen.setWidthF(1.1);
        featherPen.setStyle(Qt::DashLine);
        featherPen.setDashPattern({5.0, 4.0});
        painter->setPen(featherPen);
        painter->drawPolyline(ellipseVp(featherK));             // half coverage
        painter->setPen(outline);
    }

    auto handle = [&](const QPointF &c, double r, const QColor &fill) {
        painter->setPen(QPen(QColor(0, 0, 0, 180), 1.2));
        painter->setBrush(fill);
        painter->drawEllipse(c, r, r);
    };
    QPointF h[4];
    maskRadialAxisHandles(br, h);
    /* Rotate stub: a short stem beyond the +x handle ending in a knob. */
    const QPointF hx = mapFromScene(pmItem->mapToScene(h[0]));
    const QPointF rotV = maskRadialRotateHandleVp(br);
    painter->setPen(outline);
    painter->drawLine(hx, rotV);
    for (int i = 0; i < 4; ++i)
        handle(mapFromScene(pmItem->mapToScene(h[i])), 5.0, QColor(120, 200, 255, 235));
    handle(rotV, 5.0, QColor(120, 255, 160, 235));                      // rotate
    handle(maskNormToViewport(maskC), 4.5, QColor(255, 255, 255, 235)); // centre (move)
    painter->restore();
}

/* ---- Brush ---- */

double ImageView::brushRadiusBufPx() const
{
    const double frac = qBound(0.0, maskBrushSize, 100.0) / 200.0;   // diameter % -> radius fraction
    return frac * std::max(maskBrushW, maskBrushH);
}

QPointF ImageView::brushNormToBuf(QPointF n) const
{
    return QPointF(n.x() * maskBrushW, n.y() * maskBrushH);
}

void ImageView::brushBuildBuffers(const QString &paramsJson)
{
    const QJsonObject o = QJsonDocument::fromJson(paramsJson.toUtf8()).object();
    maskBrushStrokesJson = o.value("strokes").toArray();
    maskBrushW = maskBrushH = 0;        // force a rebuild
    brushEnsureBuffers();
}

void ImageView::brushEnsureBuffers()
{
    /* (Re)build the preview buffers from the committed strokes whenever the frame they
       cover changes size (e.g. the overlay began before the new image was shown). They
       are in MASK space -- the geometry stage's uncropped input, which is where the
       strokes are normalized and where the render rasterizes them -- so a crop does not
       change what a stroke covers, and drawMaskSpaceImage maps them onto the photo.
       Capped resolution so a live rebuild stays cheap; strokes are normalized so any
       size is valid. */
    const QSizeF fr = maskNormFrameSize();
    if (fr.width() <= 0 || fr.height() <= 0) return;
    const int cap = 1280;
    const double longE = std::max(fr.width(), fr.height());
    const double s = (longE > cap) ? cap / longE : 1.0;
    const int w = std::max(1, int(fr.width()  * s));
    const int h = std::max(1, int(fr.height() * s));
    if (w == maskBrushW && h == maskBrushH && !maskBrushMain.empty()) return;   // already current
    maskBrushW = w; maskBrushH = h;
    maskBrushMain.assign(size_t(w) * h, 0.0f);
    maskBrushStroke.assign(size_t(w) * h, 0.0f);
    ensureAutoGuide();                  // committed auto-mask strokes need the guide to re-raster
    BrushStamp::rasterize(maskBrushStrokesJson, maskBrushMain.data(), maskBrushScratch,
                          w, h, 0, maskGuide.get());
    brushRebuildPreview();
}

void ImageView::brushRebuildPreview(QRect region)
{
    if (maskBrushW <= 0 || maskBrushH <= 0) { maskBrushPreview = QImage(); return; }
    if (maskBrushPreview.width() != maskBrushW || maskBrushPreview.height() != maskBrushH) {
        maskBrushPreview = QImage(maskBrushW, maskBrushH, QImage::Format_ARGB32);
        region = QRect();                       // size changed -> full rebuild
    }
    if (region.isNull()) region = QRect(0, 0, maskBrushW, maskBrushH);
    region &= QRect(0, 0, maskBrushW, maskBrushH);
    if (region.isEmpty()) return;
    /* Painting missed sky: only the stroke in progress, as a light wash (reddish while
       erasing). It says where the brush has been -- what is sky there shows in the veil
       a moment after the release, and the strokes before it already do. */
    const bool wash = isPaintingSky();
    const QColor base = !wash          ? maskTintColor()   // the one overlay color
                      : maskBrushErase ? QColor(255, 120, 120)
                                       : QColor(255, 255, 255);
    const int R = base.red(), Gc = base.green(), B = base.blue();
    const double tint = (wash ? 80.0 : 150.0) / 255.0;
    const double flow = qBound(0.0, maskBrushFlow, 100.0) / 100.0;
    const float *mn = maskBrushMain.data();
    const float *st = maskBrushStroke.data();
    for (int y = region.top(); y <= region.bottom(); ++y) {
        QRgb *line = reinterpret_cast<QRgb*>(maskBrushPreview.scanLine(y));
        const size_t rowK = size_t(y) * maskBrushW;
        for (int x = region.left(); x <= region.right(); ++x) {
            const size_t k = rowK + x;
            float m = mn[k];
            if (wash) m = maskPainting ? st[k] : 0.0f;
            else if (maskPainting && st[k] > 0.0f) {       // composite the live stroke
                const float a = float(flow) * st[k];
                m = maskBrushErase ? m * (1.0f - a) : m + a * (1.0f - m);
            }
            const float disp = maskInverted ? (1.0f - m) : m;
            const int alpha = int(disp * tint * 255.0 + 0.5);
            line[x] = qRgba(R, Gc, B, alpha);
        }
    }
}

QRect ImageView::brushSegRect(QPointF a, QPointF b) const
{
    const double r = brushRadiusBufPx() + 2.0;   // outer extent = radius (feather softens inward)
    const int x0 = int(std::floor(std::min(a.x(), b.x()) - r));
    const int x1 = int(std::ceil (std::max(a.x(), b.x()) + r));
    const int y0 = int(std::floor(std::min(a.y(), b.y()) - r));
    const int y1 = int(std::ceil (std::max(a.y(), b.y()) + r));
    return QRect(x0, y0, x1 - x0 + 1, y1 - y0 + 1) & QRect(0, 0, maskBrushW, maskBrushH);
}

void ImageView::brushStampTo(QPointF bufPt)
{
/*
    Extend the in-progress stroke to bufPt. Dabs are placed at a fixed ARC-LENGTH spacing
    and maskBrushDabCarry threads the residual across mouse-moves, so a slow drag
    delivering a move every few pixels costs the same as a fast one over that distance;
    see BrushStamp::kDabSpacing for why that matters (the develop render replays the
    same rule, so preview and render stay in step).

    The cursor point is then stamped unconditionally: the spaced walk can stop up to one
    step short, and the painted area must never trail the brush.
*/
    const double radius = brushRadiusBufPx();
    const double f = qBound(0.0, maskFeather, 100.0) / 100.0;
    const BrushStamp::AutoMaskCtx *am = maskStrokeAM.on ? &maskStrokeAM : nullptr;
    maskBrushDabCarry = BrushStamp::segmentMax(maskBrushStroke.data(),
                                               maskBrushW, maskBrushH,
                                               maskBrushLast, bufPt, radius, f, am,
                                               maskBrushDabCarry);
    BrushStamp::dabMax(maskBrushStroke.data(), maskBrushW, maskBrushH,
                       bufPt.x(), bufPt.y(), radius, f, am);
    maskBrushLast = bufPt;
}

/* Minimum mask brush size as a % of the long edge = a ~3 px diameter on the image, never
   finer than the shared kBrushSizeStep the dock slider works in (maskBrushSize is
   diameter/long-edge * 100). Mirrors spotSizeMin so both brushes reach the same floor. */
double ImageView::maskBrushSizeMin() const
{
    const QRectF br = pmItem ? pmItem->boundingRect() : QRectF();
    const double longE = std::max(br.width(), br.height());
    if (longE <= 0) return kBrushSizeStep;
    return std::clamp(300.0 / longE, kBrushSizeStep, 100.0);   // 3px / longE, as a percent
}

void ImageView::setBrushSize(double size)
{
    /* Quantised to kBrushSizeStep so the cursor, the dock slider and the sidecar all hold
       the same number -- rounding it to a whole percent (as the dock once did) is what
       made small brushes unreachable. */
    const double q = std::round(size / kBrushSizeStep) * kBrushSizeStep;
    const double sz = qBound(maskBrushSizeMin(), q, 100.0);
    if (std::abs(sz - maskBrushSize) < kBrushSizeStep / 2.0) return;
    maskBrushSize = sz;
    emit maskBrushSizeRequested(maskBrushSize);     // sync the dock + persist
    if (maskEditMode && maskHover) viewport()->update();   // cursor circle
}

/* Relative resize (two-finger drag / wheel, and the [ ] keys). A fixed delta is useless at
   both ends of a 0.1..100 range: it crawls at 80 and jumps from 0.5 to 5. Scaling keeps
   the gesture feeling the same at any size. */
void ImageView::scaleBrushSize(double factor)
{
    const double target = maskBrushSize * factor;
    /* Below ~1% a proportional step is smaller than the quantum, so the size would stick;
       fall back to one step in the gesture's direction. */
    if (std::abs(target - maskBrushSize) < kBrushSizeStep)
        setBrushSize(maskBrushSize + (factor >= 1.0 ? kBrushSizeStep : -kBrushSizeStep));
    else
        setBrushSize(target);
}

void ImageView::adjustMaskFeather(double delta)
{
    if (isPaintingSky()) return;        // a sky stroke has no feather
    /* Shift + wheel over a Linear/Radial/Beam gradient or the Brush. The gradient
       overlay ramp (and the Radial / Beam dashed half-coverage line) redraws from
       maskFeather at once; the brush uses it for the NEXT stroke (and its cursor's inner
       half-coverage ring). The dock persists it and re-composites. */
    const double f = qBound(0.0, maskFeather + delta, 100.0);
    if (f == maskFeather) return;
    maskFeather = f;
    emit maskFeatherRequested(maskFeather);     // sync the dock + persist
    if (maskEditMode) viewport()->update();     // ramp / cursor ring
}

void ImageView::ensureAutoGuide()
{
    /* Build the auto-mask color guide (YCbCr, see BrushStamp) from the displayed image and
       register it by path so the develop render samples the SAME guide as this preview. The
       guide is sampled in MASK space (BrushStamp works in the geometry stage's input coords),
       so a cropped/straightened/warped display is placed back into that frame first -- else
       the auto-mask would confine strokes to the wrong content. What the geometry threw away
       has no pixels to offer and is left mid-grey; strokes there are outside the photo anyway.

       RESOLUTION FOLLOWS THE BRUSH. A fixed 1024px guide was the second half of the auto-mask
       failure: it is the whole FRAME, so a small brush on a big file covered ~10 guide pixels
       and every decision -- reference color, tolerance, the flood fill -- was made on a
       handful of mush. The guide long edge is chosen so the brush DIAMETER spans at least
       kGuidePxPerDab guide pixels, clamped to [1024, 3072] (a 3072px YCbCr guide is ~19 MB). */
    /* The SMALLEST brush the guide has to serve: the one loaded now, and any auto-masked
       stroke already committed -- re-opening a submask must re-rasterize its strokes against
       a guide at least as fine as the one they were painted with, or the mask would shift. */
    double finest = qBound(0.1, maskBrushSize, 100.0);
    for (const QJsonValue &sv : maskBrushStrokesJson) {
        const QJsonObject so = sv.toObject();
        if (!so.value("autoMask").toBool(false)) continue;
        finest = std::min(finest, qBound(0.1, so.value("size").toDouble(20), 100.0));
    }
    const int wantLong = int(qBound(1024.0, kGuidePxPerDab / (finest / 100.0), 3072.0));
    if (maskGuide && maskGuide->valid()) {
        /* Good enough for this brush? (Re-registering is still needed: the shared store has a
           crude size cap, and the render's getGuide() must never come up empty and paint
           unconfined.) */
        if (std::max(maskGuide->w, maskGuide->h) >= int(wantLong * 0.9)) {
            if (!currentImagePath.isEmpty() && !BrushStamp::getGuide(currentImagePath))
                BrushStamp::putGuide(currentImagePath, maskGuide);
            return;
        }
    }
    if (!pmItem || pmItem->pixmap().isNull() || currentImagePath.isEmpty()) return;
    const QImage img = pmItem->pixmap().toImage();
    if (img.isNull()) return;
    const QSizeF fr = maskNormFrameSize();
    if (fr.width() <= 0 || fr.height() <= 0) return;
    const double longE = std::max(fr.width(), fr.height());
    const double s = (longE > wantLong) ? wantLong / longE : 1.0;
    const int gw = std::max(1, int(fr.width()  * s));
    const int gh = std::max(1, int(fr.height() * s));
    QImage lowRes(gw, gh, QImage::Format_ARGB32);
    if (developGeom.isIdentity()) {
        lowRes = img.scaled(gw, gh, Qt::IgnoreAspectRatio, Qt::SmoothTransformation)
                   .convertToFormat(QImage::Format_ARGB32);
    }
    else {
        /* Displayed px -> mask norm -> guide px: the inverse of what the render's
           geometry stage did, so the guide lines up with the strokes' coords. */
        lowRes.fill(qRgb(128, 128, 128));
        QTransform toGuide;
        toGuide.scale(gw, gh);
        QTransform disp;                                    // pmItem px -> displayed px
        const QRectF br = pmItem->boundingRect();
        if (br.width() > 0 && img.width() > 0)
            disp.scale(br.width() / img.width(), br.height() / img.height());
        QPainter p(&lowRes);
        p.setRenderHint(QPainter::SmoothPixmapTransform, true);
        p.setTransform(disp * maskItemToNorm() * toGuide);
        p.drawImage(0, 0, img);
    }
    auto g = std::make_shared<BrushStamp::Guide>();
    g->w = gw; g->h = gh; g->ycc.resize(size_t(gw) * gh * 3);
    for (int y = 0; y < gh; ++y) {
        const QRgb *line = reinterpret_cast<const QRgb*>(lowRes.constScanLine(y));
        uchar *out = g->ycc.data() + size_t(y) * gw * 3;
        for (int x = 0; x < gw; ++x, out += 3) {
            const QRgb p = line[x];
            const double r = qRed(p), gr = qGreen(p), b = qBlue(p);
            const double Y = 0.299 * r + 0.587 * gr + 0.114 * b;    // BT.601, display-referred
            out[0] = uchar(std::clamp(Y, 0.0, 255.0));
            out[1] = uchar(std::clamp(128.0 + 0.564 * (b - Y), 0.0, 255.0));    // Cb
            out[2] = uchar(std::clamp(128.0 + 0.713 * (r - Y), 0.0, 255.0));    // Cr
        }
    }
    maskGuide = g;
    BrushStamp::putGuide(currentImagePath, g);
}

void ImageView::toggleAutoMask()
{
    if (isPaintingSky()) return;        // the sky's own colors decide, not the brush's
    maskBrushAutoMask = !maskBrushAutoMask;
    if (maskBrushAutoMask) ensureAutoGuide();
    emit maskBrushAutoMaskRequested(maskBrushAutoMask);   // sync the dock checkbox + persist
    if (maskEditMode && maskHover) viewport()->update();  // cursor hint
}

void ImageView::brushUndoStroke()
{
    if (maskBrushStrokesJson.isEmpty()) return;
    maskBrushStrokesJson.removeLast();
    maskBrushW = maskBrushH = 0;                     // force re-raster of the remaining strokes
    brushEnsureBuffers();
    viewport()->update();
    /* Persist the shortened stroke list and re-render. */
    emit maskGeometryChanged(brushParamsJson(false));
}

QJsonObject ImageView::brushStrokeJson() const
{
    /* The stroke currently under the cursor. Every per-stroke setting is captured here
       because the render rasterizes each stroke with the settings it was painted with
       (changing Size/Feather/Flow later must not reshape strokes already laid down). */
    QJsonArray pts;
    for (double v : maskStrokePts) pts.append(v);
    QJsonObject stroke;
    stroke["pts"]          = pts;
    stroke["size"]         = maskBrushSize;
    stroke["feather"]      = maskFeather;
    stroke["flow"]         = maskBrushFlow;
    stroke["erase"]        = maskBrushErase;
    stroke["autoMask"]     = maskBrushAutoMask;
    return stroke;
}

QString ImageView::brushParamsJson(bool withLiveStroke) const
{
    QJsonArray strokes = maskBrushStrokesJson;
    if (withLiveStroke && maskStrokePts.size() >= 2) strokes.append(brushStrokeJson());
    QJsonObject o;
    o["size"]         = maskBrushSize;
    o["flow"]         = maskBrushFlow;
    o["autoMask"]     = maskBrushAutoMask;
    o["strokes"]      = strokes;
    return QString::fromUtf8(QJsonDocument(o).toJson(QJsonDocument::Compact));
}

void ImageView::maskEmitLiveGeometry(LiveEmit kind)
{
/*
    Hand the IN-PROGRESS geometry to the dock mid-gesture so the scope's adjustments
    re-render through it -- the point of a mask is its effect, and waiting for the
    mouse-up to see it made masking a guess. The dock stores the geometry without
    rebuilding the tree (setActiveMaskParams), so the live edit state here is untouched.

    THROTTLED: each emit costs a proxy develop render of the whole scope stack, while the
    on-canvas feedback (maskBrushPreview for a stroke, the handles/gradient for a drag) is
    already redrawn on every move. ~10 Hz keeps the effect honest without turning a fast
    gesture into a render queue. Both release emits are unconditional, so the settled
    result is never a throttled approximation.

    ONE throttle serves both gestures: a brush stroke and a handle drag are mutually
    exclusive (mousePressEvent takes one branch or the other), so they cannot interleave.
*/
    /* Wheel is a buttonless gesture (no press/release bracket), so it is always live:
       its trailing emit below is what carries the settled geometry. */
    const bool live = (kind == LiveEmit::Wheel) ? true
                    : (kind == LiveEmit::Brush) ? maskPainting
                    : (kind == LiveEmit::Selection) ? selectCanvas->isDragging()
                    : (kind == LiveEmit::Light) ? lightCanvas->isDown()
                                                    : (maskDrag >= 0);
    if (!live) return;
    if (kind == LiveEmit::Brush && maskStrokePts.size() < 2)
        return;                                   // a single dab: nothing to render yet
    /* Each version of the stroke would be searched for sky from scratch, only to be
       replaced by the next: worked out once, on release. */
    if (kind == LiveEmit::Brush && isPaintingSky()) return;
    const qint64 due = maskStrokeLiveClock.isValid()
                       ? kMaskStrokeLiveMs - maskStrokeLiveClock.elapsed() : 0;
    if (due > 0) {
        /* Too soon. Schedule ONE trailing emit rather than dropping the tick: a gesture
           that PAUSES mid-swipe (paint a bit, stop, look) must not leave the effect
           showing the mask as it was up to 100ms ago. The re-entry re-checks `live`, so a
           gesture that ended while the timer was pending simply drops it -- its own
           unconditional release emit has already carried the final geometry. */
        if (!maskStrokeLivePending) {
            maskStrokeLivePending = true;
            QTimer::singleShot(int(due), this, [this, kind]{
                maskStrokeLivePending = false;
                maskEmitLiveGeometry(kind);
            });
        }
        return;
    }
    maskStrokeLiveClock.restart();
    emit maskGeometryChanged(kind == LiveEmit::Brush ? brushParamsJson(true)
                             : kind == LiveEmit::Selection ? selectCanvas->params()
                             : kind == LiveEmit::Light ? lightCanvas->params()
                                                           : maskParamsJson());
}

void ImageView::brushEmitLiveGeometry()
{
    maskEmitLiveGeometry(LiveEmit::Brush);
}

/* ---- Object Mask perimeter-paint helpers (reuse the brush buffers) ---- */

void ImageView::objEnsureBuffers()
{
    /* Fit the ROI to the committed perimeter strokes and re-raster them into
       maskBrushMain (the wall), in the local raster ObjectTrace::build uses -- so the
       amber/green shown, and the Build Mask gate, are the render's own decision.
       Rebuilds only when forced (maskBrushW = 0) or the mask frame changed, so a live
       paint stays cheap. Strokes are normalized. */
    const QSizeF fr = maskNormFrameSize();
    if (fr.width() <= 0 || fr.height() <= 0) return;
    if (maskBrushW > 0 && fr == maskObjFrame && !maskBrushMain.empty()) return;   // current
    maskObjFrame = fr;
    const ObjectTrace::Raster r = ObjectTrace::geometry(
        ObjectTrace::roiFor(maskBrushStrokesJson, fr.width(), fr.height()),
        fr.width(), fr.height());
    if (r.w <= 0 || r.h <= 0) return;
    maskObjRoi = r.roi;
    maskObjLongPx = r.longPx;
    maskBrushW = r.w; maskBrushH = r.h;
    ObjectTrace::rasterize(maskBrushStrokesJson, r, maskBrushMain, maskBrushScratch);
    maskBrushStroke.assign(size_t(r.w) * r.h, 0.0f);
    objRecomputeFill();
    objRebuildPreview();
}

void ImageView::objRegrow()
{
    /* The live stroke has left the ROI (or a first stroke has begun on a whole-frame
       one): refit it around the committed strokes plus the live stroke so far, with a
       generous pad so a growing stroke refits only now and then, and re-raster both. */
    const QSizeF fr = maskObjFrame;
    if (fr.width() <= 0 || fr.height() <= 0) return;
    QJsonArray live;
    QJsonArray pts;
    for (double v : maskStrokePts) pts.append(v);
    QJsonObject so;
    so["pts"] = pts; so["size"] = maskBrushSize; so["erase"] = false;
    live.append(so);
    QJsonArray all = maskBrushStrokesJson;
    all.append(so);
    const ObjectTrace::Raster r = ObjectTrace::geometry(
        ObjectTrace::roiFor(all, fr.width(), fr.height(), /*pad*/0.5),
        fr.width(), fr.height());
    if (r.w <= 0 || r.h <= 0) return;
    maskObjRoi = r.roi;
    maskObjLongPx = r.longPx;
    maskBrushW = r.w; maskBrushH = r.h;
    ObjectTrace::rasterize(maskBrushStrokesJson, r, maskBrushMain, maskBrushScratch);
    ObjectTrace::rasterize(live, r, maskBrushStroke, maskBrushScratch);
    if (maskStrokePts.size() >= 2)
        maskBrushLast = objNormToBuf(QPointF(maskStrokePts[maskStrokePts.size() - 2],
                                             maskStrokePts.last()));
    maskBrushDabCarry = 0.0;
}

bool ImageView::objLiveFits(QPointF bp) const
{
    /* A dab at bp, plus room for the closure's bridge, stays inside the raster -- or
       runs off a side of it that is the frame's own edge, which is as far as it goes. */
    const double m = objRadiusBufPx() * 1.5 + 2.0;
    const bool l = maskObjRoi.left()   <= 0.0 || bp.x() - m >= 0.0;
    const bool t = maskObjRoi.top()    <= 0.0 || bp.y() - m >= 0.0;
    const bool rr = maskObjRoi.right()  >= 1.0 || bp.x() + m <= maskBrushW;
    const bool b = maskObjRoi.bottom() >= 1.0 || bp.y() + m <= maskBrushH;
    return l && t && rr && b;
}

QPointF ImageView::objNormToBuf(QPointF n) const
{
    if (maskObjRoi.width() <= 0.0 || maskObjRoi.height() <= 0.0) return QPointF();
    return QPointF((n.x() - maskObjRoi.x()) / maskObjRoi.width()  * maskBrushW,
                   (n.y() - maskObjRoi.y()) / maskObjRoi.height() * maskBrushH);
}

double ImageView::objRadiusBufPx() const
{
    return (qBound(0.0, maskBrushSize, 100.0) / 200.0) * maskObjLongPx;
}

void ImageView::objRecomputeFill()
{
    /* Combine the committed wall (maskBrushMain) with the current stroke, then flood-fill
       the enclosed region. Same raster and ObjectTrace::closure the render runs, so the
       amber/green matches what SAM is handed on Build Mask. */
    const size_t n = size_t(maskBrushW) * maskBrushH;
    if (n == 0) { maskObjClosed = false; maskObjPerim.clear(); maskObjFill.clear(); return; }
    maskObjPerim.assign(maskBrushMain.begin(), maskBrushMain.end());
    if (maskObjDrawing)                         // fold the live stroke in (add / erase)
        BrushStamp::composite(maskObjPerim.data(), maskBrushStroke.data(), n, 1.0, maskBrushErase);
    /* The live stroke is not in maskBrushStrokesJson yet, so its size is passed in. */
    ObjectTrace::Raster r;
    r.roi = maskObjRoi; r.w = maskBrushW; r.h = maskBrushH; r.longPx = maskObjLongPx;
    maskObjClosed = ObjectTrace::closure(maskBrushStrokesJson, r, maskObjPerim,
                                         (maskObjDrawing && !maskBrushErase) ? maskBrushSize
                                                                             : 0.0,
                                         maskObjFill);
}

void ImageView::objRebuildPreview()
{
    /* Amber (open) / green (closed) tint: the perimeter wall at a strong alpha, plus the
       enclosed interior at a faint alpha once the loop closes. Open -> fill == wall,
       so only the amber boundary shows. Full rebuild (cheap on the capped buffer). */
    if (maskBrushW <= 0 || maskBrushH <= 0) { maskBrushPreview = QImage(); return; }
    if (maskBrushPreview.width() != maskBrushW || maskBrushPreview.height() != maskBrushH)
        maskBrushPreview = QImage(maskBrushW, maskBrushH, QImage::Format_ARGB32);
    const QColor col = maskObjClosed ? QColor(60, 200, 90) : QColor(240, 170, 30);
    const int R = col.red(), Gc = col.green(), B = col.blue();
    const float *wall = maskObjPerim.data();
    const float *fill = maskObjFill.data();
    const bool haveFill = maskObjFill.size() == size_t(maskBrushW) * maskBrushH;
    for (int y = 0; y < maskBrushH; ++y) {
        QRgb *line = reinterpret_cast<QRgb*>(maskBrushPreview.scanLine(y));
        const size_t rowK = size_t(y) * maskBrushW;
        for (int x = 0; x < maskBrushW; ++x) {
            const size_t k = rowK + x;
            int alpha = 0;
            if (wall[k] >= 0.5f)                                    alpha = 165;   // wall
            else if (maskObjClosed && haveFill && fill[k] >= 0.5f)  alpha = 70;    // fill
            line[x] = qRgba(R, Gc, B, alpha);
        }
    }
}

bool ImageView::maskStrokeIsErase() const
{
    return (maskStrokeInFlight() && maskBrushErase) || selectCanvas->isCutting();
}

bool ImageView::maskOptWouldErase() const
{
    if (!maskEditMode) return false;
    if (selectCanvas->optCuts()) return true;
    return G::useBrushEraseStroke && (maskIsBrush() || maskIsObject())
           && (!maskBrushStrokesJson.isEmpty() || isPaintingSky());
}

bool ImageView::hasMaskStrokeToUndo() const
{
    if (!maskEditMode) return false;
    if (selectCanvas->canUndo()) return true;
    return (maskIsBrush() || maskIsObject()) && !maskBrushStrokesJson.isEmpty();
}

bool ImageView::undoMaskStroke()
{
    if (!hasMaskStrokeToUndo()) return false;
    if (selectCanvas->isActive()) return selectCanvas->undo();
    if (maskIsObject()) objUndoStroke();
    else                brushUndoStroke();
    return true;
}

void ImageView::objUndoStroke()
{
    /* Local, like a new stroke: the change waits for Build Mask. Undoing back to the
       built list leaves nothing pending. */
    if (maskBrushStrokesJson.isEmpty()) return;
    maskBrushStrokesJson.removeLast();
    maskBrushW = maskBrushH = 0;                     // force re-raster of the rest
    objEnsureBuffers();
    objNotifyPending();
    viewport()->update();
}

QString ImageView::objParamsJson() const
{
    QJsonObject o;
    o["size"] = maskBrushSize;
    o["strokes"] = maskBrushStrokesJson;
    return QString::fromUtf8(QJsonDocument(o).toJson(QJsonDocument::Compact));
}

bool ImageView::objectBuildPending() const
{
    return maskEditMode && maskIsObject() && maskBrushStrokesJson != maskObjBuilt;
}

bool ImageView::objectCanBuild() const
{
    /* An open trace encloses nothing, so there is nothing for SAM to refine. Erasing
       every stroke is buildable: it empties the submask. */
    return objectBuildPending() && !maskObjDrawing
           && (maskObjClosed || maskBrushStrokesJson.isEmpty());
}

void ImageView::objNotifyPending()
{
    const bool pending = objectBuildPending();
    const bool can = objectCanBuild();
    const bool any = maskEditMode && maskIsObject() && !maskBrushStrokesJson.isEmpty();
    if (pending == maskObjNotified && can == maskObjNotifiedCan && any == maskObjNotifiedAny)
        return;
    maskObjNotified = pending;
    maskObjNotifiedCan = can;
    maskObjNotifiedAny = any;
    emit objectPendingChanged(pending, can, any);
}

void ImageView::buildObjectMask()
{
    /* Hand the strokes to the submask: DevelopProperties::setActiveMaskParams stores them
       (one History step per build) and MW::ensureObjectMask fills the closed trace and
       SAM-refines it, behind its own popup. */
    if (!objectCanBuild()) return;
    if (G::isLogger) G::log("ImageView::buildObjectMask");
    maskObjBuilt = maskBrushStrokesJson;
    maskObjBuiltPath = currentImagePath;
    objNotifyPending();
    emit maskGeometryChanged(objParamsJson());
    viewport()->update();
}

void ImageView::cancelObjectStrokes()
{
    if (!objectBuildPending()) return;
    if (G::isLogger) G::log("ImageView::cancelObjectStrokes");
    maskObjDrawing = false;
    maskBrushStrokesJson = maskObjBuilt;
    maskBrushW = maskBrushH = 0;                     // re-raster the built strokes
    objEnsureBuffers();
    objNotifyPending();
    viewport()->update();
}

bool ImageView::objectToolWants(const QKeyEvent *event) const
{
    /* Only while strokes wait: otherwise Return finishes the submask and Esc closes it,
       as for every mask tool. Enter on an open trace is still claimed, or it would
       finish the submask and drop the strokes the user is in the middle of. */
    if (!objectBuildPending() || G::bareModifiers(event) != Qt::NoModifier) return false;
    return event->key() == Qt::Key_Escape || G::isEnterKey(event);
}

void ImageView::objectToolKey(const QKeyEvent *event)
{
    if (!objectToolWants(event) || event->isAutoRepeat()) return;
    if (event->key() == Qt::Key_Escape) cancelObjectStrokes();
    else                                buildObjectMask();     // no-op on an open trace
}

void ImageView::drawBrushMask(QPainter *painter, const QRectF &br, bool drawTint)
{
    brushEnsureBuffers();           // heal if the pixmap size changed since beginMaskEdit
    /* 1) Tint preview image over the photo (scene coords, scales with the image). Skipped when the
       whole-mask composite tint is already shown (drawTint=false): only the brush cursor is drawn. */
    const bool drawStrokes = isPaintingSky() ? maskPainting : drawTint;
    if (drawStrokes && !maskBrushPreview.isNull())
        maskDrawSpaceImage(painter, maskBrushPreview);
    /* 2) Brush-size cursor circle (viewport coords, scales with zoom, constant pen). */
    if (maskBrushCursorOn) {
        const double imgLong = maskNormLongEdgeItemPx();
        const double rImg = (qBound(0.0, maskBrushSize, 100.0) / 200.0) * imgLong;
        const QPointF cImg = pmItem->mapFromScene(mapToScene(maskBrushCursorVp));
        const QPointF cVp(maskBrushCursorVp);
        const double rVp = QLineF(cVp, mapFromScene(pmItem->mapToScene(cImg + QPointF(rImg, 0)))).length();
        painter->save();
        painter->resetTransform();
        painter->setRenderHint(QPainter::Antialiasing, true);
        painter->setBrush(Qt::NoBrush);
        /* Is the pending work REMOVING coverage? Two independent paths:
           - the erase stroke (Opt while painting), only when G::useBrushEraseStroke is
             on. maskBrushErase is latched at mouse-press, so on hover it still describes
             the PREVIOUS stroke -- predict it from the Opt key held right now (the same
             test the press uses).
           - the combine op: with the erase stroke retired (the shipping default), Opt
             means this submask SUBTRACTS from the mask (maskLegendOp 1, kept live by
             MW::syncPendingMaskOp), Shift+Opt INTERSECTS. Both take area away. */
        const bool eraseNow = maskStrokeInFlight()
                ? maskBrushErase
                : (maskOptWouldErase()
                   && (QGuiApplication::queryKeyboardModifiers() & Qt::AltModifier));
        /* Read the KEYS, not just maskLegendOp. The legend op is pinned to Add on the
           first submask (nothing to combine with) and only lands here when the veil
           rebuilds, so it cannot answer "is Opt down right now?" -- which is exactly what
           the cursor has to say. queryKeyboardModifiers() polls the real key state (the
           same call DevelopProperties::maskOpFromModifiers uses); maskLegendOp is still
           ORed in so a LATCHED subtract keeps the minus after the key is released. */
        const Qt::KeyboardModifiers mods = QGuiApplication::queryKeyboardModifiers();
        const bool altNow = (mods & Qt::AltModifier) && !eraseNow;
        /* A Refine Brush (painted as the Brush) names its MODE instead: Add +, Remove -
           (Subtract and Intersect both remove for it, so never the cross), Fix Edge no
           glyph. Read from refineBrushMode, not maskLegendOp: the legend is only pushed while
           the submask is pending, so a landed Remove showed a plus. */
        const bool refine = refineBrushMode >= 0;
        const bool intersectNow = !refine
            && ((altNow && (mods & Qt::ShiftModifier)) || maskLegendOp == 2);
        /* Only the Mode row sets a Refine Brush's mode -- no modifier does -- so its
           glyph reads the mode alone. */
        const bool subtractNow = isPaintingSky() ? eraseNow
            : refine ? (refineBrushMode == 1)
            : (!intersectNow && (eraseNow || altNow || maskLegendOp == 1));
        const bool noGlyph = refine && (refineBrushMode == 2 || refineBrushMode == 3);
        const QColor cur = eraseNow           ? QColor(255, 170, 170, 235)   // erase
                         : maskBrushAutoMask  ? QColor(150, 255, 150, 235)   // auto-mask
                                              : QColor(255, 255, 255, 235);
        /* Draw each ring twice: a dark halo underneath then the colored line on top, so the cursor
           stays visible on light AND dark images (the plain white line vanished on white). Mirrors
           the crop Level tool's halo idiom. */
        const bool dash = maskBrushAutoMask;
        auto ring = [&](double r, const QColor &c, double w, bool dashed) {
            QPen halo(QColor(0, 0, 0, 150));
            halo.setWidthF(w + 1.6);
            if (dashed) halo.setStyle(Qt::DashLine);
            painter->setPen(halo);
            painter->drawEllipse(cVp, r, r);
            QPen pen(c);
            pen.setWidthF(w);
            if (dashed) pen.setStyle(Qt::DashLine);
            painter->setPen(pen);
            painter->drawEllipse(cVp, r, r);
        };
        ring(rVp, cur, 1.4, dash);              // outer = brush SIZE (coverage 0 here)
        /* Lightroom-style: feather softens INWARD. The inner ring marks the half-coverage
           radius (MaskFalloff::Shape::h -- the same guide the Radial mask's dashed
           ellipse uses). Drawn only when feather > 0, else it coincides with the size. */
        if (maskFeather > 0.0)
            ring(rVp * MaskFalloff::shapeFor(maskFeather).h, cur, 1.4, dash);
        /* Centre glyph naming what the pending work will do: a plus (in the ring's
           color) when adding, a red minus when subtracting/erasing, a red cross when
           intersecting. Same dark-halo idiom as the rings. Skipped for a tiny brush,
           where the glyph would swamp the circle. */
        if (rVp >= 7.0 && !noGlyph) {
            const double arm = qBound(3.0, rVp * 0.25, 7.0);
            const QColor gc = (subtractNow || intersectNow) ? QColor(255, 80, 80, 245) : cur;
            const double d = arm * 0.72;        // cross arm (same visual size)
            const QLineF hLine(cVp - QPointF(arm, 0), cVp + QPointF(arm, 0));
            const QLineF vLine(cVp - QPointF(0, arm), cVp + QPointF(0, arm));
            const QLineF d1(cVp - QPointF(d, d), cVp + QPointF(d, d));
            const QLineF d2(cVp - QPointF(d, -d), cVp + QPointF(d, -d));
            auto glyph = [&](const QColor &c, double w) {
                QPen pen(c);
                pen.setWidthF(w);
                pen.setCapStyle(Qt::RoundCap);
                painter->setPen(pen);
                if (intersectNow)     { painter->drawLine(d1); painter->drawLine(d2); }
                else if (subtractNow) { painter->drawLine(hLine); }
                else                  { painter->drawLine(hLine); painter->drawLine(vLine); }
            };
            glyph(QColor(0, 0, 0, 150), 3.6);   // halo
            glyph(gc, 2.0);
        }
        painter->restore();
    }
}

/* ---- Content-range tools (Color Range / Luminance Range) ---- */

void ImageView::buildRangePreview()
{
    /* Rebuild the coverage tint from the shared display-referred RangeRef (built by MW from the
       developed base and registered by path -- the SAME map the render samples, so preview ==
       render). The RangeRef is in MASK space (the oriented frame the render samples), so the
       tint is built there too and mapped onto the photo by maskDrawSpaceImage. */
    maskRangePreview = QImage();
    if (currentImagePath.isEmpty() || !pmItem) return;
    auto ref = RangeMask::getRef(currentImagePath);
    if (!ref || !ref->valid()) return;
    const QSizeF fr = maskNormFrameSize();
    if (fr.width() <= 0 || fr.height() <= 0) return;

    const int cap = 1280;
    const double longE = std::max(fr.width(), fr.height());
    const double s = (longE > cap) ? cap / longE : 1.0;
    const int tw = std::max(1, int(fr.width()  * s));
    const int th = std::max(1, int(fr.height() * s));

    const QJsonObject o = QJsonDocument::fromJson(maskRangeParams.toUtf8()).object();
    const double lo = o.value("lo").toDouble(0.0), hi = o.value("hi").toDouble(1.0);
    const double hueLo = o.value("hueLo").toDouble(20.0), hueHi = o.value("hueHi").toDouble(20.0);
    const double satLo = o.value("satLo").toDouble(25.0) / 100.0;
    const double satHi = o.value("satHi").toDouble(25.0) / 100.0;
    std::vector<RangeMask::ColorSample> samples;
    const QJsonArray sa = o.value("samples").toArray();
    for (const QJsonValue &sv : sa) {
        const QJsonArray c = sv.toArray();
        if (c.size() < 3) continue;
        samples.push_back(RangeMask::toHueSat(float(c[0].toDouble()), float(c[1].toDouble()),
                                              float(c[2].toDouble())));
    }
    const QColor base = maskTintColor();
    const int R = base.red(), Gc = base.green(), B = base.blue();
    const double tint = 150.0 / 255.0;
    const bool lum = (maskTool == 4);

    QImage img(tw, th, QImage::Format_ARGB32);
    for (int y = 0; y < th; ++y) {
        QRgb *line = reinterpret_cast<QRgb*>(img.scanLine(y));
        const double ony = (y + 0.5) / th;
        for (int x = 0; x < tw; ++x) {
            const double onx = (x + 0.5) / tw;
            const float cov = lum
                ? RangeMask::lumCoverage(*ref, onx, ony, lo, hi, maskFeather, maskInverted)
                : RangeMask::colorCoverage(*ref, onx, ony, samples, hueLo, hueHi, satLo, satHi,
                                           maskFeather, maskInverted);
            line[x] = qRgba(R, Gc, B, int(cov * tint * 255.0 + 0.5));
        }
    }
    maskRangePreview = img;
}

void ImageView::rebuildContentPreview()
{
    /* All content masks tint the SAME maskRangePreview buffer; only the coverage source differs.
       Background shares the Subject saliency (inverted inside buildSubjectPreview). */
    /* Lighting's is made when it is painted: a drag moves it many times a second, mostly
       under MW's veil, where it is not seen. */
    if (maskIsLight()) { maskRangePreview = QImage(); return; }
    if      (maskIsSubject() || maskIsBackground()) buildSubjectPreview();
    else if (maskIsSky())                           buildSkyPreview();
    else if (maskIsDepth())                         buildDepthPreview();
    else                                            buildRangePreview();
}

void ImageView::buildSubjectPreview()
{
    /* Rebuild the coverage tint from the shared SubjectMask saliency map (built + registered by MW
       from the U^2-Net model -- the SAME map the render samples, so preview == render). Mirrors
       buildRangePreview: the ref is in mask space, so the tint is built there and mapped onto the
       photo by maskDrawSpaceImage. Background selects the INVERSE of
       the subject, so it XORs the user's invert flag (matches buildMaskBuffer's subjectBaseInvert). */
    maskRangePreview = QImage();
    if (currentImagePath.isEmpty() || !pmItem) return;
    auto ref = SubjectMask::getRef(currentImagePath);
    if (!ref || !ref->valid()) return;
    const bool invert = maskInverted ^ maskIsBackground();
    const auto fmap = SubjectMask::feathered(ref, float(maskFeather));   // same as render
    const QSizeF fr = maskNormFrameSize();
    if (fr.width() <= 0 || fr.height() <= 0) return;

    const int cap = 1280;
    const double longE = std::max(fr.width(), fr.height());
    const double s = (longE > cap) ? cap / longE : 1.0;
    const int tw = std::max(1, int(fr.width()  * s));
    const int th = std::max(1, int(fr.height() * s));

    const QColor base = maskTintColor();
    const int R = base.red(), Gc = base.green(), B = base.blue();
    const double tint = 150.0 / 255.0;

    QImage img(tw, th, QImage::Format_ARGB32);
    for (int y = 0; y < th; ++y) {
        QRgb *line = reinterpret_cast<QRgb*>(img.scanLine(y));
        const double ony = (y + 0.5) / th;
        for (int x = 0; x < tw; ++x) {
            const double onx = (x + 0.5) / tw;
            const float cov = SubjectMask::coverage(*ref, fmap.get(), onx, ony, invert);
            line[x] = qRgba(R, Gc, B, int(cov * tint * 255.0 + 0.5));
        }
    }
    maskRangePreview = img;
}

void ImageView::buildSkyPreview()
{
    /* Sky twin of buildSubjectPreview: tint from the shared SkyMask alpha (built + registered by
       MW::ensureSkyMask -- the SAME map the render samples, so preview == render). */
    maskRangePreview = QImage();
    if (currentImagePath.isEmpty() || !pmItem) return;
    auto ref = SkyMask::getRef(currentImagePath);
    if (!ref || !ref->valid()) return;
    const auto fmap = SkyMask::feathered(ref, float(maskFeather));       // same as render
    const QSizeF fr = maskNormFrameSize();
    if (fr.width() <= 0 || fr.height() <= 0) return;

    const int cap = 1280;
    const double longE = std::max(fr.width(), fr.height());
    const double s = (longE > cap) ? cap / longE : 1.0;
    const int tw = std::max(1, int(fr.width()  * s));
    const int th = std::max(1, int(fr.height() * s));

    const QColor base = maskTintColor();
    const int R = base.red(), Gc = base.green(), B = base.blue();
    const double tint = 150.0 / 255.0;

    QImage img(tw, th, QImage::Format_ARGB32);
    for (int y = 0; y < th; ++y) {
        QRgb *line = reinterpret_cast<QRgb*>(img.scanLine(y));
        const double ony = (y + 0.5) / th;
        for (int x = 0; x < tw; ++x) {
            const double onx = (x + 0.5) / tw;
            const float cov = SkyMask::coverage(*ref, fmap.get(), onx, ony, maskInverted);
            line[x] = qRgba(R, Gc, B, int(cov * tint * 255.0 + 0.5));
        }
    }
    maskRangePreview = img;
}

void ImageView::buildDepthPreview()
{
    /* Depth Range tint: band [lo,hi] over the shared DepthMask field (built + registered
       by MW from depth_anything.onnx). Like buildRangePreview but the value is depth, not
       luminance; lo/hi come from the Near/Far sliders via maskRangeParams. */
    maskRangePreview = QImage();
    if (currentImagePath.isEmpty() || !pmItem) return;
    auto ref = DepthMask::getRef(currentImagePath);
    if (!ref || !ref->valid()) return;
    const QSizeF fr = maskNormFrameSize();
    if (fr.width() <= 0 || fr.height() <= 0) return;

    const int cap = 1280;
    const double longE = std::max(fr.width(), fr.height());
    const double s = (longE > cap) ? cap / longE : 1.0;
    const int tw = std::max(1, int(fr.width()  * s));
    const int th = std::max(1, int(fr.height() * s));

    const QJsonObject o = QJsonDocument::fromJson(maskRangeParams.toUtf8()).object();
    const double lo = o.value("lo").toDouble(0.0), hi = o.value("hi").toDouble(0.5);
    const QColor base = maskTintColor();
    const int R = base.red(), Gc = base.green(), B = base.blue();
    const double tint = 150.0 / 255.0;

    QImage img(tw, th, QImage::Format_ARGB32);
    for (int y = 0; y < th; ++y) {
        QRgb *line = reinterpret_cast<QRgb*>(img.scanLine(y));
        const double ony = (y + 0.5) / th;
        for (int x = 0; x < tw; ++x) {
            const double onx = (x + 0.5) / tw;
            const float cov = DepthMask::coverage(*ref, onx, ony, lo, hi, maskFeather, maskInverted);
            line[x] = qRgba(R, Gc, B, int(cov * tint * 255.0 + 0.5));
        }
    }
    maskRangePreview = img;
}

void ImageView::buildLightPreview()
{
    /* Lighting tint: the shared map of surface directions (built + registered by
       MW::ensureLightMask) under this light, with the render's own LightMask::coverage. */
    maskRangePreview = QImage();
    if (currentImagePath.isEmpty() || !pmItem) return;
    const auto ref = LightMask::getRef(currentImagePath);
    if (!ref || !ref->valid()) return;
    const QSizeF fr = maskNormFrameSize();
    if (fr.width() <= 0 || fr.height() <= 0) return;

    const double longE = std::max(fr.width(), fr.height());
    const double s = std::min(1.0, 1024.0 / longE);             // the map has no more in it
    const int tw = std::max(1, int(fr.width()  * s));
    const int th = std::max(1, int(fr.height() * s));

    const LightMask::Light light = LightMask::fromJson(maskRangeParams, maskFeather);
    const auto shadows = LightShadow::mapFor(ref, light);
    const QColor base = maskTintColor();
    const int R = base.red(), Gc = base.green(), B = base.blue();

    QImage img(tw, th, QImage::Format_ARGB32);
    for (int y = 0; y < th; ++y) {
        QRgb *line = reinterpret_cast<QRgb*>(img.scanLine(y));
        const double ony = (y + 0.5) / th;
        for (int x = 0; x < tw; ++x) {
            const float cov = LightMask::coverage(*ref, light, (x + 0.5) / tw, ony,
                                                  maskInverted, shadows.get());
            line[x] = qRgba(R, Gc, B, int(cov * 150.0f + 0.5f));
        }
    }
    maskRangePreview = img;
}

void ImageView::rangeSwatchRects(QVector<QRectF> &out) const
{
    /* A row of color swatches along the bottom-left of the viewport (constant on-screen size). */
    out.clear();
    if (maskTool != 3) return;
    const QJsonArray sa = QJsonDocument::fromJson(maskRangeParams.toUtf8())
                              .object().value("samples").toArray();
    const double sz = 22, gap = 6, x0 = 12, y0 = viewport()->height() - sz - 12;
    for (int k = 0; k < sa.size(); ++k)
        out.append(QRectF(x0 + k * (sz + gap), y0, sz, sz));
}

void ImageView::rangeSampleAt(QPoint vp, bool add)
{
    /* Eyedropper: read the display-referred color under the cursor from the RangeRef and store it
       as a sample. add=false replaces the set (plain click), add=true appends (shift-click). The
       updated paramsJson goes back to the dock via the existing geometry handshake. */
    if (maskTool != 3 || currentImagePath.isEmpty() || !pmItem) return;
    auto ref = RangeMask::getRef(currentImagePath);
    if (!ref || !ref->valid()) return;
    const QPointF n = maskViewportToNorm(vp);
    if (n.x() < 0.0 || n.x() > 1.0 || n.y() < 0.0 || n.y() > 1.0) return;
    float r, g, b; RangeMask::sampleRGB(*ref, n.x(), n.y(), r, g, b);

    QJsonObject o = QJsonDocument::fromJson(maskRangeParams.toUtf8()).object();
    QJsonArray sa = add ? o.value("samples").toArray() : QJsonArray();
    QJsonArray c; c.append(r); c.append(g); c.append(b);
    sa.append(c);
    o["samples"] = sa;
    maskRangeParams = QString::fromUtf8(QJsonDocument(o).toJson(QJsonDocument::Compact));
    buildRangePreview();
    viewport()->update();
    emit maskGeometryChanged(maskRangeParams);      // dock persists the samples + re-composites
}

void ImageView::drawRangeMask(QPainter *painter, const QRectF &br, bool drawTint)
{
    /* 1) Coverage tint over the photo (scene coords, scales with the image). Skipped when the
       whole-mask composite tint is already shown (drawTint=false): only the swatches are drawn. */
    /* heal if the ref arrived after beginMaskEdit */
    if (drawTint && maskRangePreview.isNull()) {
        if (maskIsLight()) buildLightPreview();
        else rebuildContentPreview();
    }
    if (drawTint && !maskRangePreview.isNull()) maskDrawSpaceImage(painter, maskRangePreview);
    /* 2) Color Range: the sampled-color swatches (viewport coords). Click a swatch to remove it. */
    if (maskTool == 3) {
        QVector<QRectF> rects;
        rangeSwatchRects(rects);
        const QJsonArray sa = QJsonDocument::fromJson(maskRangeParams.toUtf8())
                                  .object().value("samples").toArray();
        painter->save();
        painter->resetTransform();
        for (int k = 0; k < rects.size() && k < sa.size(); ++k) {
            const QJsonArray c = sa[k].toArray();
            if (c.size() < 3) continue;
            const QColor sw(int(c[0].toDouble()*255), int(c[1].toDouble()*255), int(c[2].toDouble()*255));
            painter->setPen(QPen(QColor(0, 0, 0, 190), 1.0));
            painter->setBrush(sw);
            painter->drawRect(rects[k]);
            painter->setPen(QPen(QColor(255, 255, 255, 210), 1.2));   // little x = removable
            const QRectF r = rects[k].adjusted(4, 4, -4, -4);
            painter->drawLine(r.topLeft(), r.bottomRight());
            painter->drawLine(r.topRight(), r.bottomLeft());
        }
        painter->restore();
    }
}

void ImageView::clear()
{
    if (G::isLogger) G::log("ImageView::clear");
    infoText = "";
    infoOverlay->setText("");
    QPixmap nullPm;
    pmItem->setPixmap(nullPm);
    pmItem->setVisible(false);
    const LoupeShown::Kind before = loupeShown.state();
    loupeShown.clear();
    placeholderChipCheck(before);
    shownFrame = ShownFrame::None;
}

void ImageView::noJpgAvailable()
{
    if (G::isLogger) G::log("ImageView::noJpgAvailable");
    pmItem->setVisible(false);
    infoOverlay->setText("");
}

void ImageView::scale(bool isNewImage)
{
/*
    Scales the pixmap to zoom.  Panning is automatically to the cursor position
    because setTransformationAnchor(QGraphicsView::AnchorUnderMouse).

    ● The scroll percentage is stored so it can be matched in the next image if it
      is zoomed.
    ● Flags are set for the zoom condition.
    ● The cursor to set to pointer if not zoomed and hand if zoomed.
    ● The pick icon and shooting info text are relocated as necessary.
    ● The app status is updated.
    ● The zoom amount is updated in ZoomDlg if it is open.

    If isSlideshow then hide mouse cursor unless is moves.
*/

    if (G::isLogger) G::log("ImageView::scale");

    // /*
    if (isFit || G::isSlideShow) {
        // 1. Initial fit calculation
        fitInView(pmItem, Qt::KeepAspectRatio);
        zoom = viewportTransform().m11() * G::actDevicePixelRatio;

        /* 2. Constraint: do not exceed 100% (G::actDevicePixelRatio) unless View > Zoom >
              Limit fit to 100% is off, when fit fills the view however small the image. */
        if (limitFit100Pct && zoom > 1.0) {
            zoom = 1.0;
            transform.reset();
            // High DPI 100% is 1.0 / actDevicePixelRatio
            double highDpiZoom = 1.0 / G::actDevicePixelRatio;
            transform.scale(highDpiZoom, highDpiZoom);
            setTransform(transform);

            // Center the image manually since fitInView is overridden
            centerOn(pmItem);
        }
    }
    else {
        // Manual zoom mode
        transform.reset();
        double highDpiZoom = zoom / G::actDevicePixelRatio;
        transform.scale(highDpiZoom, highDpiZoom);
        setTransform(transform);
    }

    emit zoomChange(zoom, "ImageView::scale");

    // The rest of your functional logic remains identical
    isScrollable = (zoom > zoomFit);
    if (isScrollable) scrollPct = getScrollPct();

    /* Keep a pending Develop capture in step with a user zoom on the interim preview. */
    refreshDevelopCapture();

    // Maintain predictive focus and panning logic
    int i = dm->currentSfRow;
    float x = dm->sf->index(i, G::FocusXColumn).data().toFloat();
    float y = dm->sf->index(i, G::FocusYColumn).data().toFloat();

    if (x >= 0 && y >= 0 && isScrollable && panToFocus && isNewImage) {
        panTo(x, y);
    }

    // Update cursor and overlays
    if (!G::isSlideShow) {
        if (isScrollable) setCursor(Qt::OpenHandCursor);
        else setCursor(isFit ? Qt::ArrowCursor : Qt::PointingHandCursor);
    }

    placeClassificationBadge();
    setShootingInfo(infoText);
    emit updateStatus(true, "", "ImageView::scale");

    /* User zoom while cropping: the crop tool doesn't drive zoom, but the on-screen frame must
       follow the same image content, so re-derive it from cropN. */
    if (cropActive()) { cropSyncFrameFromN(); viewport()->update(); }
    //*/
}

bool ImageView::sceneBiggerThanView()
{
    if (G::isLogger) G::log("ImageView::sceneBiggerThanView");
    QPoint pTL = mapFromScene(0, 0);
    QPoint pBR = mapFromScene(scene->width(), scene->height());
    int sceneViewWidth = pBR.x() - pTL.x();
    int sceneViewHeight = pBR.y() - pTL.y();
    if (sceneViewWidth > rect().width() || sceneViewHeight > rect().height())
        return true;
    else
        return false;
}

qreal ImageView::getFitScaleFactor(QRectF container, QRectF content)
{
    if (G::isLogger) G::log("ImageView::getFitScaleFactor");
//    qDebug() << "ImageView::getFitScaleFactor" << container << content;
    qreal hScale = static_cast<qreal>(container.width() - 2) / content.width() * G::actDevicePixelRatio;
    qreal vScale = static_cast<qreal>(container.height() - 2) / content.height() * G::actDevicePixelRatio;
    return (hScale < vScale) ? hScale : vScale;
}

void ImageView::setScrollBars(QPointF scrollPct)
{
    if (G::isLogger) G::log("ImageView::setScrollBars");
    getScrollBarStatus();
    scrl.hVal = scrl.hMin + scrollPct.x() * (scrl.hMax - scrl.hMin);
    scrl.vVal = scrl.vMin + scrollPct.y() * (scrl.vMax - scrl.vMin);
    horizontalScrollBar()->setValue(scrl.hVal);
    verticalScrollBar()->setValue(scrl.vVal);
}

void ImageView::getScrollBarStatus()
{
    if (G::isLogger) G::log("ImageView::getScrollBarStatus");
    scrl.hMin = horizontalScrollBar()->minimum();
    scrl.hMax = horizontalScrollBar()->maximum();
    scrl.hVal = horizontalScrollBar()->value();
    scrl.hPct = qreal(scrl.hVal - scrl.hMin) / (scrl.hMax - scrl.hMin);
    scrl.vMin = verticalScrollBar()->minimum();
    scrl.vMax = verticalScrollBar()->maximum();
    scrl.vVal = verticalScrollBar()->value();
    scrl.vPct = qreal(scrl.vVal - scrl.vMin) / (scrl.vMax - scrl.vMin);
    /*
    qDebug() << "ImageView::getScrollBarStatus"
             << "scrl.hMin =" << scrl.hMin
             << "scrl.hMax =" << scrl.hMax
             << "scrl.hVal =" << scrl.hVal
             << "scrl.vMin =" << scrl.vMin
             << "scrl.vMax =" << scrl.vMax
             << "scrl.vVal =" << scrl.vVal
             << "scrl.hPct =" << scrl.hPct
             << "scrl.vPct =" << scrl.vPct
                ;
//      */
}

QPointF ImageView::getScrollPct()
{
/*
   The view center is defined by the scrollbar values. The value is converted to a
   percentage to be used to match position in the next image if zoomed.
*/
    if (G::isLogger) G::log("ImageView::getScrollPct");
    getScrollBarStatus();
    return QPointF(scrl.hPct, scrl.vPct);
}

void ImageView::setClassificationBadgeImageDiam(int d)
{
    if (G::isLogger) G::log("ImageView::setClassificationBadgeImageDiam");
    classificationBadgeDiam = d;
    placeClassificationBadge();
}

void ImageView::placeClassificationBadge()
{
/*
    The bright green thumbsUp pixmap shows the pick status for the current image.
    This function locates the pixmap in the bottom corner of the image label as the
    image is resized and zoomed, adjusting for the aspect ratio of the image and
    size.  NOT IN USE.
*/
    if (G::isLogger) G::log("ImageView::placeClassificationBadge");

    classificationLabel->setDiameter(0);  // hide, not being used
    return; // not used

    QPoint sceneBottomRight = mapFromScene(sceneRect().bottomRight());

    int x, y = 0;                       // bottom right coordinates of visible image

    // if the image view is not as wide as the window
    if (sceneBottomRight.x() < rect().width())
        x = sceneBottomRight.x();
    else
        x = rect().width();
\
    // if the image view is not as high as the window
    if (sceneBottomRight.y() < rect().height())
        y = sceneBottomRight.y();
    else
        y = rect().height();

    int o = 5;                          // offset margin from edge
    int d = classificationBadgeDiam;    // diameter of the classification label
    classificationLabel->setDiameter(d);
    classificationLabel->move(x - d - o, y - d - o);
}

void ImageView::setBullseyeVisible(bool isVisible)
{
    // bullseye->setVisible(isVisible);
}

void ImageView::placeTarget(float x, float y)
{
    if (G::isLogger) G::log("ImageView::placeTarget");

    if (x >= 0 && y >= 0) {
        // qDebug() << "bullseye" << bullseye->size();
        // Get the scene rectangle
        QRectF sceneRect = this->sceneRect();

        // Calculate the scene coordinates
        QPointF scenePos(sceneRect.left() + x * sceneRect.width(),
                         sceneRect.top() + y * sceneRect.height());

        // Map the scene coordinates to the view (widget) coordinates
        QPoint viewPos = mapFromScene(scenePos);

        // Move the QLabel so its center is at viewPos
        QSize labelSize = bullseye->size();
        QPoint topLeft(viewPos.x() - labelSize.width() / 2,
                       viewPos.y() - labelSize.height() / 2);

        bullseye->move(topLeft);
        bullseye->setVisible(true);
    }
    else bullseye->setVisible(false);
}

void ImageView::showRubber(QRect r)
{
    rubberBand->setGeometry(r);
    rubberBand->show();
}

void ImageView::activateRubberBand()
{
    if (G::isLogger) G::log("ImageView::activateRubberBand");
    isRubberBand = true;
    setCursor(Qt::CrossCursor);
    QString msg = "Rubberband activated.  Make a selection in the ImageView.\n"
                  "Press Esc to quit rubberbanding.";
    G::popup->showPopup(msg, 2000);
}

void ImageView::quitRubberBand()
{
    if (G::isLogger) G::log("ImageView::quitRubberBand");
    isRubberBand = false;
    setCursor(Qt::ArrowCursor);
}

void ImageView::resizeEvent(QResizeEvent *event)
{
/*
   Manage behavior when window resizes.

    ● if image zoom is not zoomFit then no change
    ● if zoomFit then recalc and maintain
    ● if zoomed and resize to view entire image then engage zoomFit
    ● if view larger than image and resize to clip image then engage zoomFit.
    ● move and size pick icon and shooting info as necessary
    ● show predictive focus change
*/
    if (G::isLogger) G::log("ImageView::resizeEvent");

    // Do not process resize events during initial application startup
    if (G::isInitializing) return;

    // Call the base class implementation
    QGraphicsView::resizeEvent(event);

    // Recalculate the factor required to fit the image in the new window size
    zoomFit = getFitScaleFactor(rect(), scene->itemsBoundingRect());

    if (isFit) {
        // Optimized scaling: Automatically fits and centers the image
        fitInView(pmItem, Qt::KeepAspectRatio);

        // Synchronize the zoom member with the new viewport scale
        zoom = viewportTransform().m11();

        // Apply secondary logic (status updates, badges)
        scale();
    } else {
        // If not in Fit mode, we still need to update the prediction overlays
        bool adjustCenter = true;
        bool refresh = true;
        showNormalizedViewport(adjustCenter, refresh, "ImageView::resizeEvent");
    }

    // Maintain UI element positions relative to the new window boundaries
    placeClassificationBadge();
    setShootingInfo(infoText);

    // Keep the crop frame on the same image content after a window resize.
    if (cropActive()) { cropSyncFrameFromN(); viewport()->update(); }




//     if (G::isLogger) G::log("ImageView::resizeEvent");
//     /*
//     qDebug() << "ImageView::resizeEvent"
//              << "G::isInitializing =" << G::isInitializing
//              << "G::isLinearLoadDone =" << G::isLinearLoadDone
//              << "isFirstImageNewInstance =" << isFirstImageNewInstance;
//     //    */
//     if (G::isInitializing) return;
//     QGraphicsView::resizeEvent(event);
//     zoomFit = getFitScaleFactor(rect(), scene->itemsBoundingRect());
// //    zoomFit = getFitScaleFactor(rect(), pmItem->boundingRect());
//     if (isFit) {
//         setFitZoom();
//         scale();
//     }
//     placeClassificationBadge();
//     setShootingInfo(infoText);
//     showPredictedFocus();
}

QSize ImageView::viewportInScene()
{
/*
    Called by IconView::zoomCursor to draw the outline of the size of the viewport
    relative to the scene as the cursor while hovering on the thumbView.
*/
    QString srcFun = "ImageView::viewportInScene";
    int imW = pmItem->boundingRect().width();
    int imH = pmItem->boundingRect().height();
    QPolygonF p = mapToScene(viewport()->rect());
    /* QGraphicsView::mapToScene returns an EMPTY polygon for an invalid rect, and a
       hidden or not-yet-laid-out ImageView has a 0x0 viewport (QRect(0,0,0,0) is not
       "valid"). p.at(0) then trips QList's index assert and aborts the app -- reached
       from IconView::zoomCursor on a thumbnail hover. Report a null size instead and
       let the caller skip the zoom cursor. */
    if (p.size() < 4) return QSize();
    qreal x1 = p.at(0).x();
    qreal y1 = p.at(0).y();
    qreal x2 = p.at(2).x();
    qreal y2 = p.at(2).y();
    qreal w = x2 - x1;
    qreal h = y2 - y1;
    return QSize(w, h);
}

void ImageView::showNormalizedViewport(bool adjustCenter, bool refresh, QString src)
{
/*
    Not being used.

    Sends the normalized coordinates for viewport in scene to IconView delegate,
    where they can be used to draw the viewport border inside the thumbnail. Can
    crash if the preceding image was a video.

    Documentation: see FOCUS PREDICTOR in notes/Documentation.txt

*/
    return;
    QString srcFun = "ImageView::showNormalizedViewport";
    qDebug().noquote()
    << srcFun.leftJustified(40)
    << "sfRow =" << dm->currentSfRow
    << "src =" << src
    ;

    if (zoom <= zoomFit) {
        // /*
        qDebug().noquote()
             << srcFun.leftJustified(40)
             << "sfRow =" << dm->currentSfRow
             << "zoom <= zoomFit (no action req'd)"
             << "src =" << src
            ; //*/
        emit showLoupeRect(false);
        return;
    }

    static QSizeF prevVpSizeN = QSizeF();
    static QPointF prevVpCntrN = QPointF();

    // datamodel width/height unreliable (aspect ratio issue or missing)
    int imW = pmItem->boundingRect().width();
    int imH = pmItem->boundingRect().height();
    QRect vpRect = viewport()->rect();

    // generate normalized coordinates for viewport in scene
    QPolygonF p = mapToScene(viewport()->rect());
    qreal x1 = p.at(0).x() / imW;
    qreal y1 = p.at(0).y() / imH;
    qreal x2 = p.at(2).x() / imW;
    qreal y2 = p.at(2).y() / imH;
    qreal w = x2 - x1;
    qreal h = y2 - y1;

    QSizeF vpSizeN = QSizeF(w, h);
    qreal vpA = static_cast<qreal>(vpRect.width()) / vpRect.height();
    if (adjustCenter)
        vpCntrN = QPointF(x1 + w/2, y1 + h/2);
    else
        panTo(vpCntrN.x(), vpCntrN.y());

    // if repeat then return
    if (vpSizeN == prevVpSizeN && vpCntrN == prevVpCntrN) {
        qDebug().noquote()
            << srcFun.leftJustified(40)
            << "sfRow =" << dm->currentSfRow
            << "vpSizeN =" << prevVpSizeN
            << "vpSizeN =" << vpCntrN
            << "REPEAT: DO NOT SIGNAL";
            ;
        return;
    }

    // /*
    qDebug().noquote()
             << srcFun.leftJustified(40)
             << "sfRow =" << dm->currentSfRow
             << "imW =" << imW
             << "imH =" << imH
             << "vpSizeN =" << vpSizeN
             << "vpCntrN =" << vpCntrN
             << "vpA =" << vpA
             << "src =" << src
             << "refresh =" << refresh
        ;//*/

    emit loupeRect(vpSizeN, vpA, vpCntrN, refresh);

    prevVpSizeN = vpSizeN;
    prevVpCntrN = vpCntrN;

}

void ImageView::predictPanToFocus()
{
/*
    Documentation: see FOCUS PREDICTOR in documentation.txt
*/
    if (G::isLogger) G::log("ImageView::focusPrediction");

    focusPrediction = focusPredictor->predict(pmItem->pixmap().toImage());
    panTo(focusPrediction.x(), focusPrediction.y());
}

QPointF ImageView::predictFocus(const QImage &image)
{
/*
    The focus prediction for any image, not just the one in the loupe. Used by
    CompareImages to pan the other compare views to their own focus points.
*/
    if (G::isLogger) G::log("ImageView::predictFocus");
    return focusPredictor->predict(image);
}

void ImageView::panTo(float xPct, float yPct)
{
/*
   When the image is zoomed and a thumbnail is mouse clicked the position within the thumb is
   passed here as the percent of the width and height. The zoom amount is maintained and the
   main image is panned to the same location as on the thumb. This makes it quick to check
   eyes and other details in many images.
*/
    QString srcFun = "ImageView::thumbClick";
    if (G::isLogger) G::log("ImageView::thumbClick");
    // qDebug().noquote() << srcFun.leftJustified(40);
    if (zoom > zoomFit) {
        centerOn(QPointF(xPct * sceneRect().width(), yPct * sceneRect().height()));
        /* Develop: the click lands after the navigation captured the outgoing view, so
           the new pan must become what the developed image restores. */
        refreshDevelopCapture();
    }
}

qreal ImageView::getZoom()
{
    // use view center to make sure inside scene item
    if (G::isLogger) G::log("ImageView::thumbClick");
    qreal x1 = mapToScene(rect().center()).x();
    qreal x2 = mapToScene(rect().center() + QPoint(1, 0)).x();
    qreal calcZoom = 1.0 / (x2 - x1);
    /*
    qDebug() << G::t.restart() << "\t" << "getZoom():   zoom =" << zoom
             << "x1 =" << x1 << "x2 =" << x2
             << "calc zoom =" << calcZoom;
    //*/
    return calcZoom;
}

void ImageView::updateToggleZoom(qreal toggleZoomValue)
{
/*
    Slot for signal from update zoom dialog to set the amount to zoom when user
    clicks on the unzoomed image.
*/
    if (G::isLogger) G::log("ImageView::updateToggleZoom");
    toggleZoom = toggleZoomValue;
}

void ImageView::refresh()
{
    if (G::isLogger) G::log("ImageView::refresh");
    setFitZoom();
    scale();
}

void ImageView::zoomIn()
{
    if (G::isLogger) G::log("ImageView::zoomIn");
    /*
    double highDpiZoom = zoom / G::actDevicePixelRatio;
    QPoint pTL = mapFromScene(0, 0);
    QPoint pBR = mapFromScene(scene->width(), scene->height());
    QPointF vCtr = mapToScene(rect().center());
    int sceneViewWidth = pBR.x() - pTL.x();
    int sceneViewHeight = pBR.y() - pTL.y();
    scrl.hMin = horizontalScrollBar()->minimum();
    scrl.hMax = horizontalScrollBar()->maximum();
    scrl.hVal = horizontalScrollBar()->value();
    scrl.hPct = qreal(scrl.hVal - scrl.hMin) / (scrl.hMax - scrl.hMin);
    scrl.vMin = verticalScrollBar()->minimum();
    scrl.vMax = verticalScrollBar()->maximum();
    scrl.vVal = verticalScrollBar()->value();
    scrl.vPct = qreal(scrl.vVal - scrl.vMin) / (scrl.vMax - scrl.vMin);
    qDebug() << "ImageView::zoomIn"
             << "\n  zoom           =" << zoom
             << "\n  highDpiZoom    =" << highDpiZoom
             << "\n  zoomFit        =" << zoomFit
             << "\n  pTL            =" << pTL
             << "\n  pBR            =" << pBR
             << "\n  rect()         =" << rect()
             << "\n  vCtr           =" << vCtr
             << "\n  sceneRect()    =" << sceneRect()
             << "\n  sceneViewW     =" << sceneViewWidth
             << "\n  sceneViewH     =" << sceneViewHeight
             << "\n  scrl.hMin      =" << scrl.hMin
             << "\n  scrl.hMax      =" << scrl.hMax
             << "\n  scrl.hVal      =" << scrl.hVal
             << "\n  scrl.vMin      =" << scrl.vMin
             << "\n  scrl.vMax      =" << scrl.vMax
             << "\n  scrl.vVal      =" << scrl.vVal
             << "\n  scrl.hPct      =" << scrl.hPct
             << "\n  scrl.vPct      =" << scrl.vPct
                ;
                //*/

    QPointF vCtr = mapToScene(rect().center());
    zoom *= (1.0 + zoomInc);
    zoom = zoom > zoomMax ? zoomMax: zoom;
    isFit = false;
    scale();
    if (zoom > zoomFit) {
        centerOn(vCtr);
    }
}

void ImageView::zoomOut()
{
    if (G::isLogger) G::log("ImageView::zoomOut");
    QPointF vCtr = mapToScene(rect().center());
    zoom *= (1.0 - zoomInc);
    zoom = zoom < zoomMin ? zoomMin : zoom;
    isFit = false;
    scale();
    if (zoom > zoomFit) {
        centerOn(vCtr);
    }
}

void ImageView::zoomToFit()
{
    if (G::isLogger) G::log("ImageView::zoomToFit");
    zoom = zoomFit;
    scale();
}

void ImageView::zoomTo(qreal zoomTo)
{
/*
    Called from ZoomDlg when the zoom is changed. From here the message is passed
    on to ImageView::scale(), which in turn makes the proper scale change.
*/
    if (G::isLogger) G::log("ImageView::zoomTo");
    zoom = zoomTo;
    isFit = false;
    scale();
}

void ImageView::resetFitZoom()
{
    if (G::isLogger) G::log("ImageView::resetFitZoom");
    setSceneRect(scene->itemsBoundingRect());
    /*
    qDebug() << "ImageView::resetFitZoom"
             << "rect() =" << rect()
             << "sceneRect() =" << sceneRect()
             << "scene->itemsBoundingRect() =" << scene->itemsBoundingRect();
//    */
    zoomFit = getFitScaleFactor(rect(), scene->itemsBoundingRect());
    zoom = zoomFit;
    if (limitFit100Pct  && zoom > toggleZoom) zoom = toggleZoom;
    scale();
}

void ImageView::setFitZoom()
{
    if (G::isLogger) G::log("ImageView::setFitZoom");
    zoom = zoomFit;
    if (limitFit100Pct && zoom > toggleZoom) zoom = toggleZoom;
}

void ImageView::zoomToggle()
{
/*
    Alternate between zoom-to-fit and another zoom value (typically 100% to check
    detail).  The other zoom value (toggleZoom) can be assigned in ZoomDlg and
    defaults to 1.0
*/
    if (G::isLogger) G::log("ImageView::zoomToggle");
    QString srcFun = "ImageView::zoomToggle";
    // qDebug().noquote() << srcFun.leftJustified(40);

    /* With the fit limit off a small image fits above toggleZoom; toggling then goes
       down to toggleZoom, so only a limited fit can already be there. */
    if (isFit && limitFit100Pct && zoomFit >= toggleZoom) {
        QString toggleZoomPct = QString::number(toggleZoom * 100) + "%";
        G::popup->showPopup("Already at " + toggleZoomPct, 1000);
        isLocalMouseClick = false;
        return;
    }

    isFit = !isFit;
    isFit ? zoom = zoomFit : zoom = toggleZoom;
    scale();

    if (panToFocus && !isLocalMouseClick) {
        predictPanToFocus();
    }
    isLocalMouseClick = false;
}

void ImageView::rotateImage(int degrees)
{
/*
    This is called from MW::setRotation and rotates the image currently shown in loupe view.
    Loupe view is a QGraphicsView of the QGraphicsScene scene. The scene contains one
    QGraphicsItem pmItem, which in turn, contains the pixmap. When the pixmap is rotated the
    scene bounding rectangle must be adjusted and the zoom factor to fit recalculated.
    Finally, scale() is called to fit the image if the image was not zoomed.

    The initial image rotation, based on the image metadata orientation, is done in either
    ImageDecoder, Pixmap or Thumb, depending on where the load image is called from.
*/
    if (G::isLogger) G::log("ImageView::rotateImage");
    //qDebug() << "ImageView::rotateImage degrees =" << degrees;

    // extract pixmap, rotate and reset to pmItem
    QPixmap pm = pmItem->pixmap();
    QTransform trans;
    trans.rotate(degrees);
    pmItem->setPixmap(pm.transformed(trans, Qt::SmoothTransformation));

    /* What the mask tools made from the photo as it was. A quarter turn changes the frame's
       size, which setDevelopGeometry sees; half a turn, or a square photo, does not. */
    maskGuide.reset();
    maskRangePreview = QImage();
    maskBrushW = maskBrushH = 0;

    // reset the scene
    setSceneRect(scene->itemsBoundingRect());

    // recalc zoomFit factor
    zoomFit = getFitScaleFactor(rect(), pmItem->boundingRect());

    // if in isFit mode then zoom accordingly
    if (isFit) {
        zoom = zoomFit;
        scale();
    }

    // Invalidate the IconViewDelegate cache for this specific image
    if (thumbView) {
        // You'll need to call the clear method on the delegate
        thumbView->iconViewDelegate->clearCacheItem(dm->currentKey);
        // Then tell the view to redraw that specific thumb
        thumbView->refreshIcon(dm->currentSfIdx, "ImageView::rotateImage");
    }
}

void ImageView::rotateByExifRotation(QImage &image, QString &imageFullPath)
{
    // not being used

    if (G::isLogger) G::log("ImageView::rotateByExifRotation", imageFullPath);
    qDebug() << "ImageView::rotateByExifRotation" << imageFullPath;

    QTransform trans;
    int dmRow = dm->rowFromKey(imageFullPath);
    if (dmRow == -1) return;
    int orientation = dm->index(dmRow, G::OrientationColumn).data().toInt();

    switch (orientation) {
        case 2:
            image = image.flipped(Qt::Horizontal);
            break;
        case 3:
            trans.rotate(180);
            image = image.transformed(trans, Qt::SmoothTransformation);
            break;
        case 4:
            image = image.flipped(Qt::Vertical);
            break;
        case 5:
            trans.rotate(90);
            image = image.transformed(trans, Qt::SmoothTransformation);
            image = image.flipped(Qt::Horizontal);
            break;
        case 6:
            trans.rotate(90);
            image = image.transformed(trans, Qt::SmoothTransformation);
            break;
        case 7:
            trans.rotate(90);
            image = image.transformed(trans, Qt::SmoothTransformation);
            image = image.flipped(Qt::Vertical);
            break;
        case 8:
            trans.rotate(270);
            image = image.transformed(trans, Qt::SmoothTransformation);
            break;
    }
}

void ImageView::sceneGeometry(QPoint &sceneOrigin, QRectF &scene_Rect, QRect &cwRect)
{
/*
    Return the top left corner of the image showing in the central widget in percent.
    This is used to determine the zoomCursor aspect in ThumbView.
*/
    if (G::isLogger) G::log("ImageView::sceneGeometry");
    sceneOrigin = mapFromScene(0.0, 0.0);
    scene_Rect = sceneRect();
    cwRect = rect();
    qDebug() << "sceneOrigin =" << sceneOrigin
             << "sceneBottomRight =" << mapFromScene(sceneRect().bottomRight())
             << "scene_rect =" << scene_Rect
             << "cwRect =" << cwRect;
}

QPoint ImageView::scene2CW(QPointF pctPt)
{
    QPoint origin = mapFromScene(0.0, 0.0);
    QPoint bottomRight = mapFromScene(sceneRect().bottomRight());
    int w = bottomRight.x() - origin.x();
    int h = bottomRight.y() - origin.y();
    int x = static_cast<int>(pctPt.x() * w) + origin.x();
    int y = static_cast<int>(pctPt.y() * h) + origin.y();
    qDebug() << "pctPt =" << pctPt
             << "origin =" << origin
             << "bottomRight =" << bottomRight
             << "w =" << w
             << "h =" << h
             << "x =" << x
             << "y =" << y
                ;
    return QPoint(x, y);
}

QSizeF ImageView::vpNormSizeInScene()
{
    QString srcFun = "ImageView::vpMidInScene";
    qreal sceneW = scene->width();
    qreal sceneH = scene->height();
    qreal vpW = viewport()->width();
    qreal vpH = viewport()->height();
    qreal vpNormW = vpW / sceneW;
    qreal vpNormH = vpH / sceneH;
    /*
    QSizeF vpNormSize(vpNormW, vpNormH);
    qDebug() << "Scene      =" << scene->sceneRect();
    qDebug() << "Viewport   =" << viewport()->rect();
    qDebug() << "vpNormSize =" << vpNormSize;
    */
    return QSizeF(vpNormW, vpNormH);
}

void ImageView::focus()
{
    if (G::isLogger) G::log("ImageView::focus");
    // int row = dm->fPathRow[dm->currentKey];
    int row = dm->fPathRowValue(dm->currentKey);
    int fX = dm->sf->index(row, G::FocusXColumn).data().toInt();
    int fY = dm->sf->index(row, G::FocusYColumn).data().toInt();
    int w = dm->sf->index(row, G::WidthColumn).data().toInt();
    int h = dm->sf->index(row, G::HeightColumn).data().toInt();
    int orient = dm->sf->index(row, G::OrientationColumn).data().toInt();
    double x = fX * 1.0 / w;
    double y = fY * 1.0 / h;
    /*
    double x=0,y=0;
    if (orient == 1) {
        x = fX * 1.0 / w;
        y = fY * 1.0 / h;
    }
    if (orient == 8) {
        x = fX * 1.0 / h;
        y = fY * 1.0 / w;
    }*/
//    QPointF pct = QPointF(0,0);
    QPointF pct = QPointF(x, y);
    QPoint p = scene2CW(pct);
    QRect r(p.x() - 10, p.y() - 10, 20, 20);
    showRubber(r);
    QString s = QString::number((int)(x*100)) + "," + QString::number((int)(y*100));
    qDebug() << "x,y =" << s
             << "fX =" << fX
             << "fY =" << fY
             << "w =" << w
             << "g =" << h
        ;
}

bool ImageView::isNullImage()
{
    return pmItem->pixmap().isNull();
}

void ImageView::changeInfoOverlay()
{
    if (G::isLogger) G::log("ImageView::changeInfoOverlay");
    // callback setShootingInfo() to resize infoOverlay if necessary
    infoString->change([this]() { this->setShootingInfo(); });
}

void ImageView::updateShootingInfo()
{
    if (G::isLogger) G::log("ImageView::updateShootingInfo");
    QModelIndex idx = dm->currentSfIdx;
    // QModelIndex idx = thumbView->currentIndex();
    QString current = infoString->getCurrentInfoTemplate();
    infoText = infoString->parseTokenString(infoString->infoTemplates[current],
                                                currentImagePath, idx);
    infoOverlay->setText(infoText);
}

void ImageView::setShootingInfo(QString text)
{
/*
    Locate and format the info label, which currently displays the shooting
    information in the top left corner of the image.  The text has a drop shadow
    to help make it visible against different colored backgrounds.

    window (w) and view (v) sizes are updated during resize

    text empty = re-parse the template for the current image. EITHER WAY THE MEMBER
    infoText ends up holding what is shown. The parameter used to be called infoText
    too, so the re-parse landed in the parameter and the member kept the old string --
    and scale() and resizeEvent() re-lay out with setShootingInfo(infoText), putting the
    stale text straight back. An edited title showed for an instant and reverted.
*/
    if (G::isLogger) G::log("ImageView::setShootingInfo");

    if (text.isEmpty()) {
        QModelIndex idx = thumbView->currentIndex();
        QString current = infoString->getCurrentInfoTemplate();
        text = infoString->parseTokenString(infoString->infoTemplates[current],
                                            currentImagePath, idx);
    }
    infoText = text;

    int offset = 10;                        // offset pixels from the edge of image
    int x, y = 0;                           // top left coordinates of info symbol
    // the top left of the image in viewport coordinates
    QPoint viewportCoord = mapFromScene(pmItem->mapToScene(0,0));
    // if the scene is not as wide as the view
    if (viewportCoord.x() > 0)
        x = viewportCoord.x() + offset;
    else x = offset;

    // if the scene is not as high as the view
    if (viewportCoord.y() > 0)
        y = viewportCoord.y() + offset;
    else y = offset;

    QFont font("Tahoma", infoOverlayFontSize);
    font.setKerning(true);
    infoOverlay->setFont(font);      // not working
    infoOverlay->setStyleSheet("font-size: " + QString::number(infoOverlayFontSize) + "pt;");
    infoOverlay->setText(infoText);
    infoOverlay->adjustSize();
    // make a little wider to account for the drop shadow
    infoOverlay->resize(infoOverlay->width()+10, infoOverlay->height()+10);
    infoOverlay->move(x, y);
}

void ImageView::monitorCursorState()
{
    // not being used
    if (G::isLogger) G::log("ImageView::monitorCursorState");
    static QPoint lastPos;

    if (QCursor::pos() != lastPos) {
        lastPos = QCursor::pos();
        if (cursorIsHidden) {
            QApplication::restoreOverrideCursor();
            cursorIsHidden = false;
        }
    }
    else {
        if (!cursorIsHidden) {
            QApplication::setOverrideCursor(Qt::BlankCursor);
            cursorIsHidden = true;
        }
    }
}

void ImageView::setBackgroundColor(QColor bg)
{
    if (G::isLogger) G::log("ImageView::setBackgroundColor");
    scene->setBackgroundBrush(bg);
}

void ImageView::setCursorHiding(bool hide)
{
    if (G::isLogger) G::log("ImageView::setCursorHiding");
    if (hide) {
        mouseMovementTimer->start(500);
    } else {
        mouseMovementTimer->stop();
        if (cursorIsHidden) {
            QApplication::restoreOverrideCursor();
            cursorIsHidden = false;
        }
    }
}

void ImageView::hideCursor()
{
/*
    Called from mouse move event in a delay if in slideshow mode.
*/
    if (G::isLogger) G::log("ImageView::hideCursor");
    setCursor(Qt::BlankCursor);
}

void ImageView::scrollContentsBy(int dx, int dy)
{
    if (G::isLogger) G::log("ImageView::scrollContentsBy");
    scrollCount++;
    QGraphicsView::scrollContentsBy(dx, dy);
}

// EVENTS
// SCROLLING
void ImageView::scrollChange(int /*value*/)
{
    if (G::isLogger) G::log("ImageView::scrollChange");

    /*
    qDebug() << "ImageView::scrollChange"
             << "mapToScene(viewport()->rect()) =" << mapToScene(viewport()->rect())
        ;//*/
    if (!isLoadingImage) {
        refreshDevelopCapture();    // a pan while the Develop decode is in flight
        bool adjustCenter = true;
        bool refresh = true;
        showNormalizedViewport(adjustCenter, refresh, "ImageView::scrollChange");
    }
}

// MOUSE CONTROL

void ImageView::enterEvent(QEnterEvent *event)
{
    wheelSpinningOnEntry = G::wheelSpinning;
    if (colorSampleMode || pointColorPickMode) {
        setCursor(dropperCursor);
        aimColorSample(event->position().toPoint());
    }

    /* The mask overlay is "active and visible whenever the mouse is over the imageView". */
    if (maskEditMode) {
        maskHover = true;
        if (maskTool == 2 || maskIsObject()) {   // for [ ] / Cmd+Z
            maskBrushCursorOn = true; setFocus(Qt::MouseFocusReason);
        }
        if (maskIsSegmenter()) setFocus(Qt::MouseFocusReason);   // for [ ] (Detail)
        viewport()->update();
    }

    if (panToFocus && zoom > zoomFit) {
        // qDebug() << "ImageView::enterEvent emit showLoupeRect";
        emit showLoupeRect(true);
    }

    /*
    qDebug() << "ImageView::enterEvent" << objectName()
             << "G::wheelSpinning =" << G::wheelSpinning
             << "wheelSpinningOnEntry =" << wheelSpinningOnEntry
        ; //*/
}

void ImageView::leaveEvent(QEvent *event)
{
    wheelSpinningOnEntry = false;
    maskLegendActionHover = false;
    emit cursorLeftImage();     // clear the Develop scopes readout marker
#ifdef Q_OS_MAC
    /* The pipette must not go along to the panels. Deferred: Qt sets the cursor of what
       was entered after this. Not when it was another window: that has its own. */
    if (!window()->isActiveWindow())
        QTimer::singleShot(0, this, [this] {
            QWidget *w = QApplication::widgetAt(QCursor::pos());
            const WId id = effectiveWinId();
            if (w && id && w->window() == window()) Mac::applyCursor(id);
        });
#endif
    if (colorSampleLoupeOn) {
        colorSampleLoupeOn = false;
        viewport()->update();
    }
    if (layerCanvas->isActive()) layerCanvas->leave();
    itemCanvas->leave();
    if (selectCanvas->isActive()) selectCanvas->leave();
    lightCanvas->leave();
    if (maskEditMode && maskHover && !maskPainting && !maskObjDrawing) {   // hide on leave (not mid-stroke/lasso)
        maskHover = false;
        maskDrag = -1;
        maskBrushCursorOn = false;
        segHover = segHoverSel = -1;     // no object is under a pointer that left
        segPressed = false;
        viewport()->update();
    }
    // emit showLoupeRect(false);
}

/* Scroll amount for a tool gesture, in "wheel pixels": pixelDelta on a trackpad,
   angleDelta/8 on a mouse wheel. macOS swaps the scroll axes while Shift is held, so take
   whichever axis actually reported rather than assuming y. */
static double wheelDelta(const QWheelEvent *event)
{
    const QPoint pd = event->pixelDelta();
    const QPointF d = !pd.isNull() ? QPointF(pd) : QPointF(event->angleDelta()) / 8.0;
    return (qAbs(d.y()) >= qAbs(d.x())) ? d.y() : d.x();
}

void ImageView::wheelEvent(QWheelEvent *event)
{
/*
    Preview: mouse wheel / trackpad scroll = next/previous image.
    Develop: wheel / two-finger scroll = zoom the image under the cursor. While a Spot or
    Brush/Object tool is armed the wheel resizes that tool instead, and Shift + wheel over
    a Linear/Radial/Beam gradient or Brush mask changes its feather; hold Space to
    zoom (spacePanOverride bypasses both).
*/
    if (G::isLogger)
        qDebug() << "ImageView::wheelEvent";

    /* Spot removal armed: a two-finger drag (or wheel) resizes the spot brush, not the
       image. Space held (spacePanOverride) bypasses this so the wheel zooms instead.
       kSpotSizePerWheelPx (0.02; was 0.04, too coarse for small spots). */
    if (!spacePanOverride && spotEditMode) {
        spotCursorVp = event->position().toPoint();
        spotCursorOn = true;
        setSpotBrushSize(spotBrushSize + wheelDelta(event) * kSpotSizePerWheelPx);
        viewport()->update();
        event->accept();
        return;
    }

    /* A pixel layer's Eraser: the same, with Shift for the feather. Move zooms. */
    if (!spacePanOverride && layerCanvas->isActive()
        && layerCanvas->wheel(wheelDelta(event), event->modifiers())) {
        event->accept();
        return;
    }

    /* Shift + two-finger drag (or wheel) over a Linear/Radial/Beam gradient, a Lasso, a
       Marquee or the Brush: change the FEATHER instead of zooming / resizing. Space held
       bypasses it. */
    if (!spacePanOverride && maskEditMode &&
        (event->modifiers() & Qt::ShiftModifier) &&
        (maskHasHandles() || maskIsBrush())) {
        adjustMaskFeather(wheelDelta(event) * 0.15);     // up = softer
        event->accept();
        return;
    }

    /* Radial gradient, cursor inside the CORE ellipse: a two-finger drag (or wheel)
       resizes the ellipse proportionally -- the Shift + axis-handle gesture without the
       handle. Over the feathered rim or outside it the wheel still zooms, and Shift is
       already taken by the feather above. Space held bypasses it. */
    if (!spacePanOverride && maskEditMode && maskTool == 1 && maskHandlesEditable() &&
        !pinsHidden && maskRadialCoreContains(event->position().toPoint())) {
        const QPoint pd = event->pixelDelta();
        const double factor = !pd.isNull()
                ? std::pow(1.0015, pd.y())                            // trackpad
                : std::pow(1.08, event->angleDelta().y() / 120.0);    // wheel notches
        adjustRadialSize(factor);                    // up = larger
        event->accept();
        return;
    }

    /* Brush/Object active over the image: a two-finger drag (or wheel) resizes the brush,
       not the image. Vertical delta; pixelDelta on a trackpad, angleDelta on a wheel.
       Space held bypasses this so the wheel zooms instead. */
    if (!spacePanOverride && maskEditMode && (maskTool == 2 || maskIsObject()) && maskHover) {
        scaleBrushSize(std::pow(1.0075, wheelDelta(event)));    // up = larger
        event->accept();
        return;
    }

    /* Develop mode: the wheel / two-finger scroll zooms the image under the cursor
       (including while cropping). Preview keeps the wheel for prev/next navigation. */
    if (G::operationMode == G::OperationMode::Develop) {
        wheelZoom(event);
        return;
    }

    /* Safety: swallow the wheel while cropping (a Develop feature) so it can't
       navigate. */
    if (cropActive()) { event->accept(); return; }

    static int accumDelta = 0;
    int triggerDelta = 5;

    if (wheelSpinningOnEntry && G::wheelSpinning) {
        //qDebug() << "ImageView::wheelEvent ignore because wheelSpinningOnEntry && G::wheelSpinning";
        return;
    }
    wheelSpinningOnEntry = false;

    //
    static QElapsedTimer t;

    static bool first = true;
    if (first) {
        t.start();
        first = false;
    }

    // positive delta = previous direction
    int delta = event->angleDelta().y();

    // accumulated delta
    if (accumDelta >= 0 && delta > 0) accumDelta += delta;
    else accumDelta -= delta;

    if (t.elapsed() > G::wheelSpinThreshold() && qAbs(accumDelta) > 20) {
        if (qAbs(delta) == 0) return;
        if (delta > 0) sel->prev();
        else sel->next();
        // qDebug() << "ImageView::wheelEvent accumDelta =" << accumDelta;
        accumDelta = 0;
        t.restart();
    }

    // set spinning flag in case mouse moves to another object while still spinning
    G::wheelSpinning = true;
    // singleshot to flag when wheel has stopped spinning
    wheelTimer.start(100);
    /*
    qDebug() << "ImageView::wheelEvent"
             << "G::wheelSpinning =" << G::wheelSpinning
             << "wheelSpinningOnEntry =" << wheelSpinningOnEntry
        ; //*/
}

void ImageView::wheelStopped()
{
    G::wheelSpinning = false;
    wheelSpinningOnEntry = false;
    //qDebug() << "ImageView::wheelStopped";
}

/* Develop-mode wheel / two-finger scroll zoom, anchored on the cursor. A trackpad reports
   pixelDelta (smooth, per-pixel); a mouse wheel reports angleDelta in 120-unit notches
   (one notch ~= one zoomInc step).

   Anchoring is done manually with the scrollbars (the same mechanism as the mouse-drag
   pan), NOT via centerOn or AnchorUnderMouse. The scrollbars are ScrollBarAlwaysOff, so
   centerOn doesn't reliably scroll and the view falls back to its AlignCenter centring;
   setting the scrollbar values directly does work. Capture the scene point under the
   cursor, scale with NoAnchor, then scroll that point back under the cursor. */
void ImageView::wheelZoom(QWheelEvent *event)
{
    double factor;
    const QPoint pd = event->pixelDelta();
    if (!pd.isNull())
        factor = std::pow(1.0015, pd.y());          // trackpad: up = zoom in
    else
        factor = std::pow(1.0 + zoomInc, event->angleDelta().y() / 120.0);   // wheel

    if (factor <= 0.0) { event->accept(); return; }

    const qreal newZoom = qBound(zoomMin, zoom * factor, zoomMax);
    if (newZoom == zoom) { event->accept(); return; }

    /* Work in float throughout (viewportTransform maps scene<->viewport in doubles) and
       round only once at the integer scrollbars -- rounding the cursor or using the
       integer mapFromScene makes the anchor jitter by up to a pixel as the zoom
       changes. */
    const QPointF cursorVp = event->position();
    const QPointF sceneAnchor = viewportTransform().inverted().map(cursorVp);

    const QGraphicsView::ViewportAnchor savedAnchor = transformationAnchor();
    setTransformationAnchor(QGraphicsView::NoAnchor);   // do the anchoring ourselves
    zoom = newZoom;
    isFit = false;
    scale();
    setTransformationAnchor(savedAnchor);

    /* Scroll so the captured scene point sits back under the cursor. Only meaningful when
       scrollable (zoom > fit); at/below fit scale() centres the image. */
    if (isScrollable) {
        const QPointF nowVp = viewportTransform().map(sceneAnchor);   // where it landed
        const QPointF deltaPx = cursorVp - nowVp;                     // move to cursor
        horizontalScrollBar()->setValue(horizontalScrollBar()->value() - qRound(deltaPx.x()));
        verticalScrollBar()->setValue(verticalScrollBar()->value() - qRound(deltaPx.y()));
    }
    event->accept();
}

bool ImageView::event(QEvent *event) {
/*
    Trap back/forward buttons on Logitech mouse to toggle pick status on thumbnail
*/
    /* While a brush/object mask is active, claim [ ] (and A for the brush auto-mask) from
       their global action shortcuts (thumb size / droplet), routing them to the tool. */
    if (event->type() == QEvent::ShortcutOverride && maskEditMode &&
        (maskTool == 2 || maskIsObject())) {
        QKeyEvent *ke = static_cast<QKeyEvent *>(event);
        const bool sizeKey = ke->key() == Qt::Key_BracketLeft || ke->key() == Qt::Key_BracketRight;
        const bool autoKey = maskTool == 2 && ke->key() == Qt::Key_A;   // A is brush-only
        if (G::bareModifiers(ke) == Qt::NoModifier && (sizeKey || autoKey)) {
            event->accept();
            return true;
        }
    }

    /* Segmenter: [ ] step the Detail level (smaller / bigger pieces) rather than the
       thumbnail size they are bound to globally. */
    if (event->type() == QEvent::ShortcutOverride && maskEditMode && maskIsSegmenter()) {
        QKeyEvent *ke = static_cast<QKeyEvent *>(event);
        const bool k = ke->key() == Qt::Key_BracketLeft || ke->key() == Qt::Key_BracketRight;
        if (G::bareModifiers(ke) == Qt::NoModifier && k) {
            event->accept();
            return true;
        }
    }

    /* While the replace (spot) tool is armed, claim [ ] (brush size) and Enter (commit a
       painted fill) from their global action shortcuts (thumb size / loupe) so the keys
       reach the tool. The tool's key set is deliberately narrow: Q toggles the tool via
       the Develop mode shortcut table (MW::loadDevelopShortcuts), so it must NOT be
       claimed here -- claiming it would stop Q turning the tool back off. */
    if (event->type() == QEvent::ShortcutOverride && spotEditMode) {
        QKeyEvent *ke = static_cast<QKeyEvent *>(event);
        const bool k = ke->key() == Qt::Key_BracketLeft || ke->key() == Qt::Key_BracketRight
                       || G::isEnterKey(ke);
        if (G::bareModifiers(ke) == Qt::NoModifier && k) {
            event->accept();
            return true;
        }
    }

    /* A pixel layer's Move or Eraser: its arrows, brackets, Return and Esc. */
    if (event->type() == QEvent::ShortcutOverride
        && layerCanvas->wants(static_cast<QKeyEvent *>(event))) {
        event->accept();
        return true;
    }

    /* The Lasso: Return, Esc and Backspace while an outline is being drawn. The arrow keys
       with the pointer on a Lighting mask's sun. */
    if (event->type() == QEvent::ShortcutOverride
        && (selectionWants(static_cast<QKeyEvent *>(event))
            || lightWants(static_cast<QKeyEvent *>(event)))) {
        event->accept();
        return true;
    }

    /* Warp: claim Enter/Return from any global action shortcut while a perspective quad
       is being traced, so the key commits the warp (see keyPressEvent). */
    if (event->type() == QEvent::ShortcutOverride && cropActive() && cropWarp) {
        QKeyEvent *ke = static_cast<QKeyEvent *>(event);
        if (G::isEnterKey(ke)) {
            event->accept();
            return true;
        }
    }

    /* Crop: Opt/Alt (warp) and Cmd/Ctrl (level) switch the frame style and cursor the
       moment they are pressed/released. MW's event filter does the same for when this
       view does not hold keyboard focus; the mouse-move path also tracks them. */
    if (cropActive() && (event->type() == QEvent::KeyPress || event->type() == QEvent::KeyRelease)) {
        const int k = static_cast<QKeyEvent *>(event)->key();
        if (k == Qt::Key_Alt || k == Qt::Key_Control || k == Qt::Key_Shift)
            cropSyncModifiers();
    }

    if (event->type() == QEvent::NativeGesture) {
        // qDebug() << "ImageView::event" << event << event->type() << QApplication::keyboardModifiers();
        QNativeGestureEvent *e = static_cast<QNativeGestureEvent *>(event);
        int direction = static_cast<int>(e->value());
        emit mouseSideKeyPress(direction);
        return true;
    }

    if (event->type() == QEvent::Enter) {
        if (isScrollable) setCursor(Qt::OpenHandCursor);
        else setCursor(Qt::ArrowCursor);
    }

    QGraphicsView::event(event);
    return true;
}

void ImageView::syncBrushCursorModifiers()
{
    /* The mask brush and the Replace brush (Fill / Inpaint) both read Opt live for their
       centre glyph, so a bare Opt press or release must repaint them. */
    if (maskBrushCursorOn || (spotEditMode && spotCursorOn) || layerCanvas->isActive())
        viewport()->update();
}

void ImageView::keyPressEvent(QKeyEvent *event){
    /* Opt toggles the brush cursor between the add (+) and erase (red -) glyph, so a
       bare modifier press has to repaint the overlay. Never consumed. */
    if (event->key() == Qt::Key_Alt) syncBrushCursorModifiers();
    /* Commit a perspective warp with Enter/Return (the ShortcutOverride above frees the key from its
       global binding while the quad is being traced). */
    if (cropActive() && cropWarp && G::isEnterKey(event)) {
        emit warpCommitRequested();
        return;
    }
    /* White-balance dropper: Escape disarms it without sampling. FALLBACK ONLY -- the
       dropper is armed from the Develop dock, so focus is there and this handler
       normally never runs; MW::developShortcutIntercept is the path that actually
       fires. Kept for the case where ImageView does hold focus. */
    if (wbPickMode && event->key() == Qt::Key_Escape) {
        emit wbPickExited();
        return;
    }
    /* Detail preview picker: Escape disarms, same arrangement as the dropper above (the
       dock owns the state, so it is told rather than changed here). */
    if (detailPickMode && event->key() == Qt::Key_Escape) {
        emit detailPickExited();
        return;
    }
    if (lensFocusPickMode && event->key() == Qt::Key_Escape) {
        emit lensFocusPickExited();
        return;
    }
    if (pointColorPickMode && event->key() == Qt::Key_Escape) {
        emit pointColorPickExited();
        return;
    }
    if (colorSampleMode && event->key() == Qt::Key_Escape) {
        emit colorSampleExited();
        return;
    }
    /* Replace tool: [ ] Enter Esc (spotToolKey). */
    if (spotToolKey(event)) return;
    if (layerCanvas->key(event)) return;
    if (selectionWants(event) && selectCanvas->key(event)) return;
    if (lightWants(event) && lightCanvas->key(event)) return;
    /* Segmenter: [ = smaller pieces (finer Detail), ] = bigger pieces -- the same sense
       [ and ] have for a brush's size. */
    if (maskEditMode && maskIsSegmenter()
        && (event->key() == Qt::Key_BracketLeft || event->key() == Qt::Key_BracketRight)) {
        const int step = (event->key() == Qt::Key_BracketLeft) ? 1 : -1;
        const int level = std::clamp(segLevel + step, 0, Segmenter::kLevels - 1);
        if (level != segLevel) {
            setSegmenterDetail(level);
            emit segmenterDetailRequested(level);
        }
        return;
    }
    /* Object shortcuts: [ / ] resize, Cmd/Ctrl+Z undo the last perimeter stroke. */
    if (maskEditMode && maskIsObject()) {
        if (event->key() == Qt::Key_BracketLeft)  { scaleBrushSize(1.0 / 1.15); return; }
        if (event->key() == Qt::Key_BracketRight) { scaleBrushSize(1.15); return; }
        if (event->key() == Qt::Key_Z && (event->modifiers() & (Qt::ControlModifier | Qt::MetaModifier))
            && !(event->modifiers() & Qt::AltModifier)) {
            objUndoStroke();
            return;
        }
    }
    /* Brush shortcuts: [ / ] resize, Cmd/Ctrl+Z undo the last stroke. */
    if (maskEditMode && maskTool == 2) {
        if (event->key() == Qt::Key_BracketLeft)  { scaleBrushSize(1.0 / 1.15); return; }
        if (event->key() == Qt::Key_BracketRight) { scaleBrushSize(1.15); return; }
        if (event->key() == Qt::Key_A && event->modifiers() == Qt::NoModifier) { toggleAutoMask(); return; }
        if (event->key() == Qt::Key_Z && (event->modifiers() & (Qt::ControlModifier | Qt::MetaModifier))
            && !(event->modifiers() & Qt::AltModifier)) {
            brushUndoStroke();
            return;
        }
    }
    emit keyPress(event);
}

void ImageView::keyReleaseEvent(QKeyEvent *event)
{
    /* See keyPressEvent: releasing Opt flips the brush cursor glyph back to add. */
    if (event->key() == Qt::Key_Alt) syncBrushCursorModifiers();
    QGraphicsView::keyReleaseEvent(event);
}

// not used
void ImageView::mouseDoubleClickEvent(QMouseEvent *event)
{
    // if (G::isLogger)
    G::log("ImageView::mouseDoubleClickEvent", "isScrollable =" + QVariant(isScrollable).toString());
    /* Commit a perspective warp with a double-click while the quad is being traced. */
    if (!spacePanOverride && cropActive() && cropWarp && event->button() == Qt::LeftButton) {
        emit warpCommitRequested();
        return;
    }
    /* The Lasso: closes the outline. A tool picked up over it comes first, as in
       mousePressEvent. */
    if (!spacePanOverride && selectionOwnsMouse() && event->button() == Qt::LeftButton) {
        selectCanvas->doubleClick(event->position(), event->modifiers());
        setCursor(selectCanvas->cursor());
        event->accept();
        return;
    }
    /* On a Lighting mask's sun: the starting light again. */
    if (!spacePanOverride && lightOwnsMouse() && event->button() == Qt::LeftButton
        && lightCanvas->doubleClick(event->position())) {
        setCursor(lightCanvas->cursor());
        event->accept();
        return;
    }
    /* Inside the crop frame the second press pans or zooms like the first. */
    if (!spacePanOverride && event->button() == Qt::LeftButton
        && cropPansAt(event->pos(), event->modifiers())) {
        mousePressEvent(event);
        return;
    }
    /* A Develop tool owns the canvas: swallow the double-click so it can't zoom/pan.
       (Skipped while Space is held so the override's zoom/pan runs.) */
    if (!spacePanOverride && developToolActive()) {
        if (event->button() == Qt::LeftButton) layerCanvas->doubleClick(event->position());
        event->accept();
        return;
    }
    if (openItem(event)) return;
    if (grabItem(event)) return;            // twice in a row is no double-click
    if (event->button() == Qt::LeftButton) {
        isLeftMouseBtnPressed = true;
        mousePressPt.setX(event->position().toPoint().x());
        mousePressPt.setY(event->position().toPoint().y());
        /* On an annotation it is two clicks on it, as in mousePressEvent. */
        if (!spacePanOverride && showsItems()) itemCanvas->press(event->position());
        QGraphicsView::mousePressEvent(event);
        return;
    }
    // isMouseDoubleClick = true;
    // return;
}

void ImageView::mousePressEvent(QMouseEvent *event)
{
    if (G::isLogger)
        G::log("ImageView::mousePressEvent", "isScrollable =" + QVariant(isScrollable).toString());
    /*
    qDebug() << "\nImageView::mousePressEvent"
             << "Button =" << event->button()
        ; //*/


    // bad things happen if no image when click
    if (currentImagePath.isEmpty()) {
        return;
    }

    if (event->button() == Qt::LeftButton) endCropInsidePan();   // its release was lost
    applyDeferredSpacePan();    // a Space change stashed mid-gesture takes effect here

    /* A click on the soft proof badge turns the proof off, ahead of every
       tool, and is not also a click on the picture (no zoom on the release). */
    if (event->button() == Qt::LeftButton && !proofBadgeRect.isNull()
        && proofBadgeRect.contains(event->position().toPoint())) {
        suppressClickZoom = true;
        emit proofBadgeClicked();
        event->accept();
        return;
    }
    /* The submask chip's action line, likewise. Queued: it changes the canvas tool. */
    if (!spacePanOverride && event->button() == Qt::LeftButton
        && !maskLegendActionRect.isNull()
        && maskLegendActionRect.contains(event->position().toPoint())) {
        suppressClickZoom = true;
        QTimer::singleShot(0, this, [this]{ emit maskLegendActionClicked(); });
        event->accept();
        return;
    }

    /* White-balance dropper: a left click reports the normalized point and consumes the
       event so the canvas cannot pan. Checked FIRST -- while the dropper is armed it owns
       the click, ahead of any crop or mask tool. The dock does the color solve and
       disarms us. Space (spacePanOverride) still yields to the pan gesture. */
    if (!spacePanOverride && wbPickMode && event->button() == Qt::LeftButton) {
        /* Latch a one-shot zoom suppression for the RELEASE that follows. The dropper
           auto-dismisses: the dock disarms us synchronously while handling wbSampled
           below, so wbPickMode is ALREADY false by the time mouseReleaseEvent runs and
           developToolActive() can no longer gate the loupe's click-to-toggle-zoom.
           Without this the sample lands AND the view zooms to 100%. */
        suppressClickZoom = true;
        const QPointF n = maskViewportToNorm(event->pos());
        /* Opt/Alt = sample SKIN (correct the skin hue) rather than a neutral. Taken
           from the click's own modifiers, so it is right regardless of what the loupe
           title last showed. */
        const bool skin = (event->modifiers() & Qt::AltModifier);
        if (n.x() >= 0.0 && n.x() <= 1.0 && n.y() >= 0.0 && n.y() <= 1.0)
            emit wbSampled(n.x(), n.y(), skin);
        return;
    }

    /* Detail 1:1 preview picker: same contract as the dropper above -- report the
       normalized point, consume the click, and let the dock disarm us. suppressClickZoom
       for the same reason: the dock disarms synchronously, so developToolActive() is
       already false when the RELEASE arrives and would otherwise zoom the loupe. */
    if (!spacePanOverride && detailPickMode && event->button() == Qt::LeftButton) {
        suppressClickZoom = true;
        const QPointF n = maskViewportToNorm(event->pos());
        if (n.x() >= 0.0 && n.x() <= 1.0 && n.y() >= 0.0 && n.y() <= 1.0)
            emit detailPointPicked(n.x(), n.y());
        return;
    }

    /* Lens Blur's focus picker: the same one-shot contract, in MASK space (the space the
       depth field is indexed in, pre-geometry). */
    if (!spacePanOverride && lensFocusPickMode && event->button() == Qt::LeftButton) {
        suppressClickZoom = true;
        const QPointF n = maskViewportToNorm(event->pos());
        if (n.x() >= 0.0 && n.x() <= 1.0 && n.y() >= 0.0 && n.y() <= 1.0)
            emit lensFocusPicked(n.x(), n.y());
        return;
    }

    /* Point Color eyedropper: the same one-shot contract, but in DISPLAYED coords
       (displayedNormAt), because the point indexes developShownImage -- the geometry
       stage's output -- exactly as the Curves picker below does. */
    if (!spacePanOverride && pointColorPickMode && event->button() == Qt::LeftButton) {
        suppressClickZoom = true;
        QPointF n;
        if (displayedNormAt(event->pos(), n)) emit pointColorPicked(n.x(), n.y());
        return;
    }

    /* The color sampler. A one-shot pick disarms on the press, so the release must not
       zoom (suppressClickZoom), as for the droppers above. */
    if (!spacePanOverride && colorSampleMode && event->button() == Qt::LeftButton) {
        suppressClickZoom = true;
        event->accept();
        QPointF shown;
        if (!displayedNormAt(event->pos(), shown)) return;
        if (!colorSampleOneShot && (event->modifiers() & Qt::AltModifier)) {
            emit screenSampleWanted(event->globalPosition().toPoint());
            return;
        }
        if (const int number = colorSampleOneShot ? 0 : sampleMarkAt(event->pos())) {
            colorSampleDrag = number;
            for (const SampleMark &m : std::as_const(sampleMarks))
                if (m.number == number) colorSampleDragAt = m.at;
            colorSampleMoving = false;
            mousePressPt = event->pos();
            emit colorSampleClicked(number);
            return;
        }
        emit colorSampled(maskViewportToNorm(event->pos()));
        return;
    }

    /* A pixel layer's Move or Eraser. A press that lands on nothing is still the tool's:
       it must not zoom or pan (Space does). */
    if (!spacePanOverride && layerCanvas->isActive() && event->button() == Qt::LeftButton) {
        layerCanvas->press(event->position(), event->modifiers());
        event->accept();
        if (layerCanvas->isActive()) { setCursor(layerCanvas->cursor()); return; }
        /* The Text tool was clicked on another text. That is selected now, and there is
           no tool: the press goes on as one on a selected text, which can be dragged. */
        suppressClickZoom = true;
        if (!grabItem(event, /*justSelected=*/true)) resetToolCursor();
        return;
    }
    /* With no tool, a handle of a selected text or shape, or the inside of it. */
    if (grabItem(event)) return;

    /* Spot removal: grab a Heal / Clone source pin to move it, click a spot pin to
       delete that spot, else start a new stroke. In Fill / Object Opt/Alt starts an
       ERASE stroke (subtracts from the painted area). Skipped while Space is held
       (spacePanOverride) so the loupe zoom/pan gesture runs. */
    if (!spacePanOverride && spotEditMode && event->button() == Qt::LeftButton) {
        const int src = spotSourceHitTest(event->pos());
        if (src >= 0) {
            spotSourceDrag = src;
            spotSourceGrab = maskViewportToNorm(event->pos()) - spotSourcePoint(src);
            setCursor(Qt::ClosedHandCursor);
            viewport()->update();
            return;
        }
        const int pin = spotPinHitTest(event->pos());
        if (pin >= 0) { emit spotRemoveRequested(pin); return; }
        spotPainting = true;
        spotStrokeErase = FillSpotGeom::isPaintArea(spotReplaceMode)
                          && (event->modifiers() & Qt::AltModifier);
        spotCursorVp = event->pos();
        spotCursorOn = true;
        const QPointF n = maskViewportToNorm(event->pos());
        spotStrokePts.clear();
        /* Shift: a straight stroke from the end of the last one. Spot is one click with
           no stroke to it, so not there. */
        QPointF from;
        if (spotReplaceMode != FillSpotGeom::Spot
            && (event->modifiers() & Qt::ShiftModifier) && spotLastEnd(from))
            spotStrokePts << from.x() << from.y();
        spotStrokePts << n.x() << n.y();
        viewport()->update();
        return;
    }

    /* Kaleido: grab the spoke (angle) or the centre; a click elsewhere on the image moves
       the centre there and keeps dragging it. */
    if (!spacePanOverride && kaleidoActive() && event->button() == Qt::LeftButton) {
        const int h = kaleidoHitTest(event->pos());
        isLeftMouseBtnPressed = true;
        if (h == 1) { kaleidoDrag = 1; return; }
        /* No centre to move (a Motion blur): a click elsewhere does nothing. */
        if (h < 0 && !kaleidoShowCentre) { kaleidoDrag = -1; return; }
        kaleidoDrag = 0;
        kaleidoGrabOffsetVp = (h == 0) ? QPointF(event->pos()) - kaleidoCentreVp() : QPointF();
        if (h < 0) {
            QPointF n;
            if (kaleidoKind == 0) {
                if (!displayedNormAt(event->pos(), n)) { kaleidoDrag = -1; return; }
            }
            else if (!effVpToNorm(QPointF(event->pos()), n)) { kaleidoDrag = -1; return; }
            kaleidoC = n;
            viewport()->update();
            emitEffectEdited(false);
        }
        setCursor(Qt::ClosedHandCursor);
        return;
    }
    /* Crop tool. Cmd (Ctrl) held: draw a level line. Grabbing a
       handle resizes the frame over a static canvas; Opt (Alt) + a corner breaks the rectangle
       into a free 4-point warp quad. Inside a frame smaller than the picture a plain press
       pans: spacePanOverride goes on until the release, which skips all of this and runs
       the loupe pan below. A drag anywhere else, or inside with Space or Shift held, draws
       a NEW crop. The wheel zooms. */
    if (!spacePanOverride && event->button() == Qt::LeftButton
        && cropPansAt(event->pos(), event->modifiers())) {
        cropInsidePan = true;
        spacePanOverride = true;
    }
    if (!spacePanOverride && cropActive() && event->button() == Qt::LeftButton
        && (event->modifiers() & Qt::ControlModifier)) {
        cropLevelMode = true;       // one-shot: this drag draws a level line; cleared on release
        syncUnfoldedFrameNeed();
    }
    if (!spacePanOverride && cropActive() && cropLevelMode && event->button() == Qt::LeftButton) {
        cropLevelP1 = cropLevelP2 = event->pos();   // start the level line
        cropLevelDragging = true;
        isLeftMouseBtnPressed = true;
        return;
    }
    if (!spacePanOverride && cropActive() && event->button() == Qt::LeftButton) {
        const bool alt = event->modifiers() & Qt::AltModifier;
        cropAltHeld = alt;          // the hit test honours the warp style
        const int h = cropHitTest(event->pos());
        if (!cropWarp && alt && h >= 0 && h <= 3) {
            cropEnterWarp();        // seed the quad, then drag this corner
        }
        syncUnfoldedFrameNeed();
        isLeftMouseBtnPressed = true;
        const int maxHandle = (cropWarp || alt) ? 3 : 7;
        if (h >= 0 && h <= maxHandle) {
            cropDrag = h;
            setCursor(Qt::SizeAllCursor);
            viewport()->update();
            return;
        }
        /* The warp tool only drags corners: Opt off a corner starts nothing. */
        if (alt) { cropDrag = -1; return; }
        /* No handle hit: rubber-band a brand-new crop from here. Nothing changes until the
           drag passes a few px (cropDrawStarted), so a stray click keeps the crop. */
        cropDrag = kCropDrawNew;
        cropDrawAnchorVp = event->pos();
        cropDrawStarted = false;
        setCursor(cropCursor);
        return;
    }

    /* Color Range eyedropper: a left click samples the color under the cursor (shift = add another
       sample); clicking an on-image swatch removes it. Consumes the event so it does not pan. The
       Luminance Range tool has no canvas interaction -- clicks fall through to normal pan/zoom. */
    if (!spacePanOverride && maskEditMode && maskTool == 3 && event->button() == Qt::LeftButton) {
        QVector<QRectF> rects;
        rangeSwatchRects(rects);
        for (int k = 0; k < rects.size(); ++k) {
            if (!rects[k].contains(event->pos())) continue;
            QJsonObject o = QJsonDocument::fromJson(maskRangeParams.toUtf8()).object();
            QJsonArray sa = o.value("samples").toArray();
            if (k < sa.size()) sa.removeAt(k);
            o["samples"] = sa;
            maskRangeParams = QString::fromUtf8(QJsonDocument(o).toJson(QJsonDocument::Compact));
            buildRangePreview();
            viewport()->update();
            emit maskGeometryChanged(maskRangeParams);
            return;
        }
        rangeSampleAt(event->pos(), event->modifiers() & Qt::ShiftModifier);
        return;
    }

    /* Object Mask: a left press begins a perimeter stroke (Alt = erase). Painting eats
       the event so the image can't pan. Each stroke adds to (or erases from) the traced
       boundary; when it closes the overlay flips amber -> green (objRecomputeFill). */
    if (!spacePanOverride && maskEditMode && maskIsObject() && event->button() == Qt::LeftButton) {
        objEnsureBuffers();
        if (maskBrushW > 0) {
            maskObjDrawing = true;
            maskHover = true;
            /* Opt erases from the perimeter -- but only once there IS a perimeter. On an
               empty submask there is nothing to erase, so Opt keeps its other meaning
               (this submask SUBTRACTS from the mask) and the stroke paints normally.
               Without this the natural "hold Opt and trace what to remove" gesture would
               paint nothing at all and commit an empty submask.
               G::useBrushEraseStroke false retires the erase stroke entirely: Opt then
               means Subtract whatever is under way (see global.cpp). */
            maskBrushErase = G::useBrushEraseStroke
                             && (event->modifiers() & Qt::AltModifier)
                             && !maskBrushStrokesJson.isEmpty();
            emit maskStrokeStateChanged(true);   // after maskBrushErase: MW reads it
            /* Shift: a straight stroke from the end of the last one, as with the Brush. */
            QPointF from;
            const bool straight = (event->modifiers() & Qt::ShiftModifier)
                                  && BrushStamp::lastPoint(maskBrushStrokesJson, from);
            /* Latch the combine op held right now -- unless Opt is erasing: then the key
               belongs to the stroke, and latching it would ALSO turn the submask into a
               Subtract. A straight stroke carries on from the last, op and all. */
            if (!maskBrushErase && !straight) emit maskOpActionStarted();
            maskStrokePts.clear();
            const QPointF n = maskViewportToNorm(event->pos());
            if (straight) maskStrokePts << from.x() << from.y();
            maskStrokePts << n.x() << n.y();
            std::fill(maskBrushStroke.begin(), maskBrushStroke.end(), 0.0f);
            /* The buffers cover a box around the trace. A first stroke starts with the
               box fitted to this dab (the whole frame would leave a small object a few
               dozen pixels); a press outside the box refits it. objRegrow rasterizes
               the stroke so far itself. */
            if (maskBrushStrokesJson.isEmpty() || !objLiveFits(objNormToBuf(n))) {
                objRegrow();
            } else {
                const double rad = objRadiusBufPx();
                maskBrushLast = objNormToBuf(n);
                maskBrushDabCarry = 0.0;     // new stroke: dab spacing starts here
                if (straight) {
                    const QPointF a = objNormToBuf(from);
                    BrushStamp::dabMax(maskBrushStroke.data(), maskBrushW, maskBrushH,
                                       a.x(), a.y(), rad, 0.0);
                    maskBrushDabCarry =
                        BrushStamp::segmentMax(maskBrushStroke.data(), maskBrushW,
                                               maskBrushH, a, maskBrushLast, rad, 0.0);
                }
                BrushStamp::dabMax(maskBrushStroke.data(), maskBrushW, maskBrushH,
                                   maskBrushLast.x(), maskBrushLast.y(), rad, 0.0);
            }
            maskBrushCursorVp = event->pos();
            maskBrushCursorOn = true;
            objRecomputeFill();
            objRebuildPreview();
            viewport()->update();
        }
        return;
    }

    /* Segmenter: a press may be the start of a CLICK; the release decides (one that has
       wandered more than a few pixels is not a click). Consumed either way, so the loupe
       neither pans nor zooms -- Space still borrows the pan. */
    if (!spacePanOverride && maskEditMode && maskIsSegmenter() && event->button() == Qt::LeftButton) {
        segPressed = true;
        segPressVp = event->pos();
        return;
    }

    /* Lasso and Marquee: selectCanvas has the gestures. A tool picked up over them (the
       dropper, a picker, Replace) has had the press already, above. */
    if (!spacePanOverride && selectionOwnsMouse() && event->button() == Qt::LeftButton) {
        maskStrokeLiveClock.invalidate();       // the first move of a drag shows at once
        selectCanvas->press(event->position(), event->modifiers());
        setCursor(selectCanvas->cursor());
        return;
    }

    /* Lighting: the sun. A press beside it does nothing, as beside a gradient's handles. */
    if (!spacePanOverride && lightOwnsMouse() && event->button() == Qt::LeftButton) {
        maskStrokeLiveClock.invalidate();
        if (lightCanvas->press(event->position())) {
            setCursor(lightCanvas->cursor());
            return;
        }
    }

    /* Brush: a left press begins a stroke (Alt = erase). Painting consumes the event so the image
       does not pan. */
    if (!spacePanOverride && maskEditMode && maskTool == 2 && event->button() == Qt::LeftButton) {
        brushEnsureBuffers();
        if (maskBrushW > 0) {
            maskPainting = true;
            maskHover = true;          // painting implies hovering (gates the overlay draw)
            /* Opt erases from the stroke -- but only once the submask HAS coverage. On a
               fresh brush there is nothing to erase, so Opt keeps its other meaning (this
               submask SUBTRACTS from the mask) and the stroke paints normally. Without
               this the natural "hold Opt and paint what to remove" gesture paints nothing
               and commits an empty submask.
               G::useBrushEraseStroke false retires the erase stroke entirely: Opt then
               means Subtract whatever is under way (see global.cpp). */
            maskBrushErase = G::useBrushEraseStroke
                             && (event->modifiers() & Qt::AltModifier)
                             && (!maskBrushStrokesJson.isEmpty() || isPaintingSky());
            emit maskStrokeStateChanged(true);   // after maskBrushErase: MW reads it
            /* Shift: a straight stroke from the end of the last one to here. A drag goes
               on from here. */
            QPointF from;
            const bool straight = (event->modifiers() & Qt::ShiftModifier)
                                  && BrushStamp::lastPoint(maskBrushStrokesJson, from);
            /* Latch the combine op held right now -- unless Opt is erasing: then the key
               belongs to the stroke, and latching it would ALSO turn the submask into a
               Subtract. A straight stroke carries on from the last, op and all. */
            if (!maskBrushErase && !straight) emit maskOpActionStarted();
            maskStrokePts.clear();
            maskStrokeLiveClock.start();         // throttle the live re-render from here
            const QPointF n = maskViewportToNorm(event->pos());
            if (straight) maskStrokePts << from.x() << from.y();
            maskStrokePts << n.x() << n.y();
            std::fill(maskBrushStroke.begin(), maskBrushStroke.end(), 0.0f);
            /* Auto-mask context for this stroke (preview buffer is output space -> degrees 0).
               The confinement itself is per DAB and lives in BrushStamp; all the stroke has to
               carry is the guide. */
            maskStrokeAM = BrushStamp::AutoMaskCtx();
            if (maskBrushAutoMask) {
                ensureAutoGuide();
                if (maskGuide && maskGuide->valid()) {
                    maskStrokeAM.on = true;
                    maskStrokeAM.g = maskGuide.get();
                    maskStrokeAM.degrees = 0;
                }
            }
            const QPointF start = brushNormToBuf(straight ? from : n);
            maskBrushLast = start;
            maskBrushDabCarry = 0.0;         // new stroke: dab spacing starts here
            BrushStamp::dabMax(maskBrushStroke.data(), maskBrushW, maskBrushH,
                               maskBrushLast.x(), maskBrushLast.y(),
                               brushRadiusBufPx(), qBound(0.0, maskFeather, 100.0) / 100.0,
                               maskStrokeAM.on ? &maskStrokeAM : nullptr);
            if (straight) brushStampTo(brushNormToBuf(n));
            brushRebuildPreview(brushSegRect(start, maskBrushLast));
            if (straight) brushEmitLiveGeometry();
            maskBrushCursorVp = event->pos();
            maskBrushCursorOn = true;
            viewport()->update();
        }
        return;
    }

    /* Mask edit: grab a handle and start dragging it instead of panning. A miss falls through to
       the normal pan/zoom handling below, so panning a zoomed image still works while editing. */
    if (!spacePanOverride && maskEditMode && event->button() == Qt::LeftButton) {
        const int h = maskHitTest(event->pos());
        if (h >= 0) {
            maskDrag = h;
            /* Invalidate (not start) the throttle window: the drag's FIRST move then
               emits immediately, so the effect responds to the grab at once instead of
               inheriting the tail of a previous gesture's window. */
            maskStrokeLiveClock.invalidate();
            emit maskOpActionStarted();         // latch the combine op held right now
            if (maskTool == 1) {                // radial: anchor move / rotate
                /* Mask-frame px, the space the ellipse (and its angle) is defined in. */
                const QSizeF fr = maskNormFrameSize();
                const QPointF ci(maskC.x()*fr.width(), maskC.y()*fr.height());
                if (h == 0) {                   // centre move
                    maskMoveAnchorN = maskViewportToNorm(event->pos());
                    maskCAnchor = maskC;
                }
                else if (h == 5) {              // rotate
                    const QPointF n = maskViewportToNorm(event->pos());
                    const QPointF ip(n.x()*fr.width(), n.y()*fr.height());
                    maskGrabAngle = std::atan2(ip.y() - ci.y(), ip.x() - ci.x());
                    maskAngleAnchor = maskAngle;
                }
                else {                          // resize: remember the shape for Shift
                    maskAxPxAnchor = maskRx * fr.width();
                    maskAyPxAnchor = maskRy * fr.height();
                }
            }
            else if (maskIsBeam() && (h == 5 || h == 6)) {   // beam taper knob: anchor
                double sp = 0, d = 0, hw = 0, halfLen = 0;
                if (maskBeamSpineCoords(maskViewportToNorm(event->pos()), sp, d, hw, halfLen)
                    && halfLen > 1e-9) {
                    const double side = (h == 5) ? 1.0 : -1.0;
                    const double slope =
                        -qBound(-100.0, maskBeamTaper, 100.0) / 100.0 * hw / halfLen;
                    maskTaperGrabAngle = std::atan2(d - side * hw, sp);
                    maskTaperEdgeAngle = std::atan(side * slope);
                }
            }
            else if (h == 2) {                  // linear move: anchor the whole line
                maskMoveAnchorN = maskViewportToNorm(event->pos());
                maskP1Anchor = maskP1;
                maskP2Anchor = maskP2;
            }
            return;
        }
    }

    /* Curves point picker: report the normalized point and consume the click so the
       loupe neither pans nor toggles zoom. Checked LAST of the Develop tools because it
       is a toggle rather than a mode the user just picked up -- every branch above has
       already had its chance at the gesture (curvePickOwnsMouse says the same thing).
       No suppressClickZoom here: the picker does NOT auto-dismiss, so curvePickMode is
       still set when the release arrives and developToolActive() gates the zoom. */
    if (!spacePanOverride && curvePickOwnsMouse() && event->button() == Qt::LeftButton) {
        /* DISPLAYED coords (displayedNormAt), NOT maskViewportToNorm: the point is about
           to index developShownImage, which is the geometry stage's OUTPUT, while the
           mask helper normalizes in its INPUT. Under a crop or straighten those are
           different pixels -- which is exactly the tone the marker was NOT showing. */
        QPointF n;
        if (displayedNormAt(event->pos(), n)) emit curvePointPicked(n.x(), n.y());
        return;
    }

    if (event->button() == Qt::LeftButton) {
        /* A Develop tool owns the canvas: don't start a pan or let the click reach the
           base view -- the tool's own branches above handled the gesture. (Space held
           borrows the pan, including under the crop frame.) */
        if (!spacePanOverride && developToolActive()) { event->accept(); return; }
        isLeftMouseBtnPressed = true;
        isMouseDrag = false;
        mousePressPt.setX(event->position().toPoint().x());
        mousePressPt.setY(event->position().toPoint().y());
        mouseDragPt.setX(event->position().toPoint().x());
        mouseDragPt.setY(event->position().toPoint().y());
        /* On an annotation, of whatever layer, it may be a click that selects it: the
           release says. A drag pans, unless it began on a selected one (grabItem). */
        itemCanvas->cancel();
        if (!spacePanOverride && showsItems()) itemCanvas->press(event->position());
        QGraphicsView::mousePressEvent(event);
        mouseMovementElapsedTimer->restart();
        return;
    }

    // prevent zooming when right click for context menu
    if (event->button() == Qt::RightButton) {
        return;
    }

    // back button
    if (event->button() == Qt::BackButton) {
        bool noModifier = event->modifiers() == Qt::NoModifier;
        qDebug() << "ImageView::mousePressEvent BackButton"
                 << "noModifier =" << noModifier
                 << event->button()
                 << event->modifiers()
            ;
        if (noModifier) {
            sel->prev();
        }
        else {
            bool autoAdvanceTemp = G::autoAdvance;
            G::autoAdvance = false;
            emit togglePick();
            sel->prev();
            G::autoAdvance = autoAdvanceTemp;
        }
        return;
    }

    // forward button
    if (event->button() == Qt::ForwardButton) {
        bool noModifier = event->modifiers() == Qt::NoModifier;
        qDebug() << "ImageView::mousePressEvent ForwardButton"
                 << "noModifier =" << noModifier
                 << event->button()
                 << event->modifiers()
            ;
        if (noModifier) {
            sel->next();
        }
        else {
            emit togglePick();  // advances if autoAdvance
            if (!G::autoAdvance) sel->next();
        }
        return;
    }
}

void ImageView::mouseMoveEvent(QMouseEvent *event)
{
/*
    Pan the image during a mouse drag operation.
    Set a delay to hide cursor if in slideshow mode.
*/
    /*if (isRubberBand) {
        rubberBand->setGeometry(QRect(origin, event->pos()).normalized());
        return;
    }
    //*/

    static QPoint prevPos = event->pos();

    if (event->buttons() == Qt::NoButton) endCropInsidePan();    // its release was lost
    applyDeferredSpacePan();    // a Space change stashed mid-gesture applies at hover

    /* The submask chip's action line: a hand over it, and the line lights up. */
    const bool overAction = !spacePanOverride && event->buttons() == Qt::NoButton
        && !maskLegendActionRect.isNull()
        && maskLegendActionRect.contains(event->position().toPoint());
    if (overAction != maskLegendActionHover) {
        maskLegendActionHover = overAction;
        if (!overAction) unsetCursor();
        viewport()->update();
    }
    if (overAction) {
        setCursor(Qt::PointingHandCursor);
        event->accept();
        return;
    }

    /* White-balance dropper: RE-ASSERT the pipette cursor on every move and consume the
       move so the canvas cannot pan while sampling. Setting the cursor once in
       beginWbPick is not enough -- the base view resets it as the pointer moves over the
       canvas, which is why every other tool here (spot, level, crop, mask) also
       re-applies its cursor from mouseMoveEvent. */
    if (!spacePanOverride && wbPickMode) {
        setCursor(dropperCursor);
        holdDropper();
        /* Track the tip for the "pick a target neutral" loupe; hide it once the pointer
           leaves the image, where there is nothing to sample. */
        wbLoupeVp = event->pos();
        wbAltHeld = (event->modifiers() & Qt::AltModifier);
        const QPointF n = maskViewportToNorm(event->pos());
        wbLoupeOn = (n.x() >= 0.0 && n.x() <= 1.0 && n.y() >= 0.0 && n.y() <= 1.0);
        viewport()->update();
        event->accept();
        return;
    }

    /* Detail preview picker: re-assert the crosshair for the same reason the dropper
       above re-asserts the pipette (the base view resets the cursor over the canvas), and
       consume the move so the canvas cannot pan while aiming. */
    if (!spacePanOverride && (detailPickMode || lensFocusPickMode)) {
        setCursor(Qt::CrossCursor);
        event->accept();
        return;
    }
    /* Point Color eyedropper: the pipette, re-asserted for the same reason. */
    if (!spacePanOverride && pointColorPickMode) {
        setCursor(dropperCursor);
        aimColorSample(event->pos());
        holdDropper();
        event->accept();
        return;
    }
    if (!spacePanOverride && colorSampleMode) {
        QPointF shown;
        const bool on = displayedNormAt(event->pos(), shown);
        /* A point in hand moves once the pointer has, so a click only lights it. */
        if (colorSampleDrag && on
            && (colorSampleMoving
                || (event->pos() - mousePressPt).manhattanLength() > 3)) {
            colorSampleMoving = true;
            colorSampleDragAt = maskViewportToNorm(event->pos());
            emit colorSampleMoved(colorSampleDrag, colorSampleDragAt, false);
        }
        setCursor(dropperCursor);
        aimColorSample(event->pos());
        holdDropper();
        if (on) emit cursorImagePos(shown.x(), shown.y());
        else    emit cursorLeftImage();
        event->accept();
        return;
    }

    if (!spacePanOverride && layerCanvas->isActive()) {
        layerCanvas->move(event->position(), event->modifiers());
        setCursor(layerCanvas->cursor());
        event->accept();
        return;
    }
    if (itemCanvas->isDragging()) {
        itemCanvas->dragTo(event->position(), event->modifiers());
        event->accept();
        return;
    }

    /* Spot removal: track the brush cursor; while painting, extend the stroke. Consume
       the move so the canvas never pans in spot mode. */
    if (!spacePanOverride && spotEditMode) {
        spotCursorVp = event->pos();
        if (spotSourceDrag >= 0 && spotSourceDrag < spotSources.size()) {
            /* Moving a Heal / Clone source: the offset follows the pointer live (the
               outlines show the new source area); the heal re-renders on release. */
            const QPointF at = maskViewportToNorm(event->pos()) - spotSourceGrab;
            spotSources[spotSourceDrag].offset = at - spotPins[spotSourceDrag];
            viewport()->update();
            return;
        }
        if (spotPainting) {
            /* Spot mode is a single click -- no dragging, the stroke stays the press
               point. The other modes extend the stroke with the drag. */
            if (spotReplaceMode != FillSpotGeom::Spot) {
                const QPointF n = maskViewportToNorm(event->pos());
                spotStrokePts << n.x() << n.y();
            }
            spotCursorOn = true;
            spotHoverPin = -1;
        } else {
            /* Over a source pin -> an open hand (drag to move the source). Over a
               committed pin -> a click-to-delete cursor; the pin turns red with an X
               (drawSpotOverlay). Either hides the brush circle. */
            spotHoverSource = spotSourceHitTest(event->pos());
            spotHoverPin = spotHoverSource >= 0 ? -1 : spotPinHitTest(event->pos());
            const bool overPin = spotHoverPin >= 0;
            setCursor(spotHoverSource >= 0 ? Qt::OpenHandCursor
                      : overPin            ? Qt::PointingHandCursor
                                           : Qt::BlankCursor);
            spotCursorOn = !overPin && spotHoverSource < 0;
        }
        viewport()->update();
        return;
    }

    /* Object Mask: paint a perimeter stroke (left held), or track the size cursor.
       Like the Brush tool -- stamp the segment, fold into the wall, recompute closure. */
    if (!spacePanOverride && maskEditMode && maskIsObject()) {
        maskBrushCursorVp = event->pos();
        maskBrushCursorOn = true;
        if (maskObjDrawing) {
            const QPointF n = maskViewportToNorm(event->pos());
            maskStrokePts << n.x() << n.y();
            const QPointF bp = objNormToBuf(n);
            if (!objLiveFits(bp)) {
                objRegrow();                // the stroke left the box: refit, re-raster
            } else {
                const double rad = objRadiusBufPx();
                maskBrushDabCarry =
                    BrushStamp::segmentMax(maskBrushStroke.data(), maskBrushW, maskBrushH,
                                           maskBrushLast, bp, rad, 0.0,
                                           nullptr, maskBrushDabCarry);
                BrushStamp::dabMax(maskBrushStroke.data(), maskBrushW, maskBrushH,
                                   bp.x(), bp.y(), rad, 0.0);
                maskBrushLast = bp;
            }
            objRecomputeFill();
            objRebuildPreview();
        }
        viewport()->update();
        if (maskObjDrawing) return;        // consume while painting; hover falls through to scopes
    }

    /* Brush: paint a stroke (left button held), or just track the size cursor on hover. */
    if (!spacePanOverride && maskEditMode && maskTool == 2) {
        maskBrushCursorVp = event->pos();
        maskBrushCursorOn = true;
        if (maskPainting) {
            const QPointF n = maskViewportToNorm(event->pos());
            maskStrokePts << n.x() << n.y();
            const QPointF bp = brushNormToBuf(n);
            const QRect dirty = brushSegRect(maskBrushLast, bp);
            brushStampTo(bp);
            brushRebuildPreview(dirty);     // only the new segment's bbox
            brushEmitLiveGeometry();        // re-render the effect as the mask grows
        }
        viewport()->update();
        if (maskPainting) return;          // consume while painting; hover falls through to scopes
    }

    /* Crop interaction. A handle drag resizes the frame over the STATIC image (consumed here).
       Otherwise it is a normal canvas pan -- fall through so the image scrolls under the fixed
       frame; cropN is then recomputed from the (unchanged) frame after the pan, below. */
    if (!spacePanOverride && kaleidoActive()) {
        if (kaleidoDrag == 0) {
            QPointF n;
            if (effVpToNorm(QPointF(event->pos()) - kaleidoGrabOffsetVp, n)) {
                kaleidoC = n;
                viewport()->update();
                emitEffectEdited(false);
            }
        }
        else if (kaleidoDrag == 1) {
            const QPointF d = QPointF(event->pos()) - kaleidoCentreVp();
            if (d.manhattanLength() > 2.0) {
                double a = effAngleAt(QPointF(event->pos()));
                /* Shift snaps to 15 degrees, as rotation handles usually do. */
                if (event->modifiers() & Qt::ShiftModifier) a = std::round(a / 15.0) * 15.0;
                kaleidoAngleDeg = a;
                viewport()->update();
                emitEffectEdited(false);
            }
        }
        else setCursor(kaleidoHitTest(event->pos()) >= 0 ? Qt::OpenHandCursor
                                                         : Qt::CrossCursor);
        return;
    }
    /* drawing / hovering the level line */
    if (!spacePanOverride && cropActive() && cropLevelMode) {
        if (cropLevelDragging) { cropLevelP2 = event->pos(); viewport()->update(); }
        else setCursor(levelCursor);
        return;
    }
    if (!spacePanOverride && cropActive()) {
        const bool alt = (event->modifiers() & Qt::AltModifier);
        const bool cmd = (event->modifiers() & Qt::ControlModifier);
        if (alt != cropAltHeld || cmd != cropCmdHeld) {
            cropAltHeld = alt;
            cropCmdHeld = cmd;
            viewport()->update();
            syncUnfoldedFrameNeed();
        }
        if (cropDrag == kCropDrawNew) {                // rubber-band a brand-new crop from the anchor
            if (!cropDrawStarted
                && (event->pos() - cropDrawAnchorVp).manhattanLength() < 4) return;
            if (!cropDrawStarted) {
                cropDrawStarted = true;
                cropWarp = false;     // a new rectangle replaces an untraced warp quad
                syncUnfoldedFrameNeed();
            }
            cropDrawNewFrom(event->pos());
            viewport()->update();
            return;
        }
        if (cropDrag >= 0 && cropDrag <= 7) {
            cropResizeFromHandle(event->pos());
            viewport()->update();
            return;
        }
        /* Hover, or an Opt press off a corner (nothing to drag): keep the tool cursor. */
        cropUpdateHoverCursor(event->pos());
        return;
    }

    /* Lasso and Marquee: a drag, or the outline following the pointer. A hover goes on
       to the scopes readout, as the brush's does. */
    if (!spacePanOverride && (selectCanvas->isDown() || selectionOwnsMouse())) {
        selectCanvas->move(event->position(), event->modifiers());
        setCursor(selectCanvas->cursor());
        if (selectCanvas->isDown()) return;
    }
    if (lightCanvas->isDown() || (!spacePanOverride && lightOwnsMouse())) {
        lightCanvas->move(event->position(), event->modifiers());
        setCursor(lightCanvas->cursor());
        if (lightCanvas->isDown()) return;
    }

    /* Mask edit drag. Linear: endpoint rotate+scale about centre, or translate. Radial: centre
       move, axis-handle resize, or outline rotate. */
    if (maskEditMode && maskDrag >= 0) {
        if (maskTool == 1) {                                // ---- Radial ----
            /* Mask-frame px throughout: the ellipse, its angle and rx/ry are defined in
               the geometry stage's input frame, not in what a crop leaves visible. */
            const QSizeF fr = maskNormFrameSize();
            const double bw = fr.width(), bh = fr.height();
            const QPointF ci(maskC.x()*bw, maskC.y()*bh);   // current centre, frame px
            const QPointF nCur = maskViewportToNorm(event->pos());
            const QPointF ip(nCur.x()*bw, nCur.y()*bh);
            if (maskDrag == 0) {                            // move
                const QPointF d = maskViewportToNorm(event->pos()) - maskMoveAnchorN;
                maskC = maskCAnchor + d;
            }
            else if (maskDrag == 5) {                       // rotate about centre
                const double cur = std::atan2(ip.y() - ci.y(), ip.x() - ci.x());
                maskAngle = maskAngleAnchor + (cur - maskGrabAngle) * 57.29577951308232;
            }
            else {                                          // resize a semi-axis (centre fixed)
                const double a = maskAngle * 0.017453292519943295;
                const double ca = std::cos(a), sa = std::sin(a);
                const double ddx = ip.x() - ci.x(), ddy = ip.y() - ci.y();
                const double lx =  ddx*ca + ddy*sa, ly = -ddx*sa + ddy*ca;   // un-rotated local px
                const bool xAxis = (maskDrag == 1 || maskDrag == 2);
                if (event->modifiers() & Qt::ShiftModifier) {
                    /* Proportional: scale BOTH semi-axes by the factor the grabbed one
                       moved through, measured against the shape at grab time. Frame px,
                       so an on-screen circle stays a circle even when W != H. */
                    const double ax0 = qMax(1.0, maskAxPxAnchor);
                    const double ay0 = qMax(1.0, maskAyPxAnchor);
                    const double s = xAxis ? qMax(2.0, std::abs(lx)) / ax0
                                           : qMax(2.0, std::abs(ly)) / ay0;
                    maskRx = qMax(2.0, ax0 * s) / bw;
                    maskRy = qMax(2.0, ay0 * s) / bh;
                }
                else if (xAxis) maskRx = qMax(2.0, std::abs(lx)) / bw;
                else            maskRy = qMax(2.0, std::abs(ly)) / bh;
            }
        }
        else if (maskIsBeam()) {                            // ---- Beam ----
            const QPointF n = maskViewportToNorm(event->pos());
            if (maskDrag == 0 || maskDrag == 1) maskBeamDragEnd(maskDrag, n);
            else if (maskDrag == 3 || maskDrag == 4) maskBeamDragWidth(n);
            else if (maskDrag == 5 || maskDrag == 6) maskBeamDragTaper(maskDrag, n);
            else {                                          // translate
                const QPointF d = n - maskMoveAnchorN;
                maskP1 = maskP1Anchor + d;
                maskP2 = maskP2Anchor + d;
            }
        }
        else {                                              // ---- Linear ----
            const QPointF n = maskViewportToNorm(event->pos());
            if (maskDrag == 0 || maskDrag == 1)             // rotate + set feather
                maskLinearDragEnd(maskDrag, n);
            else {                                          // translate
                const QPointF d = n - maskMoveAnchorN;
                maskP1 = maskP1Anchor + d;
                maskP2 = maskP2Anchor + d;
            }
        }
        viewport()->update();
        /* Live re-composite as the handle moves, THROTTLED like a brush stroke. The
           handles themselves are already redrawn on every move by the update() above;
           the emit is the expensive half (a proxy develop render of the whole scope
           stack), and developParamsChange's 0ms coalescer only collapses emits that
           land in the SAME event-loop turn -- a steady drag delivers one move per turn,
           so it rendered on every one. The release emit (mouseReleaseEvent) is
           unconditional, so the settled geometry is never a throttled approximation. */
        maskEmitLiveGeometry(LiveEmit::Handle);
        return;
    }
    /* Hover feedback while a mask tool is active (not dragging): a move cursor over a
       handle, the pipette for the Color Range sampler (pointing hand over a swatch). */
    if (!spacePanOverride && maskEditMode && !isLeftMouseBtnPressed) {
        if (maskTool == 3) {
            QVector<QRectF> rects; rangeSwatchRects(rects);
            bool onSwatch = false;
            for (const QRectF &r : rects) if (r.contains(event->pos())) { onSwatch = true; break; }
            setCursor(onSwatch ? Qt::PointingHandCursor : dropperCursor);
            /* Drive the sampling loupe: track the tip, hide once off the image. */
            rangeLoupeVp = event->pos();
            const QPointF n = maskViewportToNorm(event->pos());
            rangeLoupeOn = !onSwatch && (n.x() >= 0.0 && n.x() <= 1.0 &&
                                         n.y() >= 0.0 && n.y() <= 1.0);
            viewport()->update();
        }
        else if (maskIsSegmenter()) segUpdateHover(event->pos());
        else if (maskIsSelection() || maskIsLight()) {}         // set above
        else setCursor(maskHitTest(event->pos()) >= 0 ? Qt::OpenHandCursor : Qt::ArrowCursor);
    }

    /*
    if (isLeftMouseBtnPressed)
    qDebug() << "ImageView::mouseMoveEvent"
             << "isFit =" << isFit
             << "zoom =" << zoom
             << "zoomFit =" << zoomFit
             << "isScrollable =" << isScrollable
             << "isLeftMouseBtnPressed =" << isLeftMouseBtnPressed
             << "event->button() =" << event->button()
             << "zoomToggleOnRelease =" << zoomToggleOnRelease
             << "isMouseDrag =" << isMouseDrag
             //<< "prevPos =" << prevPos
             << "event->pos() =" << event->pos()
        ; //*/

    if (isLeftMouseBtnPressed) {
        if (G::isSlideShow) emit killSlideshow();
        /* While cropping the scene is enlarged so the canvas can be dragged under the fixed frame
           even at fit zoom (otherwise isScrollable would be false and the drag would do nothing). */
        if (isScrollable || cropActive()) {
            setCursor(Qt::ClosedHandCursor);
            int oldHSB = horizontalScrollBar()->value();
            int oldVSB = verticalScrollBar()->value();
            horizontalScrollBar()->setValue(horizontalScrollBar()->value() -
                                           (event->position().toPoint().x() - mouseDragPt.x()));
            verticalScrollBar()->setValue(verticalScrollBar()->value() -
                                          (event->position().toPoint().y() - mouseDragPt.y()));
            int hDelta = horizontalScrollBar()->value() - oldHSB;
            int vDelta = verticalScrollBar()->value() - oldVSB;
            if (!isMouseDrag) {
                if (qAbs(hDelta) > 0) isMouseDrag = true;
                if (qAbs(vDelta) > 0) isMouseDrag = true;
            }
            /*
            qDebug() << "ImageView::mouseMoveEvent"
                     << "hDelta =" << hDelta
                     << "vDelta =" << vDelta
                     << "isMouseDrag =" << isMouseDrag
                ; //*/
            mouseDragPt.setX(event->position().toPoint().x());
            mouseDragPt.setY(event->position().toPoint().y());

            /* Crop pan: the frame is fixed on screen and the image scrolls under it. Clamp the
               scroll so the image always covers the frame (you can't pan the crop off the image),
               then recompute cropN from the unchanged frame. */
            if (cropActive() && cropDrag < 0) {
                const QRectF imgVp =
                    mapFromScene(pmItem->mapToScene(pmItem->boundingRect())).boundingRect();
                const QRectF fb = cropFrameBBoxVp();   // frame, or the quad's bounding box
                qreal dx = 0, dy = 0;   // viewport px to move the image to re-cover the frame
                if      (imgVp.left()   > fb.left())   dx = fb.left()   - imgVp.left();
                else if (imgVp.right()  < fb.right())  dx = fb.right()  - imgVp.right();
                if      (imgVp.top()    > fb.top())    dy = fb.top()    - imgVp.top();
                else if (imgVp.bottom() < fb.bottom()) dy = fb.bottom() - imgVp.bottom();
                if (dx != 0) horizontalScrollBar()->setValue(
                                 horizontalScrollBar()->value() - qRound(dx));
                if (dy != 0) verticalScrollBar()->setValue(
                                 verticalScrollBar()->value() - qRound(dy));
                /* The frame/quad is fixed on screen; recompute the crop from it as the image moved. */
                if (cropWarp) for (int i = 0; i < 4; ++i) cropQuadN[i] = cropVpToN(cropQuadVp[i]);
                else          cropN = cropVpRectToN(cropFrameVp);
                cropEmitChanged();
            }
        }
    }
    else {
        if (G::isSlideShow) {
            if (event->pos() != prevPos) {
                setCursor(Qt::ArrowCursor);
                QTimer::singleShot(500, this, SLOT(hideCursor()));
            }
        }
    }

    /* What a click would select shows its border. The move goes on to the
       scopes readout. */
    if (event->buttons() == Qt::NoButton) {
        const bool was = itemCanvas->isOver();
        if (!spacePanOverride && showsItems()) itemCanvas->hoverAt(event->position());
        else itemCanvas->leave();
        if (itemCanvas->isOver()) setCursor(itemCanvas->cursor());
        else if (was) resetToolCursor();
    }

    /* Curves point picker: re-assert the selector cursor for the same reason the dropper
       and the Detail picker re-assert theirs (the base view resets it as the pointer
       moves over the canvas). Done HERE, after every other cursor decision above, and
       WITHOUT consuming the move: the pixel the click adds a point at is the one MW
       samples from the cursorImagePos emitted just below, so the hover must run to the
       end. Nothing between here and there can pan -- the press branch consumed the
       button, so isLeftMouseBtnPressed is false. */
    if (!spacePanOverride && curvePickOwnsMouse()) setCursor(Qt::CrossCursor);

    /* Develop scopes readout: map the cursor to the displayed pixmap and emit its normalized
       position (or "left the image" when outside). One pixmap-coordinate transform; the actual
       pixel sample + scope overlay happen on the receiving side (MW::onImageCursorPos). */
    if (pmItem->isVisible()) {
        QPointF n;
        if (displayedNormAt(event->pos(), n)) emit cursorImagePos(n.x(), n.y());
        else                                  emit cursorLeftImage();
    }

    prevPos = event->pos();
    event->ignore();

//    QGraphicsView::mouseMoveEvent(event);
}

void ImageView::mouseReleaseEvent(QMouseEvent *event)
{
    if (G::isLogger)
        G::log("ImageView::mouseReleaseEvent", "isScrollable =" + QVariant(isScrollable).toString());

    /* Last, whichever way this returns: a pan inside the crop frame is over. */
    const bool leftUp = event->button() == Qt::LeftButton;
    const auto insidePan = qScopeGuard([this, leftUp] { if (leftUp) endCropInsidePan(); });

    /* Consume the one-shot click-zoom suppression up front, so it is cleared no matter
       which of the early returns below this release takes (leaving it set would swallow
       the zoom on the NEXT click). See the white-balance branch in mousePressEvent. */
    const bool swallowClickZoom = suppressClickZoom;
    suppressClickZoom = false;

    if (colorSampleDrag) {
        const int number = colorSampleDrag;
        colorSampleDrag = 0;
        if (colorSampleMoving) emit colorSampleMoved(number, colorSampleDragAt, true);
        aimColorSample(event->pos());
        event->accept();
        return;
    }
    if (layerCanvas->isDragging()) {
        layerCanvas->release();
        if (layerCanvas->isActive()) setCursor(layerCanvas->cursor());
        event->accept();
        return;
    }
    if (itemCanvas->isDragging()) {
        /* A click on the selected text opens it. The button is up: only the caret is put
           there. */
        if (itemCanvas->drop(event->modifiers() & Qt::ControlModifier)) {
            pressInText(event->position());
            layerCanvas->release();
        }
        if (layerCanvas->isActive()) setCursor(layerCanvas->cursor());
        else if (itemCanvas->isOver()) setCursor(itemCanvas->cursor());
        else resetToolCursor();
        event->accept();
        return;
    }

    /* A Heal / Clone source drag finished: hand the dock the new offset (it records the
       edit and re-renders the heal from there). */
    if (spotEditMode && spotSourceDrag >= 0) {
        const int i = spotSourceDrag;
        spotSourceDrag = -1;
        setCursor(Qt::OpenHandCursor);
        if (i < spotSources.size()) emit spotSourceMoved(i, spotSources[i].offset);
        viewport()->update();
        return;
    }

    /* Spot removal, stroke finished. Spot (bare click) / Heal / Clone (drag): commit as
       one FillSpot immediately. Fill / Object: ACCUMULATE into the pending painted area
       (with this stroke's brush size + erase flag) -- Enter commits, Escape clears (see
       keyPressEvent); the dock then appends the FillSpot and re-renders (the replace
       engine heals it, see lamafill.cpp). */
    if (!spacePanOverride && spotEditMode && spotPainting) {
        spotPainting = false;
        if (spotStrokePts.size() >= 2) {
            if (FillSpotGeom::isPaintArea(spotReplaceMode)) {
                SpotPendingStroke st;
                st.size  = spotBrushSize / 100.0;
                st.erase = spotStrokeErase;
                st.pts   = spotStrokePts;
                spotPending.append(st);
                notifySpotPending();
            } else {
                std::vector<double> pts(spotStrokePts.begin(), spotStrokePts.end());
                emit spotStrokeCommitted(FillSpotGeom::toJson(
                    spotBrushSize / 100.0, spotFeather, pts, spotReplaceMode));
            }
        }
        spotStrokeErase = false;
        spotStrokePts.clear();
        viewport()->update();
        return;
    }

    if (!spacePanOverride && kaleidoActive() && kaleidoDrag >= 0) {
        kaleidoDrag = -1;
        isLeftMouseBtnPressed = false;
        setCursor(kaleidoHitTest(event->pos()) >= 0 ? Qt::OpenHandCursor : Qt::CrossCursor);
        emitEffectEdited(true);
        return;
    }
    /* Finish a level line: reduce its tilt to the nearest horizontal/vertical and emit
       angle (a delta added to the straighten). A too-short line is ignored. */
    if (!spacePanOverride && cropActive() && cropLevelMode) {
        cropLevelMode = false;
        syncUnfoldedFrameNeed();
        isLeftMouseBtnPressed = false;
        const bool wasDragging = cropLevelDragging;
        cropLevelDragging = false;
        cropUpdateHoverCursor(event->pos());   // still the level glyph while Cmd is held
        viewport()->update();
        const QPointF d = cropLevelP2 - cropLevelP1;
        if (wasDragging && QLineF(cropLevelP1, cropLevelP2).length() >= 12.0) {
            double ang = std::atan2(d.y(), d.x()) * 57.29577951308232;   // screen degrees
            double m = std::fmod(ang, 90.0);
            if (m >  45.0) m -= 90.0;
            if (m < -45.0) m += 90.0;
            emit levelAngleChanged(-m);   // rotate to cancel the tilt (sign verified in-app)
        }
        return;
    }

    /* End a crop gesture. The view transform is never touched, so there is no re-stage: just clear
       the drag and leave the image where the user left it (no zoom-toggle-on-release). The press
       never reached the base view, so there is no pan grab to release. */
    if (!spacePanOverride && cropActive() && isLeftMouseBtnPressed) {
        /* A free resize (handle or a newly drawn frame) that left the chosen ratio makes
           the crop "Custom": adopt the frame's own ratio here, so a later lock or flip
           honours what is on screen, and tell the Transform panel to show it. */
        const bool resized = (cropDrag >= 0 && cropDrag <= 7)
                             || (cropDrag == kCropDrawNew && cropDrawStarted);
        if (resized && !cropWarp && !cropAspectLocked) {
            const qreal r = cropFrameAspect();
            const qreal t = cropTargetAspect();
            if (r > 0.0 && (t <= 0.0 || qAbs(r / t - 1.0) > 0.005)) {
                cropAspect = r;
                cropAspectFlipped = false;
                cropFlipPrevN = cropFlipResultN = QRectF();
                emit cropAspectFreed();
            }
        }
        cropDrag = -1;
        cropDrawStarted = false;
        isLeftMouseBtnPressed = false;
        cropUpdateHoverCursor(event->pos());
        viewport()->update();
        cropEmitChanged();
        return;
    }

    /* Lasso and Marquee. */
    if (selectCanvas->isDown() && event->button() == Qt::LeftButton) {
        isLeftMouseBtnPressed = false;
        selectCanvas->release();
        if (selectCanvas->isActive()) setCursor(selectCanvas->cursor());
        return;
    }

    if (lightCanvas->isDown() && event->button() == Qt::LeftButton) {
        isLeftMouseBtnPressed = false;
        lightCanvas->release();
        setCursor(lightCanvas->cursor());
        return;
    }

    /* Segmenter click: a press and release within a few pixels adds the object under
       the pointer to the submask, or removes the selected one it is over. */
    if (!spacePanOverride && maskEditMode && maskIsSegmenter() && segPressed) {
        segPressed = false;
        if (event->button() == Qt::LeftButton
            && (event->pos() - segPressVp).manhattanLength() <= 4)
            segToggleAt(event->pos());
        return;
    }

    /* Finish an Object Mask perimeter stroke: composite it into the committed wall, add
       it to the stroke list, and persist {"size","strokes"}. MW::ensureObjectMask (via
       paramsChanged) rasterizes the perimeter, fills it if closed, and SAM-refines the
       fill to the object edge; an open perimeter yields no coverage yet. */
    if (!spacePanOverride && maskEditMode && maskIsObject() && maskObjDrawing) {
        maskObjDrawing = false;
        emit maskStrokeStateChanged(false);      // Opt goes back to meaning subtract
        isLeftMouseBtnPressed = false;
        BrushStamp::composite(maskBrushMain.data(), maskBrushStroke.data(),
                              size_t(maskBrushW) * maskBrushH, 1.0, maskBrushErase);
        std::fill(maskBrushStroke.begin(), maskBrushStroke.end(), 0.0f);
        if (maskStrokePts.size() >= 2) {
            QJsonArray pts;
            for (double v : maskStrokePts) pts.append(v);
            QJsonObject stroke;
            stroke["pts"]   = pts;
            stroke["size"]  = maskBrushSize;
            stroke["erase"] = maskBrushErase;
            maskBrushStrokesJson.append(stroke);
        }
        /* Refit the box to the committed strokes (the live one's pad was generous) and
           re-evaluate closure there: the same raster ObjectTrace::build gives the
           render, so the color shown is the Build Mask decision. */
        maskBrushW = maskBrushH = 0;
        objEnsureBuffers();
        objNotifyPending();             // Build Mask waits; nothing is emitted until then
        viewport()->update();
        return;
    }

    /* Finish a brush stroke: composite it into the committed mask, append it to the stroke list,
       and persist the updated paramsJson (which triggers the masked re-render in stage 3). */
    if (!spacePanOverride && maskEditMode && maskTool == 2 && maskPainting) {
        maskPainting = false;
        maskBrushVeilStale = true;      // keep the local preview up until MW's veil catches up
        emit maskStrokeStateChanged(false);      // Opt goes back to meaning subtract
        isLeftMouseBtnPressed = false;
        const double flow = qBound(0.0, maskBrushFlow, 100.0) / 100.0;
        BrushStamp::composite(maskBrushMain.data(), maskBrushStroke.data(),
                              size_t(maskBrushW) * maskBrushH, flow, maskBrushErase);
        std::fill(maskBrushStroke.begin(), maskBrushStroke.end(), 0.0f);
        if (maskStrokePts.size() >= 2) {
            maskBrushStrokesJson.append(brushStrokeJson());
            /* Unconditional (the mid-stroke emit is throttled), so the settled render is
               built from the whole stroke, not from the last live tick. */
            emit maskGeometryChanged(brushParamsJson(false));
        }
        maskStrokeLiveClock.invalidate();
        brushRebuildPreview();
        viewport()->update();
        return;
    }

    /* Finish a mask-handle drag: persist the new geometry (the dock writes it into the
       component). */
    if (!spacePanOverride && maskEditMode && maskDrag >= 0) {
        maskDrag = -1;                    // clears `live` for a pending trailing emit
        isLeftMouseBtnPressed = false;
        maskStrokeLiveClock.invalidate();
        /* Unconditional (the mid-drag emits are throttled), so the settled render is
           built from where the handle actually landed, not the last live tick. */
        emit maskGeometryChanged(maskParamsJson());
        return;
    }

    /* rubberband
    if (isRubberBand) {
        setCursor(Qt::ArrowCursor);
        QRect rb = rubberBand->geometry();
        rubberBand->hide();
        QPoint p0 = mapToScene(rb.topLeft()).toPoint();
        QPoint p1 = mapToScene(rb.bottomRight()).toPoint();
        QRect r(p0, p1);
        QPixmap pm = pmItem->pixmap().copy(r);
        isRubberBand = false;
        QPixmap tile;
        PatternDlg *patternDlg = new PatternDlg(this, pm, tile, tileName);
        patternDlg->exec();
        QBuffer buffer(&tileBa);
        buffer.open(QIODevice::WriteOnly);
        tile.save(&buffer, "PNG");
        qDebug() << "ImageView::mouseReleaseEvent" << "new tile";
        // emit newTile();
        return;
    }
//    */

    // prevent zooming when right click for context menu
    if (event->button() == Qt::RightButton) {
        return;
    }

    // prevent zooming when forward and back buttons
    if (event->button() == Qt::BackButton || event->button() == Qt::ForwardButton) return;

    isLeftMouseBtnPressed = false;
    /* A Space pan under the crop frame moved the crop: commit where it landed. */
    if (cropActive()) cropEmitChanged();

    // prevent zooming if release is outside the ImageView area
    /*
    qDebug() << "ImageView::mouseReleaseEvent"
             << "viewport()->rect() =" << viewport()->rect()
             << "event->pos() =" << event->pos()
             << "viewport()->rect().contains(event->pos()) =" << viewport()->rect().contains(event->pos())
        ; //*/
    if (!viewport()->rect().contains(event->pos())) return;

    /* A Develop tool owns the canvas: a tool click (e.g. deleting a spot pin) must NOT
       fall through to the loupe's click-to-toggle-zoom / pan. (Skipped while Space is
       held so the override's zoom/pan runs.) swallowClickZoom covers the tools that
       DISARM on the press, whose mode flag is already clear by now. */
    if (!spacePanOverride && (developToolActive() || swallowClickZoom)) {
        event->accept();
        return;
    }

    // zoom > zoomFit (set in scale)
    if (isScrollable) setCursor(Qt::OpenHandCursor);
    else setCursor(Qt::ArrowCursor);

    // Amount of movement px
    int px = qMax(qAbs(mousePressPt.x() - event->position().toPoint().x()), qAbs(mousePressPt.y() - event->position().toPoint().y()));

    // Delay between mouse press and release ms
    int ms = mouseMovementElapsedTimer->elapsed();

    if (isMouseDrag && px < 10 && ms < 200) isMouseDrag = false;

    /*
    qDebug() << "ImageView::mouseReleaseEvent"
             << "px =" << px
             << "ms =" << ms
             << "isMouseDrag =" << isMouseDrag
        ;
    //*/

    /* A click on an annotation selects it, and its layer, with Cmd / Ctrl one more or
       one less, and does not zoom. A pan of a few pixels is still a click. */
    if (event->button() == Qt::LeftButton && itemCanvas->isPressed()) {
        if (isMouseDrag && px >= 4) itemCanvas->cancel();
        else itemCanvas->release(event->position(),
                                 event->modifiers() & Qt::ControlModifier);
        if (itemCanvas->isOver()) setCursor(itemCanvas->cursor());
        QGraphicsView::mouseReleaseEvent(event);
        return;
    }

    bool isZoomToggle = event->modifiers() == Qt::NoModifier;

    if (!isMouseDrag && isZoomToggle) {
        // prevent pan to predictive focus when click on ImageView
        isLocalMouseClick = true;
        zoomToggle();
    }

    QGraphicsView::mouseReleaseEvent(event);
}

// DRAG AND DROP

void ImageView::dragEnterEvent(QDragEnterEvent *event)
{
/*
    Empty function required to propagate drop event (not sure why)
*/
    if (G::isLogger) G::log("ImageView::dragEnterEvent");
    //qDebug() << "ImageView::dragEnterEvent";
}

QString ImageView::diagnostics()
{
    if (G::isLogger) G::log("ImageView::diagnostics");
    QString reportString;
    QTextStream rpt;
    rpt.setString(&reportString);
    rpt << Utilities::centeredRptHdr('=', "ImageView Diagnostics");
    rpt << "\n";
    rpt << "\n" << "pmItem->pixmap().width() = " << pmItem->pixmap().width();
    rpt << "\n" << "pmItem->pixmap().height() = " << pmItem->pixmap().height();
    rpt << "\n" << "isBusy = " << G::s(isBusy);
    rpt << "\n" << "shootingInfo = " << G::s(infoText);
    rpt << "\n" << "infoOverlayFontSize = " << G::s(infoOverlayFontSize);
    rpt << "\n" << "currentImagePath = " << G::s(currentImagePath);
    rpt << "\n" << "shown path = " << G::s(loupeShown.path());
    rpt << "\n" << "shown kind = " << loupeShown.stateName();
    rpt << "\n" << "firstImageLoaded = " << G::s(G::isFirstImageNewInstance);
    rpt << "\n" << "classificationBadgeDiam = " << G::s(classificationBadgeDiam);
    rpt << "\n" << "cursorIsHidden = " << G::s(cursorIsHidden);
    rpt << "\n" << "moveImageLocked = " << G::s(moveImageLocked);
    rpt << "\n" << "isZoom = " << G::s(isScrollable);
    rpt << "\n" << "isFit = " << G::s(isFit);
    rpt << "\n" << "isMouseDrag = " << G::s(isMouseDrag);
    rpt << "\n" << "isTrackpadScroll = " << G::s(isTrackpadScroll);
    rpt << "\n" << "isLeftMouseBtnPressed = " << G::s(isLeftMouseBtnPressed);
    rpt << "\n" << "isMouseDoubleClick = " << G::s(isMouseDoubleClick);
    rpt << "\n" << "scrollCount = " << G::s(scrollCount);
    rpt << "\n" << "zoomFit = " << G::s(zoomFit);
    rpt << "\n" << "zoomInc = " << G::s(zoomInc);
    rpt << "\n" << "zoomMin = " << G::s(zoomMin);
    rpt << "\n" << "scrl.hVal = " << G::s(scrl.hVal);
    rpt << "\n" << "scrl.hMax = " << G::s(scrl.hMax);
    rpt << "\n" << "scrl.hMin = " << G::s(scrl.hMin);
    rpt << "\n" << "scrl.hPct = " << G::s(scrl.hPct);
    rpt << "\n" << "scrl.vVal = " << G::s(scrl.vVal);
    rpt << "\n" << "scrl.vMax = " << G::s(scrl.vMax);
    rpt << "\n" << "scrl.vMin = " << G::s(scrl.vMin);
    rpt << "\n" << "scrl.vPct = " << G::s(scrl.vPct);
    rpt << "\n" << "scrollPct = " << G::s(scrollPct.x()) << "," << G::s(scrollPct.y());
    rpt << "\n" << "mousePressPt = " << G::s(mousePressPt.x()) << "," << G::s(mousePressPt.y());
    rpt << "\n" << "preview = " << G::s(preview.width()) << "," << G::s(preview.height());
    rpt << "\n" << "full = " << G::s(full.width()) << "," << G::s(full.height());

    rpt << "\n\n" ;
    return reportString;
}

void ImageView::exportImage()
{
    if (G::isLogger) G::log("ImageView::exportImage");
    QImage image = grab().toImage();
}

// COPY AND PASTE

void ImageView::copyImage()
{
    if (G::isLogger) G::log("ImageView::copyImage");
    qDebug() << "ImageView::copyImage";
    QPixmap pm = pmItem->pixmap();
    /* Mid-develop-drag the item holds a screen-resolution proxy. The clipboard must get
       the image at its real size, so stretch it back -- the same thing the render path
       did inline before ScaledPixmapItem made the upscale unnecessary on screen. */
    if (!pm.isNull() && pmItem->isScaled())
        pm = pm.scaled(pmItem->displaySize(), Qt::IgnoreAspectRatio,
                       Qt::SmoothTransformation);
    if (pm.isNull()) {
        QImage cached;
        if (icd->get(dm->currentKey, cached)) {     // one locked lookup; never null
            pm = QPixmap::fromImage(cached);
        }
        else {
            QString msg = "Could not copy the current image to the clipboard";
            G::popup->showPopup(msg, 1500);
            return;     // not "Copied": the clipboard would get an empty pixmap
        }
    }
    QApplication::clipboard()->setPixmap(pm, QClipboard::Clipboard);
    QString msg = "Copied current image to the clipboard";
    G::popup->showPopup(msg, 1500);
}
