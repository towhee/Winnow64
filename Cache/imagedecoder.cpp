#include "imagedecoder.h"
#include "File/netfetch.h"
#include "Cache/pipelinecounters.h"
#include "Utilities/fileops.h"
#include "Utilities/versionkey.h"
#include "Utilities/cloudroots.h"
#include "Cache/devpreviewcache.h"
#include "Main/global.h"
#include "Image/decodereason.h"
#include "Metadata/previewturn.h"
#include "ImageFormats/Raw/rawformat.h"
#include "ImageFormats/Raw/pmridcache.h"
#include "ImageFormats/Dng/dng.h"
#include "ImageFormats/Jxl/jxl.h"
#include "Develop/develop.h"
#include "Develop/inputtransform.h"
#include "Develop/outputtransform.h"
#include "Develop/workingimagecache.h"
#include "Main/devpreviewpolicy.h"
#include <memory>

#ifdef Q_OS_MAC
// Defined in Image/thumb_mac.mm — fast HEIC primary-image decode via ImageIO.
bool macImageIOImage(const QString &fPath, QImage &out);
// Defined in Image/thumb_mac.mm — largest embedded preview only (no raw render).
bool macImageIOEmbeddedPreview(const QString &fPath, QImage &out);
#endif

ImageDecoder::HarvestHook ImageDecoder::harvestHook;

/*
   This class decouples the asyncronous image reading (in CacheImage) from the synchronous
   image decoding, which is executed in multiple ImageDecoder threads.

   CacheImage::decode receives the file information and metadata.  Depending on the type of
   image, either a QByteArray buffer is loaded (JPG and other Qt library formats), the QFile
   is mapped to memory (TIF) or the file path is used (HEIC).  Using a buffer or mapping the
   QFile improves performance.  ImageDecoder::run is started.

   The appropriate decoder: decodeJpg, decodeTif, decodeHeic or decodeUsingQt is called.  The
   resulting QImage rotation and color manage are checked.  Done is emitted, signalling
   ImageCache::fillCache, where the QImage is inserted into the Image cache, and if there are
   still more images to cache, CacheImage is called and the cycle continues.

   decode
   load

*/

ImageDecoder::ImageDecoder(int id,
                           DataModel *dm,
                           Metadata *metadata)
    : QObject(nullptr)
{
    if (isDebug) G::log("ImageDecoder::ImageDecoder", "Thread " + QString::number(id));


    threadId = id;
    // status = Status::Ready;
    fPath = "";
    rowKey = "";
    sfRow = -1;
    instance = 0;
    this->dm = dm;
    this->metadata = metadata;
    isDebug = false;
    isLog = false;

    connect(this, &ImageDecoder::setValKey, dm, &DataModel::setValKey, Qt::QueuedConnection);
}

ImageDecoder::~ImageDecoder()
{
    stop();
}

void ImageDecoder::stop()
{
    QString fun = "ImageDecoder::stop";
    if (isDebug)
    {
        qDebug().noquote()
            << fun.leftJustified(50);
    }

    abort.storeRelease(1);
}

bool ImageDecoder::quit()
{
    abort.storeRelease(0);
    // status = Status::Abort;
    fPath = "";
    rowKey = "";
    // QImage blank;
    // image = QImage();
    sfRow = -1;
    return false;
}

void ImageDecoder::abortProcessing()
{
    QString fun = "ImageDecoder::abortProcessing";
    if (G::isLogger)
        G::log(fun, "id = " + QString::number(threadId));
    if (isDebug)
    {
        qDebug().noquote()
        << fun.leftJustified(50);
    }

    // Non-blocking: set the atomic abort flag and return. The decoder thread
    // checks this flag at its iteration points and will quiesce on its own.
    // The previous wait-on-condition pattern held the decoder's mutex from a
    // foreign thread (the imageCache thread), creating a double-lock hazard
    // with this decoder's own setIdle/setBusy under load. Late results from
    // an in-flight decode are filtered downstream by the instance check.
    abort.storeRelease(1);

    if (G::isLogger)
        G::log(fun, "id = " + QString::number(threadId) + " aborted.");
}

void ImageDecoder::setIdle(bool v)
{
    QMutexLocker lock(&mutex);
    if (idle == v) return;
    idle = v;
}

bool ImageDecoder::isRunning() const
{
    return running.loadRelaxed();
}

void ImageDecoder::captureModeSettings()
{
/*
    THE SETTINGS A DECODE CHOOSES ITS PIXELS BY, READ ONCE. They are GUI-thread globals
    that the user can change at any moment (D, the Edit source, the preview source), and
    load() consulted them at three separate points: a toggle mid-decode could produce
    an image that matched neither the old settings nor the new (C26). Whatever is read
    here is what this decode means; ImageCache's generation discards it if a reload has
    happened since it was dispatched (Documentation 4.4.13).
*/
    modeDevelop = G::operationMode == G::OperationMode::Develop;
    useRawAtStart = G::useRaw;
    previewDeveloped = G::previewSource == G::PreviewSource::Developed;
}

void ImageDecoder::decode(int row, int instance, QString key)
{
    /*  Fresh per decode: geometry fetched for one row must never be read for
        the next one. */
    haveGeoMeta = false;
    rawRender.reset();             // a cache decode knows no recipe: the default renderer

    abort.storeRelease(0);
    sfRow = row;                   // set early so fillCache has valid row
    this->instance = instance;
    captureModeSettings();

    /*  NEVER THE PROXY FROM THIS THREAD. Every column below used to be read through
        dm->sf->index(sfRow, ...), and QSortFilterProxyModel builds its mapping LAZILY:
        when the GUI thread's filterChange had just invalidated it, the first index()
        call on each decoder thread rebuilt it -- a stable_sort of every row. At 148,567
        rows that was ~18 decoder threads each sorting the whole model at once, all
        contending on RowStore's QReadWriteLock with the GUI thread's own sort, which
        then took over 20 s to clear a one-item filter (sampled 2026-09-24). It was also
        a data race on the proxy's private mapping. The snapshot is immutable and is
        what the ImageCache chose this row from, so the row means the same thing here. */
    /*  NOT GATED ON dm->sf->isSuspended(). That guard dates from when this function read
        the live proxy; since the snapshot it protects nothing. Worse, it reported
        Status::Failed, which okToDecode treats as TERMINAL: a filter edit or category
        rebuild that suspended the proxy for a moment failed every decode in flight and
        blacklisted those rows for the rest of the folder -- the current image among them,
        so the loupe went blank and stayed blank (2026-10-06, 95 rows on an OM-1 card).

        A row missing from the snapshot means the model changed under the request, which
        is transient too: Abort leaves the row retry-eligible. */
    const ProxySnapshotPtr snap = dm->proxySnapshot();
    if (key.isEmpty() && (!snap || !snap->contains(row))) {
        dmRow = -1;
        status = Status::Abort;
        errMsg = "Row out of range.";
        setIdle();
        emit done(threadId, int(status), sfRow, QImage(), QString(), 0, G::CacheNone);
        return;
    }

    QElapsedTimer t;
    t.start();

    setBusy();

    status = Status::Undefined;
    dmRow = snap ? snap->dmRow(sfRow) : -1;
    /*  The snapshot holds the row KEY. For a version (virtual copy) that is not a file:
        the pixels come from its source (fPath), the result is cached and reported under
        the key (rowKey). See Utilities/versionkey.h.

        THE KEY IMAGECACHE CHOSE, when it says (4.4.18). This decoder used to look the
        row up again in whatever snapshot was current when it ran, and after a re-sort
        or a filter since the dispatch that was another image: decoded, and cached
        under its own key, while the image the cache wanted stayed "caching". */
    rowKey = key.isEmpty() ? snap->path(sfRow) : key;
    /*  dmVal reads the live model by row. The snapshot's row is right only until a
        removal shifts the model, so trust it only while it still holds the key, else
        follow the key (4.4.15). A key that left the model has nothing to decode. */
    dmRow = dm->rowForKey(dmRow, rowKey);
    if (dmRow < 0) {
        status = Status::Abort;
        errMsg = "Row left the model.";
        setIdle();
        emit done(threadId, int(status), sfRow, QImage(), rowKey, 0, G::CacheNone);
        return;
    }
    fPath = VersionKey::sourceOf(rowKey);
    image = QImage();
    loadedFromDevPreview = false;
    errMsg = "";
    if (isLog || G::isLogger) G::log("ImageDecoder::decode", "sfRow = " + QString::number(sfRow));

    QString fun = "ImageDecoder::decode";
    if (isDebug)
    {
        qDebug().noquote()
            << fun.leftJustified(50)
            << "decoder" << QVariant(threadId).toString().leftJustified(3)
            << "row =" << QString::number(sfRow).leftJustified(4)
            << fPath;
    }

    // instance check
    if (instance != dm->instance) {
        status = Status::InstanceClash;
        errMsg = "Instance clash.  New folder selected, processing old folder.";
        PipelineCounters::noteClash("ImageDecoder::decode");
        G::issueDedup("Comment", errMsg, "ImageDecoder::run", sfRow, fPath);
        setIdle();
        emit done(threadId, int(status), sfRow, QImage(), rowKey, 0, G::CacheNone);
        if (isDebug)
        {
            QString fun = "ImageDecoder::decode instance clash";
            qDebug().noquote()
                << fun.leftJustified(50)
                << "decoder" << QVariant(threadId).toString().leftJustified(3)
                << "sfRow =" << QString::number(sfRow).leftJustified(4)
                << "errMsg =" << errMsg
                << "decoder[id]->fPath =" << fPath
                ;
        }
        return;
    }

    // decode
    if (!abort.loadAcquire() && load()) {
        // if (isDebug) G::log("ImageDecoder::run (if load)", "Image width = " + QString::number(image.width()));
        if (isDebug)
        {
            QString fun = "ImageDecoder::decode loaded";
            qDebug().noquote()
                << fun.leftJustified(50)
                << "decoder" <<  QString::number(threadId).leftJustified(3)
                << "row =" <<  QString::number(sfRow).leftJustified(4)
                << "DecoderToUse:" << decodersText.at(decoderToUse)
                << "ms =" << t.elapsed()
                << fPath;
        }
        /* A devPreview is already oriented, cropped and developed (see loadDevPreview),
           so both of these would be a second application. */
        if (!loadedFromDevPreview) {
            if (metadata->rotateFormats.contains(ext) && !abort.loadAcquire()) rotate();
            if (!abort.loadAcquire()) applyDevelop();
            /* Oriented, still in the file's own space: what a harvest keeps. */
            if (!abort.loadAcquire()) offerHarvest(t.elapsed());
        }
        if (!abort.loadAcquire()) colorManage();     // always on (2026-10-26)
        if (loadedFromDevPreview && !image.isNull()) tagDevPreviewDisplaySize();
        if (image.isNull()) status = Status::Failed;
    }
    else {
        if (isDebug)
        {
            QString fun = "ImageDecoder::decode load failed";
            qDebug() << fun.left(50)
                     << "row =" << sfRow
                     << "status =" << statusText.at(status)
                     << "errMsg =" << errMsg
                     << fPath
                ;
        }
    }

    setIdle();

    nsToDecode = t.nsecsElapsed();

    /*
    qDebug() << fun.left(50)
             << "row =" << sfRow
             << "nsToDecode =" << nsToDecode
             << fPath
        ;//*/

    emit setValKey(rowKey, G::NSImageColumn, nsToDecode, instance,
                   "ImageDecoder::decode");

    emit done(threadId, int(status), sfRow, image, rowKey, nsToDecode, cacheSource());
}

int ImageDecoder::cacheSource() const
{
/*
    What this decode put in the image, for the thumbnail cache badge (G::CacheSource).
    developApplied covers a devPreview, the sensor path and an edited non-raw; a sensor
    decode of an identity recipe is still Winnow's render, not the camera's JPEG.
*/
    if (image.isNull()) return G::CacheNone;
    if (developApplied || decoderToUse == Raw) return G::CacheDeveloped;
    return G::CacheOriginal;
}

bool ImageDecoder::loadDevPreview()
{
/*
    Serve the cached developed preview (devPreview) for this image instead of decoding the
    image file. This is what makes browsing a folder of developed RAWs as fast as browsing
    JPEGs: the developed picture is already on disk at sensor resolution, so there is no
    demosaic, no develop pipeline and no float buffer -- just a JPEG decode.

    ONLY OUTSIDE DEVELOP MODE. In Develop the loupe must show the live render of the recipe
    being edited, which the cached preview is by definition one step behind. The devPreview
    is still used there, but as the interim placeholder during the sensor decode
    (MW::devPreview), not as the cached image.

    ONLY IN Developed PREVIEW SOURCE. With G::previewSource == Original the user has asked
    for the as-shot picture, so a developed one would be the wrong answer.

    NEVER FOR AN INDEPENDENT DECODE. Focus stacking and the other independent callers need
    the actual image, at full fidelity, not a JPEG of a display-referred render.

    KEYED ON THE RECIPE. G::DevPreviewKeyColumn holds the hash of the recipe in the image's
    sidecar (Metadata::parseSidecar). The cache returns a hit only when its stored hash
    matches, so an edit made by another Winnow instance, another machine or another
    application can never show stale pixels here -- it misses and the file is decoded.

    The pixels arrive already EXIF-rotated, cropped and developed (developCompositeStack
    applies all three), in sRGB, so the caller must not rotate or develop them again --
    loadedFromDevPreview says so.

    A HARVESTED preview ('S' key, MW::harvestDevPreview) is the exception to two of those
    rules. It is the file's OWN picture, kept because the file is slow to decode, so it
    is served whatever Show Edits says (Original and Developed are the same picture), and
    it is in Display P3, not sRGB -- colorManage reads that from the JPEG's profile.
*/
    if (isIndependent) return false;
    if (modeDevelop) return false;
    if (!previewDeveloped && !DevPreviewPolicy::sourceRenderFormat(ext)) return false;

    const QString key = devPreviewKeyFor(dmVal(G::DevPreviewKeyColumn).toString(),
                                         rowKey, fPath, ext);
    if (key.isEmpty()) return false;
    const bool harvested = key.startsWith('S');
    if (!previewDeveloped && !harvested) return false;

    /* By row KEY, the default render included: an unedited version's default render is
       its own entry, not the source's. The cache holds ONE entry per path, so once the
       master is edited the source's slot holds the master's recipe and an unedited
       version reading it there always missed -- showing the camera JPEG in Browse while
       Develop showed the default renderer (e.g. Apple Raw 9). */
    const QByteArray jpg = DevPreviewCache::instance().get(rowKey, key.toLatin1());
    if (jpg.isEmpty()) return false;          // no preview, or one for an older recipe

    if (!image.loadFromData(jpg, "JPG") || image.isNull()) return false;

    /* A harvest is written in Display P3 with the profile embedded; should the profile
       ever not survive the JPEG round trip, the key still says what the space is. */
    if (harvested && !image.colorSpace().isValid())
        image.setColorSpace(QColorSpace(QColorSpace::DisplayP3));

    loadedFromDevPreview = true;
    /* The recipe is already in these pixels -- for a developed preview. A harvest has
       no recipe: it is the original picture (G::CacheOriginal for the badge). */
    developApplied = !harvested;
    decoderToUse = DevPreview;
    status = Status::Success;
    return true;
}

void ImageDecoder::tagDevPreviewDisplaySize()
{
/*
    A devPreview is not always full size: an Auto-settings batch writes a REDUCED one
    (~2560 px) and the "Developed preview size" preference can cap it. Shown at its own
    pixel size, a 2560 px stand-in for an 8672 px Sony ILCE-1M2 frame made fit read 72%
    instead of 21% and "100%" a 3.4x under-zoom. The displayed size (oriented, then
    cropped -- G::CroppedDimensionsColumn) says what it stands for. Only when the aspect
    agrees, so a stale column (a recipe the row has not caught up with) cannot stretch
    the picture. After colorManage, which may replace the QImage.
*/
    DevPreviewCache::tagDisplaySize(image, dmVal(G::CroppedDimensionsColumn).toString());
}

QString ImageDecoder::devPreviewKeyFor(const QString &baseKey, const QString &rowKey,
                                       const QString &fPath, const QString &ext)
{
    if (baseKey.isEmpty()) {
        /* No develop recipe. For a raw that Winnow can demosaic there may still be a
           cached DEFAULT RENDER -- the pipeline run with identity adjustments -- and
           serving it is the whole point of building those: the loupe shows Winnow's
           rendering of the raw without a demosaic, instead of the camera's embedded JPEG.

           Synthesized, not read: the key column is filled from the sidecar, and an
           unedited image has no sidecar to fill it from. defaultRenderKey hashes the
           renderer, so switching raw engine or auto-denoise misses here rather than
           serving pixels built under the old setting.

           Any other format has none: its file already IS the default render. */
        /* A slow non-raw may have a HARVESTED preview (MW::harvestDevPreview): its own
           pixels, kept so the next visit is a JPEG decode. */
        if (DevPreviewPolicy::sourceRenderFormat(ext))
            return Metadata::sourceRenderKey(fPath);
        if (!RawFormat::HasSensorDecoder(ext)) return QString();
        return Metadata::defaultRenderKey(fPath);
    }
    /* The column holds the BASE key (it outlives a build in the catalog); fold in this
       format's decoder revision so a decoder fix misses the old pixels. */
    return Metadata::renderKey(baseKey, rowKey);
}

bool ImageDecoder::ensureDecodeGeometry(int sfRow, ImageMetadata &geo)
{
/*
    Read this image's header for the decode geometry a row served from the local
    index does not have. Returns it in geo for the caller's own decode, and
    publishes it to the scratch columns so the NEXT decode of the same row finds
    it and skips this entirely -- scrolling back and forth re-enters the same
    rows, so that second half is not incidental.

    DECODER THREAD, and it stays that way: the read uses a LOCAL Metadata rather
    than the shared one the loader threads are using, and the model writes go
    through a queued setValKey, by row key (see below).
*/
    if (!dm || sfRow < 0) return false;
    const QString fPath = dmVal(G::PathColumn, G::SourcePathRole).toString();
    if (fPath.isEmpty()) return false;
    const QFileInfo fi(fPath);
    if (!fi.exists()) return false;

    /*  isRemote = true: this is not the live folder-load read, so the instance
        check that rejects a stale one must not reject it. */
    if (!metadata->loadImageMetadata(fi, -1, dm->instance, true, true, false, true,
                                     "ImageDecoder::ensureDecodeGeometry", true))
        return false;
    geo = metadata->m;

    /*  BY ROW KEY, AND UNDER THIS DECODE'S INSTANCE. sfRow is a row of the proxy
        snapshot this decode was dispatched from, which can lag the live proxy by any
        number of rows; published by sfRow, the geometry landed on a NEIGHBOUR, whose next
        decode then read raw sensor data as its embedded JPG and latched Status::Invalid
        (blank loupe, 2026-11-10). And dm->instance read here, rather than the instance
        the decode began under, let a write that outlived a sort or filter through the
        guard. See DataModel::setValKey. */
    const QString src = "ImageDecoder::ensureDecodeGeometry";
    emit setValKey(rowKey, G::OffsetFullColumn, geo.offsetFull, instance, src);
    emit setValKey(rowKey, G::LengthFullColumn, geo.lengthFull, instance, src);
    emit setValKey(rowKey, G::OffsetThumbColumn, geo.offsetThumb, instance, src);
    emit setValKey(rowKey, G::LengthThumbColumn, geo.lengthThumb, instance, src);
    emit setValKey(rowKey, G::samplesPerPixelColumn, geo.samplesPerPixel, instance, src);
    emit setValKey(rowKey, G::isBigEndianColumn, geo.isBigEnd, instance, src);
    emit setValKey(rowKey, G::ifd0OffsetColumn, geo.ifd0Offset, instance, src);
    emit setValKey(rowKey, G::ICCBufColumn, geo.iccBuf, instance, src);
    emit setValKey(rowKey, G::WidthOrigPreviewColumn, geo.widthOrigPreview, instance, src);
    emit setValKey(rowKey, G::HeightOrigPreviewColumn, geo.heightOrigPreview, instance, src);
    return true;
}

bool ImageDecoder::ensureIndependentGeometry()
{
/*
    The INDEPENDENT twin of ensureDecodeGeometry.

    An independent decode is handed a whole ImageMetadata (DataModel::imMetadata), and for
    a row the CATALOG hydrated from the local index the decode geometry in it is empty --
    the index stores what is displayed and searched, not what is needed to decode, and
    imMetadata copies the scratch columns that were never written. The embedded-JPG
    fallback then has nowhere to seek to, so the decode fails on a file that opens
    perfectly well from its own folder, where the metadata pass had read the header.

    A LOCAL Metadata, because the one this decoder was handed belongs to MW and the GUI
    thread is using it -- parser state (the IFD hash, its own ImageMetadata) cannot be
    shared across threads. The cache-mode decoders each own theirs for the same reason.

    Nothing is published back to the model: an independent decode has no sfRow. Repeating
    the walk on a second independent decode of the same image costs one header read
    against the demosaic or the render it is part of.
*/
    if (isLog || G::isLogger) G::log("ImageDecoder::ensureIndependentGeometry", fPath);
    if (fPath.isEmpty()) return false;
    const QFileInfo fi(fPath);
    if (!fi.exists()) return false;

    /*  isRemote = true: this is not the live folder-load read, so the instance check that
        rejects a stale one must not reject it. */
    Metadata meta;
    if (!meta.loadImageMetadata(fi, -1, dm ? int(dm->instance) : 0, true, true, false, true,
                                "ImageDecoder::ensureIndependentGeometry", true))
        return false;

    const ImageMetadata &geo = meta.m;
    indMeta.offsetFull = geo.offsetFull;
    indMeta.lengthFull = geo.lengthFull;
    indMeta.offsetThumb = geo.offsetThumb;
    indMeta.lengthThumb = geo.lengthThumb;
    indMeta.samplesPerPixel = geo.samplesPerPixel;
    indMeta.isBigEnd = geo.isBigEnd;
    indMeta.ifd0Offset = geo.ifd0Offset;
    indMeta.widthOrigPreview = geo.widthOrigPreview;
    indMeta.heightOrigPreview = geo.heightOrigPreview;
    if (indMeta.iccBuf.isEmpty()) indMeta.iccBuf = geo.iccBuf;
    /*  The SENSOR geometry too. A raw decoder that cannot self-walk its container falls
        back to the embedded preview without it -- the same silent downgrade, one stage
        earlier. */
    if (!indMeta.rawInfo.isValid() && geo.rawInfo.isValid()) indMeta.rawInfo = geo.rawInfo;
    return true;
}

bool ImageDecoder::load()
{
    /*  THE ROW MAY HAVE NO DECODE GEOMETRY. When its metadata came from the local
        index (G::useIndexMetadata) the segment offsets were never read -- the
        catalog stores what is displayed and searched, not what is needed to
        decode -- and the scratch columns read back INVALID rather than zero,
        which is what makes the gap detectable at all.

        Reading the header HERE rather than at load time is the whole trade:
        this thread is about to open the file and decode it anyway, so the walk
        is one extra pass over a header already being paged in, and it is paid
        only for the rows the user actually opens rather than for every row in
        the folder.

        The values are used from geo for THIS decode and also published to the
        scratch columns for the next one -- those writes are queued to the GUI
        thread and have NOT landed by the time this function reads anything, so
        the two are not interchangeable and geo is the one that must be read. */
    if (!isIndependent && dm && sfRow >= 0
        && !dmVal(G::OffsetFullColumn).isValid()) {
        haveGeoMeta = ensureDecodeGeometry(sfRow, geoMeta);
    }

/*
    Loads a full size preview into a QImage.  It is invoked from ImageCache::fillCache.
    NOTE: calls to metadata and dm to not appear to impact performance.
*/
    if (isLog || G::isLogger) G::log("ImageDecoder::load",
               "sfRow = " + QString::number(sfRow) + "  " + fPath);
    QString fun = "ImageDecoder::load";
    if (isDebug)
    {
        QString fun = "ImageDecoder::load";
        qDebug().noquote()
            << fun.leftJustified(50)
            << "decoder" <<  QString::number(threadId).leftJustified(3)
            << "row =" << QString::number(sfRow).leftJustified(4)
            ;
    }

    // blank fPath when caching is cycling, waiting to finish.
    if (fPath == "") {
        errMsg = "Blank file path.";
        G::issue("Warning", errMsg, "ImageDecoder::load", sfRow, fPath);
        status = Status::BlankFilePath;
        return false;
    }

    // a version row's key is not a file (Utilities/versionkey.h)
    if (FileOps::refuseVersionKey(fPath, "ImageDecoder::load")) {
        status = Status::NoFile;
        return false;
    }

    ext = isIndependent
              ? indMeta.ext.toLower()
              : dmVal(G::TypeColumn).toString().toLower();

    // confirm file exists (the file or folder could have been deleted externally)
    if (!QFile(fPath).exists()) {
        /*  ITS DRIVE MAY JUST BE UNPLUGGED. The cached developed preview lives in the
            local index, not beside the file, and loadDevPreview never opens the file --
            so for a Library row whose drive is away (Catalog::Availability::Offline) it
            is the one full-size picture there is. It was checked only after this test,
            which meant never. An independent decode (export, stacking) wants the real
            pixels and loadDevPreview refuses it anyway. */
        if (!isIndependent && !metadata->videoFormats.contains(ext)
            && !abort.loadAcquire() && loadDevPreview())
            return true;
        status = Status::NoFile;
        return false;
    }

    /*  A CLOUD PLACEHOLDER (Utilities/cloudroots.h): listed, but its bytes are in iCloud
        Drive / OneDrive / Dropbox, and opening it below would download the whole file on
        this decoder thread -- for every image the cache reads ahead, not just the one the
        user is looking at. A cached developed preview is the full-size picture there is,
        as for an unplugged drive. Otherwise InCloud: the current image is downloaded on
        purpose (File/clouddownload.h), which then invalidates the row so it decodes. */
    if (CloudRoots::isDataless(fPath)) {
        if (!isIndependent && !metadata->videoFormats.contains(ext)
            && !abort.loadAcquire() && loadDevPreview())
            return true;
        status = Status::InCloud;
        return false;
    }

    // do not cache video files
    if (metadata->videoFormats.contains(ext)) {
        status = Status::Video;
        return false;
    }

    /* A cached developed preview short-circuits the whole decode. Checked before the file
       is even opened, because a hit means the file is not read at all. */
    if (!abort.loadAcquire() && loadDevPreview()) return true;

    /*  THE SAME GAP AS THE ROW PATH ABOVE, on the independent side. indMeta was built from
        the datamodel row, so a catalog row hydrated from the index hands the decode zero
        offsets. Only asked for the formats whose pixels live at an offset (raw and heic):
        a jpg or tif has no embedded segment to find, and legitimately reports zero. Read
        after the devPreview short-circuit, so a preview hit still opens nothing. */
    if (isIndependent && indMeta.offsetFull == 0
        && (metadata->hasJpg.contains(ext) || metadata->hasHeic.contains(ext))) {
        ensureIndependentGeometry();
    }

    /*  A LARGE FILE ON A NETWORK SHARE, READ WHOLE: read it first under
        File/netfetch.h -- the image on screen ahead of everything, the cache's neighbors
        at most two at a time and never while the image on screen waits, all of it with
        progress and stoppable by Esc. The decode below then reads from memory. A raw
        read through its embedded preview reads only that, at an offset, and does not
        ask; a sensor decode reads it all. */
    {
        const bool raw = metadata->hasJpg.contains(ext);
        const bool whole = !raw || useRawAtStart || forceSensorDecode || ext == "dng";
        if (whole && !abort.loadAcquire()) {
            QString err;
            const NetFetch::Result r = NetFetch::instance().fetch(fPath, [this] {
                return abort.loadAcquire() || G::stop;
            }, &err);
            if (r == NetFetch::Result::Aborted) {
                status = Status::Abort;
                return false;
            }
            if (r == NetFetch::Result::Cancelled) {
                errMsg = "Reading from the network was stopped.";
                status = Status::Cancelled;
                return false;
            }
            if (r == NetFetch::Result::Failed) {
                errMsg = "Could not read the file from the network: " + err;
                G::issue("Warning", errMsg, "ImageDecoder::load", sfRow, fPath);
                status = Status::Failed;
                return false;
            }
        }
    }

    QFile imFile(fPath);

    // is file already open by another process
    if (imFile.isOpen()) {
        errMsg = "File already open.";
        G::issue("Warning", errMsg, "ImageDecoder::load", sfRow, fPath);
        status = Status::FileOpen;
        return false;
    }

    // try to open image file
    if (!imFile.open(QIODevice::ReadOnly)) {
        errMsg = "Unable to open file: " + imFile.errorString();
        G::issue("Warning", errMsg, "ImageDecoder::load", sfRow, fPath);
        status = Status::FileOpen;
        return false;
    }

    decoderToUse = QtImage;  // default unless overridden
    developApplied = false;  // reset per decode; the RAW path sets it when it develops

    /*
        FULL-SENSOR RAW DECODE. RawFormat::Create() returns nullptr for formats with no
        sensor decoder yet, so those RAW files fall through to the embedded-JPG path
        below unchanged. When a decoder exists this is the call site that produces a
        demosaiced image. The decode needs the raw-sensor fields (RawSensorInfo): in
        independent mode indMeta already carries them; in cache mode we fetch them from
        the DataModel's per-file store (populated during the metadata read) via the
        lock-guarded getter -- cheaper and thread-safer than rebuilding the whole
        ImageMetadata, since UnpackCfa only consults rawInfo.

        THE MODE GATE IS FOR THE BROWSE PATH ONLY, exactly as in applyDevelop() below:
        Preview mode skips the demosaic to stay fast, but an INDEPENDENT decode is not the
        user browsing -- it is the focus stacker, the exporter, or the devPreview builder
        asking for this image's real pixels, and each of them wants the sensor image
        whatever screen the user happens to be looking at. Gating them on operationMode
        made the devPreview builder write the EMBEDDED PREVIEW whenever it swept outside
        Develop: a 1024 px JPEG stored as the full-resolution preview the loupe then shows
        at 100% instead of decoding the raw. G::useRaw still applies -- that one is a
        deliberate user choice ("Edit: Raw" / the Decode Raw button), not transient UI
        state, so honouring it keeps a preview consistent with what Develop would show.
    */
    /* forceSensorDecode: an independent caller that wants sensor pixels whatever
       G::useRaw says (MW::developPixelSource: export, devPreview builder, Embellish
       export, focus stack). useRaw tracks the operation mode, so it is off in Preview,
       and "a deliberate user choice" above is only true of it inside Develop. */
    /* A DNG whose only JPEG is a thumbnail (RawFormat::PreviewTooSmall) is decoded from
       the sensor data in every mode: Lightroom's JPEG XL pano/HDR merges carry a 256 px
       JPEG and nothing larger that Qt can read, and a Linear Raw decode is fast (no
       demosaic). ImageCache::willUseSensorDecode applies the same rule. */
    bool previewTooSmall = false;
    if (ext == "dng") {
        const int pw = isIndependent ? int(indMeta.widthOrigPreview)
                     : haveGeoMeta   ? int(geoMeta.widthOrigPreview)
                                     : dmVal(G::WidthOrigPreviewColumn).toInt();
        const int ph = isIndependent ? int(indMeta.heightOrigPreview)
                     : haveGeoMeta   ? int(geoMeta.heightOrigPreview)
                                     : dmVal(G::HeightOrigPreviewColumn).toInt();
        previewTooSmall = RawFormat::PreviewTooSmall(ext, pw, ph);
    }
    const bool wantSensor = previewTooSmall || (isIndependent
        ? (useRawAtStart || forceSensorDecode)
        : (modeDevelop && useRawAtStart));
    if (wantSensor) {
        if (std::unique_ptr<RawFormat> rawFormat = RawFormat::Create(ext)) {
            /* Reuse an already-decoded clean base (e.g. one MW::ensureRawDenoise
               published on select) instead of repeating the costly
               UnpackCfa+Demosaic+RawColor: transform it straight to the display image.
               This removes the redundant second decode when the develop denoise path has
               run first. Skipped when nothing scene-linear is cached.

               Through WorkingImageCache::render, NOT OutputTransform::ToImage: the base
               is the same one RawFormat::Decode hands back, so it is CAMERA-NATIVE and
               carries no edits. Rendering it raw skipped both -- the input profile (stage
               0, not an edit: ColorSpaceMath::matrix has no matrix for CameraNative, so
               sensor primaries went straight to the display as the green cast of an
               unbalanced raw) and the saved recipe (the same shortcut sets
               developApplied, so applyDevelop would not put it back). It showed up only
               when a base happened to be cached at decode time -- which is why it looked
               intermittent. render() does stage 0, the recipe and the recipe's view
               transform, on a copy, leaving the cached base camera-native for the
               interactive develop path's own stage 0. */
            const RawRender::Choice choice = renderChoice();
            /* THE CACHED BASE IS CLEAN (RawFormat::Decode never caches a denoised one),
               so when this image wants the raw denoise -- Auto run, or the recipe opted
               in -- the shortcut may only be taken with PMRID's full-strength base also
               cached, blended by the recipe's amounts exactly as Decode does. Without
               it, fall through to Decode, which reuses or makes that base. Taking the
               shortcut regardless put a CLEAN picture in the ImageCache for any raw
               whose base an earlier decode had cached (a revisit, the devPreview
               builder), and an unedited image in Develop has no develop render to
               denoise it afterwards (MW::applyDevelopPreviewIfEdited): Auto run was on
               and the image showed un-denoised.
               A raw a decode already found it CANNOT denoise (PmridCache::cannotDenoise:
               its sensor, under this quality) takes the shortcut clean: a full Decode
               would demosaic again only to come back just as clean. */
            const int iso = isIndependent ? indMeta.ISONum : dmVal(G::ISOColumn).toInt();
            const QString pmridVariant = RawRender::qualityKey(RawRender::quality());
            const bool wantsPmrid = !choice.apple &&
                                    editParams.wantsDenoiseRaw(G::autoRunDenoise) &&
                                    (editParams.denoiseLumaOr(G::denoiseLumaDefault) > 0.0f ||
                                     editParams.denoiseChromaOr(G::denoiseChromaDefault) > 0.0f) &&
                                    !PmridCache::instance().cannotDenoise(fPath, iso,
                                                                          pmridVariant);
            if (auto cached = WorkingImageCache::instance().get(fPath, choice.tag());
                cached && cached->sceneReferred && !abort.loadAcquire()) {
                std::shared_ptr<const WorkingImage> base = cached;
                if (wantsPmrid) {
                    const auto den = PmridCache::instance().get(fPath, iso, pmridVariant);
                    if (den && den->width == cached->width
                            && den->height == cached->height) {
                        auto blended = std::make_shared<WorkingImage>();
                        Develop::BlendRawDenoise(*cached, *den,
                                    editParams.denoiseLumaOr(G::denoiseLumaDefault),
                                    editParams.denoiseChromaOr(G::denoiseChromaDefault),
                                    *blended);
                        blended->rawRenderTag = cached->rawRenderTag;
                        base = blended;
                    }
                    else base.reset();           // no denoised base: full Decode below
                }
                if (base && WorkingImageCache::render(*base, editParams, image)) {
                    decoderToUse = Raw;
                    developApplied = true;
                    imFile.close();
                    status = Status::Success;
                    emit setValKey(rowKey, G::RawRenderColumn, true, instance,
                                  "ImageDecoder::load");
                    return true;
                }
            }
            ImageMetadata rawMeta;
            if (isIndependent) rawMeta = indMeta;
            else {
                dm->fPathRawInfoGet(fPath, rawMeta.rawInfo);
                rawMeta.ISONum = dmVal(G::ISOColumn).toInt();  // "Denoise raw" conditioning
                rawMeta.model  = dmVal(G::CameraModelColumn).toString();  // PMRID calibration
            }
            std::shared_ptr<const WorkingImage> work;
            /* Demosaic progress: a cache-mode decode reports per tile via the
               demosaicProgress signal (ImageCache relays it to MW); the independent path
               (ensureDevelopWork) uses its own decodeProgress callback. */
            std::function<void(int, int)> demProg = decodeProgress;
            if (!isIndependent) {
                const int row = sfRow;
                const QString fp = fPath;
                demProg = [this, row, fp](int d, int t){ emit demosaicProgress(row, fp, d, t); };
            }
            if (rawFormat->Decode(imFile, rawMeta, image, &editParams, &abort, &work,
                                  false, demProg, nullptr, nullptr, &choice)) {
                decoderToUse = Raw;
                developApplied = true;   // RAW develops internally; skip the generic pass
                /* Cache the pre-develop WorkingImage so a later edit re-renders without
                   re-decoding/re-demosaicing (UnpackCfa+Demosaic+RawColor is the costly part;
                   Develop+OutputTransform that follow are cheap). */
                WorkingImageCache::instance().put(fPath, work);
                imFile.close();
                status = Status::Success;
                emit setValKey(rowKey, G::RawRenderColumn, true, instance,
                              "ImageDecoder::load");
                return true;
            }
            /* Aborted mid-decode (shutdown / navigation): bail now rather than wasting
               time on the embedded-JPG fallback, whose result would be discarded anyway. */
            if (abort.loadAcquire()) { imFile.close(); return false; }
            errMsg = rawFormat->lastError();
            /* The image still shows, from the embedded JPG, so nothing else would say
               that the raw itself did not decode (Develop then edits the preview). */
            G::issueDedup("Warning", "Raw decode failed, showing the embedded JPG: " +
                          errMsg, "ImageDecoder::load", -1, fPath);
            imFile.seek(0);   // rewind for the embedded-JPG fallback below
        }
        else {
            /* A raw with no sensor decoder yet: the embedded JPG is all Develop gets.
               Info, once per extension. */
            static const QSet<QString> kRaw = {"arw", "cr2", "cr3", "dng", "nef", "nrw",
                "orf", "raf", "rw2", "sr2", "srf", "pef", "srw", "3fr", "iiq", "x3f",
                "erf", "mef", "mos", "dcr", "kdc", "rwl"};
            if (kRaw.contains(ext))
                G::issueDedup("Info", "No raw decoder for ." + ext + " files: the embedded "
                              "JPG is used", "ImageDecoder::load", -1, fPath);
        }
    }

    // Embedded jpg?
    bool isEmbeddedJpg = false;
    int offsetFull = isIndependent ? int(indMeta.offsetFull)
                   : haveGeoMeta   ? int(geoMeta.offsetFull)
                                   : dmVal(G::OffsetFullColumn).toInt();
    int lengthFull = isIndependent ? int(indMeta.lengthFull)
                   : haveGeoMeta   ? int(geoMeta.lengthFull)
                                   : dmVal(G::LengthFullColumn).toInt();
/*
    EMBEDDED IMAGE TYPE BUT NO OFFSET -- the guard that was left empty.

    A raw file's pixels live at an offset inside it. Zero is not one: it is what the model
    reads back when nobody has found the offset yet, and decoding from it reads the file
    header as if it were a JPEG, which produces a null image and a Status::Failed.

    THAT STATUS IS TERMINAL AND KEYED BY PATH. ImageCache::okToDecode refuses to retry a
    path whose last decode ended Failed, so ONE decode attempted before the geometry was
    available blanked the image for the rest of the session -- no amount of re-selecting
    it would try again, while the same file opened from its folder was fine. That is what
    a filtered Catalog scope did: the filter change bumps dm->instance, the geometry
    publish from ensureDecodeGeometry is rejected as a stale write, the row is decoded
    with a zero offset, and the failure latches.

    So this is the last chance to find the geometry, and if it cannot be found the decode
    must NOT be attempted. The status is NoGeometry, which is transient: nothing about the
    FILE has been shown to be wrong, only that this attempt was made before its geometry
    was known. ImageCache keeps the row queued but defers it (it was Undefined, retried
    at once, and ten quick retries reached "Max attempts reached"); the idle backstop
    tries it again later, and its attempt is given back (Documentation 4.4.10).
*/
    if (metadata->hasJpg.contains(ext) && offsetFull == 0) {
        if (!isIndependent && !haveGeoMeta && dm && sfRow >= 0)
            haveGeoMeta = ensureDecodeGeometry(sfRow, geoMeta);
        if (haveGeoMeta) {
            offsetFull = int(geoMeta.offsetFull);
            lengthFull = int(geoMeta.lengthFull);
        }
        if (offsetFull == 0) {
            errMsg = "No embedded jpg offset.";
            G::issue("Warning", errMsg, "ImageDecoder::load", sfRow, fPath);
            status = Status::NoGeometry;    // transient: ImageCache defers the row
            imFile.close();
            return false;
        }
    }
    // raw file or jpg
    if (metadata->hasJpg.contains(ext) || (ext == "jpg" && offsetFull)) {
        isEmbeddedJpg = true;
    }
    // heic saved as a jpg
    if (metadata->hasHeic.contains(ext) && lengthFull) {
        isEmbeddedJpg = true;
    }

    /**************************************************************************/
    // EMBEDDED JPG FORMAT (RAW FILES AND SOME HEIC)
    if (isEmbeddedJpg) {
        // make sure legal offset by checking the length
        if (lengthFull == 0) {
            errMsg = "Could not read embedded JPG because length = 0.";
            G::issue("Warning", errMsg, "ImageDecoder::load", sfRow, fPath);
            imFile.close();
            status = Status::Invalid;
            return false;
        }

        // can we read the file
        if (!imFile.seek(offsetFull)) {
            errMsg = "Could not read embedded JPG because offset is invalid.";
            G::issue("Warning", errMsg, "ImageDecoder::load", sfRow, fPath);
            imFile.close();
            status = Status::Invalid;
            return false;
        }

        // read the embedded image into buf
        QByteArray buf = imFile.read(lengthFull);
        if (buf.length() == 0) {
            errMsg = "Could not read embedded JPG because buffer length = 0.";
            G::issue("Warning", errMsg, "ImageDecoder::load", sfRow, fPath);
            imFile.close();
            status = Status::Invalid;
            return false;
        }
        // a short read decodes as a grey or partial image, so it is said here
        if (buf.length() < lengthFull)
            G::issueDedup("Warning", "Embedded JPG is shorter than its stated length (the "
                          "file may be truncated)", "ImageDecoder::load", sfRow, fPath);

        /*  NOT A JPEG AT THE STORED OFFSET: THE GEOMETRY IS WRONG, NOT THE FILE. Every
            JPEG starts FF D8, so bytes that do not were read from somewhere the row's
            geometry pointed at in error -- the misfiled-geometry bug (DataModel::
            setValKey) left a neighbour's offset on rows, and decoding the slice of raw
            sensor data latched Status::Invalid, which is TERMINAL for the folder. Read
            this file's own header (unless this decode already did) and try once more;
            for the cache-mode decoder that also republishes the right values, so the row
            is repaired. Only bytes that are still not a JPEG fall through to fail. */
        if (!buf.startsWith(QByteArrayLiteral("\xFF\xD8")) && !haveGeoMeta) {
            bool reread = false;
            if (isIndependent) {
                reread = ensureIndependentGeometry();
                if (reread) {
                    offsetFull = int(indMeta.offsetFull);
                    lengthFull = int(indMeta.lengthFull);
                }
            }
            else if (dm && sfRow >= 0) {
                haveGeoMeta = reread = ensureDecodeGeometry(sfRow, geoMeta);
                if (reread) {
                    offsetFull = int(geoMeta.offsetFull);
                    lengthFull = int(geoMeta.lengthFull);
                }
            }
            /* A plain JPEG has no embedded-image offset: it IS the image. */
            if (reread && offsetFull == 0 && (ext == "jpg" || ext == "jpeg"))
                lengthFull = int(imFile.size());
            if (reread && lengthFull > 0 && imFile.seek(offsetFull))
                buf = imFile.read(lengthFull);
        }

        // SELECT DECODER TO USE

        // only Qt image library available in windows and linux code
        #ifndef Q_OS_MAC
        decoderToUse = QtImage;
        #endif

        #ifdef Q_OS_MAC
        decoderToUse = QtImage;            // QtImage or TurboJpg or Rory
        if (decoderToUse == TurboJpg) {
            JpegTurbo jpegTurbo;
            image = jpegTurbo.decode(buf);
            if (image.isNull()) {
                errMsg = "Could not read JPG because JpegTurbo::decode failed.";
                G::issue("Warning", errMsg, "ImageDecoder::load", sfRow, fPath);
                // try Qt decoder
                decoderToUse = QtImage;
            }
        }
        #endif

        if (decoderToUse == QtImage) {
            if (!image.loadFromData(buf, "JPEG")) {
                errMsg = "Could not read the embedded JPG: " + DecodeReason::fromData(buf, "JPEG");
                G::issue("Warning", errMsg, "ImageDecoder::load", sfRow, fPath);
                imFile.close();
                status = Status::Invalid;
                return false;
            }
        }

        /*  A DNG 1.7 whose previews are JPEG XL (Lightroom pano/HDR merges) has only a
            256 px IFD0 JPEG, which DNG::parse falls back to. Normally the sensor decode
            above has already shown the full image; this is for when it could not (no
            sensor decoder for the format variant, e.g. floating-point HDR). Decode the
            largest JPEG XL preview with libjxl, or on a Mac built without it, ImageIO;
            keep it if it is larger. */
        if (ext == "dng" && qMax(image.width(), image.height()) < 1024) {
            QImage preview;
            bool ok = imFile.isOpen() && DngRaw::ReadJxlPreview(imFile, preview);
            #ifdef Q_OS_MAC
            if (!ok) ok = macImageIOEmbeddedPreview(fPath, preview);
            #endif
            if (ok && preview.width() > image.width()) image = preview;
            if (!ok)
                G::issueDedup("Info", "DNG has only a small preview and its JPEG XL preview "
                              "could not be decoded", "ImageDecoder::load", sfRow, fPath);
        }
    }

    /**************************************************************************/
    // HEIC format
    else if (metadata->hasHeic.contains(ext)) {
        #ifdef Q_OS_WIN
        Heic heic;
        if (!heic.decodePrimaryImage(fPath, image)) {
            QString errMsg = "heic.decodePrimaryImage failed.";
            G::issue("Error", errMsg, "ImageDecoder::load", sfRow, fPath);
            imFile.close();
            status = Status::Invalid;
            return false;
        }
        /*
        qDebug() << "ImageDecoder::load" << "HEIC image" << image.width() << image.height();
        //*/
        #else
        // Mac and Linux: Qt's HEIF image plugin
        imFile.close();

        // Fast path: Apple's ImageIO uses the platform's hardware HEVC
        // decoder, faster than QImage::load() round-tripping through Qt's
        // image plugin layer.
        bool ok = false;
        // ok = macImageIOImage(fPath, image) && image.width() > 0;

        // Fallback: Qt's HEIF plugin.
        if (!ok) ok = image.load(fPath) && image.width() > 0;

        if (!ok) {
            errMsg = "Could not read heic image: " + DecodeReason::fromFile(fPath);
            G::issue("Warning", errMsg, "ImageDecoder::load", sfRow, fPath);
            status = Status::Invalid;
            return false;
        }
        if (isDebug)
        {
        qDebug() << "ImageDecoder::load" << "HEIC image"
                 << image.width() << image.height()
                 << fPath
            ;
        }
        #endif
    }

    /**************************************************************************/
    /*  JPEG XL: libjxl, on every platform (ImageFormats/Jxl/jxl.h), in stored
        orientation -- rotate() applies the codestream's.
        EIGHT BITS, EVEN FOR A 16-BIT FILE: colorManage reduces every image to ARGB32
        for display, so for the browse a deep decode would only double the memory.
        InputTransform::FromImage does keep 16 bits now (a 16-bit TIFF or PNG reaches
        Develop at 16), so a Develop-mode decode passing keepDepth would be the next step
        for JPEG XL; the panorama merge already reads it deep (MergeFrame). A
        scene-linear float file is the exception: see below. */
    else if (ext == "jxl") {
        imFile.close();
        QString why;
        /* A SCENE-LINEAR file (Jxl::IsSceneLinear: linear half or float samples, e.g. an
           HDR merge) is scene data, its values above 1 real: the 8-bit decode below would
           clip it. It goes to a scene-referred WorkingImage (cached, as a raw's base is)
           and renders through Develop like a raw -- the saved recipe in Develop or for an
           independent caller, the default rendering (Auto view transform) in Preview. */
        Jxl::Info jinfo;
        bool sceneLinear = false;
        {
            QFile f(fPath);
            sceneLinear = f.open(QIODevice::ReadOnly) && Jxl::ReadInfo(f, jinfo)
                          && Jxl::IsSceneLinear(jinfo);
        }
        if (sceneLinear) {
            std::shared_ptr<const WorkingImage> work =
                WorkingImageCache::instance().get(fPath, renderChoice().tag());
            if (!work || !work->sceneReferred) {
                std::vector<float> rgb;
                Jxl::Info di;
                if (!Jxl::DecodeLinear(fPath, rgb, di, &why)) {
                    errMsg = "Could not read the JPEG XL image: " + why;
                    G::issue("Warning", errMsg, "ImageDecoder::load", sfRow, fPath);
                    status = Status::Invalid;
                    return false;
                }
                const ColorSpaceMath::ColorSpace space =
                    di.primaries == Jxl::Primaries::P3
                        ? ColorSpaceMath::ColorSpace::LinearP3
                    : di.primaries == Jxl::Primaries::Rec2020
                        ? ColorSpaceMath::ColorSpace::LinearRec2020
                        : ColorSpaceMath::ColorSpace::LinearSRGB;
                auto built = std::make_shared<WorkingImage>();
                InputTransform input;
                if (!input.FromLinear(std::move(rgb), di.width, di.height, space, *built)) {
                    errMsg = "Could not read the JPEG XL image: bad scene-linear data";
                    G::issue("Warning", errMsg, "ImageDecoder::load", sfRow, fPath);
                    status = Status::Invalid;
                    return false;
                }
                WorkingImageCache::instance().put(fPath, built);
                work = built;
            }
            const EditParams shown = (isIndependent || modeDevelop) ? editParams
                                                                    : EditParams();
            if (abort.loadAcquire()) return false;
            if (!WorkingImageCache::render(*work, shown, image)) {
                errMsg = "Could not render the scene-linear JPEG XL image";
                G::issue("Warning", errMsg, "ImageDecoder::load", sfRow, fPath);
                status = Status::Invalid;
                return false;
            }
            developApplied = true;      // rendered to sRGB through OutputTransform
        }
        else if (!Jxl::Decode(fPath, image, /*keepDepth*/ false, /*threaded*/ true, &why)) {
            errMsg = "Could not read the JPEG XL image: " + why;
            G::issue("Warning", errMsg, "ImageDecoder::load", sfRow, fPath);
            status = Status::Invalid;
            return false;
        }
    }

    /**************************************************************************/
    // TIFF format
    else if (ext == "tif") {

        /* decoder options:
           QtImage      use QImage::load
           QtTiff       use QTiffHandler override - overall best results incl jpg compression
           LibTiff      use libtiff library directly
           Rory         use Rory decoder
        */

        decoderToUse = QtTiff;            // works for all
        // decoderToUse = Rory;           // works for Zerene, not jpg compression
        // decoderToUse = LibTiff;        // works for all
        // decoderToUse = QtImage;        // works for all except jpg compression

        #ifdef Q_OS_MAC
        if (decoderToUse == LibTiff) {
            class LibTiff libTiff;
            image = libTiff.readTiffToQImage(fPath);
            // is valid? Assign status = Status::Invalid
        }
        #endif

        if (decoderToUse == Rory) {
            // check for sampling format we cannot read
            int samplesPerPixel = isIndependent
                ? indMeta.samplesPerPixel
                : haveGeoMeta ? geoMeta.samplesPerPixel
                          : dmVal(G::samplesPerPixelColumn).toInt();
            if (samplesPerPixel > 3) {
                 errMsg = "TIFF samplesPerPixel more than 3.";
                 G::issue("Warning", errMsg, "ImageDecoder::run", sfRow, fPath);
                 imFile.close();
                 status = Status::Invalid;
                 return false;
            }

            // try Winnow decoder
            Tiff tiff("ImageDecoder::load Id = " + QString::number(threadId));
            if (!tiff.decode(fPath, offsetFull, image)) {
                decoderToUse = QtImage;     // maybe change to QtTiff?
                /*
                qDebug() << "ImageDecoder::load "
                         << "Could not decode using Winnow Tiff decoder.  row =" << n.key <<
                            "Trying Qt tiff library to decode " + fPath + ". ";  //*/
            }
        }

        if (decoderToUse == QtImage) {
            // use Qt tiff decoder
            imFile.close();
            if (!image.load(fPath)) {
                errMsg = "Could not read the TIFF: " + DecodeReason::fromFile(fPath);
                G::issue("Error", errMsg, "ImageDecoder::load", sfRow, fPath);
                imFile.close();
                status = Status::Invalid;
                return false;
            }
        }

        if (decoderToUse == QtTiff) {
            // override QTiffHandler code
            Tiff tiff("ImageDecoder::load");
            // qDebug() << "ImageDecoder::load decoderToUse == QtTiff" << fPath;
            if (!tiff.read(fPath, &image)) {
                errMsg = "Could not read the TIFF: " + Tiff::takeLibTiffError();
                G::issue("Error", errMsg, "ImageDecoder::load", sfRow, fPath);
                imFile.close();
                status = Status::Invalid;
                return false;
            }
        }
    }

    /**************************************************************************/
    // JPEG format
    else if (ext == "jpg" || ext == "jpeg") {
        #ifndef Q_OS_MAC
        decoderToUse = QtImage;
        #endif
        #ifdef Q_OS_MAC
        decoderToUse = QtImage;            // QtImage or TurboJpg or Rory
        if (decoderToUse == TurboJpg) {
            JpegTurbo jpegTurbo;
            image = jpegTurbo.decode(fPath);
            if (image.isNull()) {
                errMsg = "Could not read because TurboJpg decoder failed.";
                G::issue("Warning", errMsg, "ImageDecoder::load", sfRow, fPath);
                // try using QImage
                decoderToUse = QtImage;
            }
        }
        #endif

        if (decoderToUse == Rory) {
            Jpeg jpeg;
            jpeg.decodeScan(imFile, image);
            if (image.isNull()) {
                errMsg = "Could not read because Rory decoder failed.";
                G::issue("Warning", errMsg, "ImageDecoder::load", sfRow, fPath);
                imFile.close();
                status = Status::Invalid;
                return false;
            }
        }

        if (decoderToUse == QtImage) {
            imFile.close();
            image.load(fPath);  // crash 2024-11-23 EXC_BAD_ACCESS (SIGSEGV)
            if (image.isNull()) {
                errMsg = "Could not read the JPG: " + DecodeReason::fromFile(fPath);
                G::issue("Warning", errMsg, "ImageDecoder::load", sfRow, fPath);
                // imFile.close();
                status = Status::Invalid;
                return false;
            }
        }
    }

    /**************************************************************************/
    // All other formats
    else {
        imFile.close();

        bool ok = false;
        // Qt Image Library.
        if (!ok) ok = image.load(fPath);

        #ifdef Q_OS_MAC
        // Fallback: Apple ImageIO
        if (!ok) ok = macImageIOImage(fPath, image) && image.width() > 0;
        #endif

        if (!ok) {
            errMsg = "Could not read image: " + DecodeReason::fromFile(fPath);
            G::issue("Warning", errMsg, "ImageDecoder::load", sfRow, fPath);
            status = Status::Invalid;
            return false;
        }
    }

    // image loaded, check for null image
    if (image.width() == 0 || image.height() == 0) {
        status = Status::Invalid;
        return false;
    }

    imFile.close();
    status = Status::Success;
    return true;
}

void ImageDecoder::setIdle()
{
    QMutexLocker lock(&mutex);
    if (idle) return;
    idle = true;
}

void ImageDecoder::setBusy()
{
    QMutexLocker lock(&mutex);
    idle = false;
}

bool ImageDecoder::isIdle()
{
    QMutexLocker lock(&mutex);
    return idle;
}

bool ImageDecoder::isBusy()
{
    QMutexLocker lock(&mutex);
    return !idle;
}

QVariant ImageDecoder::dmVal(int col, int role) const
{
/*
    A column of this decode's row, read from the DATAMODEL by the row decode() resolved
    from the proxy snapshot. RowStore reads are locked, so this is safe on the decoder
    thread; dm->sf is not. An invalid QVariant if the row is gone.
*/
    if (dmRow < 0 || dmRow >= dm->rowCount()) return QVariant();
    return dm->index(dmRow, col).data(role);
}

void ImageDecoder::rotate()
{
    if (G::isLogger) G::log("ImageDecoder::rotate", "sfRow = " + QString::number(sfRow));
    QTransform trans;
    int degrees = 0;
    int orientation = isIndependent
        ? indMeta.orientation
        : dmVal(G::OrientationColumn).toInt();
    int rotationDegrees = isIndependent
        ? indMeta.rotationDegrees
        : dmVal(G::RotationDegreesColumn).toInt();
    /*  A sensor decode turns by the whole orientation. Anything else here is an
        embedded preview, which Nikon Capture may have turned already
        (Metadata/previewturn.h): only the rest of the turn is applied. */
    if (decoderToUse != Raw) {
        const int previewTurn = isIndependent ? indMeta.previewTurn
                                              : dmVal(G::PreviewTurnColumn).toInt();
        orientation = PreviewTurn::forPreview(orientation, previewTurn);
    }
    if (orientation > 0) {
        switch (orientation) {
        case 3:
            degrees = rotationDegrees + 180;
            if (degrees > 360) degrees = degrees - 360;
            trans.rotate(degrees);
            image = image.transformed(trans, Qt::SmoothTransformation);
            break;
        case 6:
            degrees = rotationDegrees + 90;
            if (degrees > 360) degrees = degrees - 360;
            trans.rotate(degrees);
            image = image.transformed(trans, Qt::SmoothTransformation);
            break;
        case 8:
            degrees = rotationDegrees + 270;
            if (degrees > 360) degrees = degrees - 360;
            trans.rotate(degrees);
            image = image.transformed(trans, Qt::SmoothTransformation);
            break;
        }
    }
    else if (rotationDegrees > 0){
        trans.rotate(rotationDegrees);
        image = image.transformed(trans, Qt::SmoothTransformation);
    }
    /* debug
    qDebug().noquote()
             << "ImageDecoder::rotate "
             << "n.orientation =" << n.orientation
             << "n.rotationDegrees =" << n.rotationDegrees
             << "degrees =" << QString::number(degrees).leftJustified(3, ' ')
             << "n.fPath =" << n.fPath
                ;//*/
}

void ImageDecoder::applyDevelop()
{
/*
    Applies parametric develop adjustments (EditParams) to the decoded image, in the
    scene-linear working space: InputTransform (sRGB -> linear) -> Develop -> OutputTransform
    (linear -> display). Runs after rotate() and before output color management.

    No-op while editParams is identity (the common case until per-image edits are stored),
    and skipped for RAW, which develops internally in float (developApplied). This keeps the
    hot browsing path untouched: an unedited image never round-trips through the float buffer.
*/
    if (isLog || G::isLogger) G::log("ImageDecoder::applyDevelop", "sfRow = " + QString::number(sfRow));
    /* Preview mode shows the as-shot image WITHOUT the saved develop recipe (fast review). Only the
       browse/loupe decode is gated on mode; independent decodes (focus stack) still develop. */
    if (!isIndependent && !modeDevelop) return;
    if (developApplied || image.isNull()) return;

    /* Develop wants the WorkingImage even for an identity recipe (the first slider tick,
       the WB dropper), and this is the ONLY place it can be built correctly: image is the
       file's own pixels, before colorManage() converts them for the display. The browse
       decode builds it whenever it runs in Develop; an independent decode when asked. */
    const bool identity = editParams.isIdentity();
    if (identity && isIndependent && !buildWork) return;

    /* Reuse the pre-develop WorkingImage if a prior decode cached it (skips
       InputTransform); otherwise build it once from the decoded QImage, through the
       file's embedded profile, and cache it for next time. The cached image is
       scene-LINEAR (post-InputTransform), matching what the RAW path stores. */
    auto work = WorkingImageCache::instance().get(fPath, renderChoice().tag());
    if (!work) {
        auto built = std::make_shared<WorkingImage>();
        InputTransform input;
        if (!input.FromImage(image, *built, sourceIcc())) return;
        WorkingImageCache::instance().put(fPath, built);
        work = built;
    }
    if (identity) return;       // the decoded pixels ARE the image; colorManage as usual

    /* Re-render through Develop + OutputTransform. render() copies the cached image (Develop
       mutates in place) and leaves the cache entry pristine for the next slider value. */
    if (!WorkingImageCache::render(*work, editParams, image)) return;

    /* These pixels came out of OutputTransform, so they are in ITS output space (sRGB),
       not the space the file's embedded profile describes. Saying so is what stops
       colorManage() applying that profile to them -- see the note there. The devPreview
       and RAW paths already set this for the same reason; this was the one route that
       developed the image and then let the stale profile be applied on top. */
    developApplied = true;
}

void ImageDecoder::colorManage()
{
    if (isLog || G::isLogger) G::log("ImageDecoder::colorManage", "sfRow = " + QString::number(sfRow));
    if (isDebug) {
        // G::log("ImageDecoder::colorManage", "Thread " + QString::number(threadId));
    }
    if (!metadata->iccFormats.contains(ext)) return;
    if (abort.loadAcquire()) return;
    if (image.isNull()) return;

    /* A devPreview says what space it is in: none or sRGB for a developed one, Display
       P3 for a harvest (loadDevPreview). Read before the format conversion below. */
    const QColorSpace previewSpace = loadedFromDevPreview ? image.colorSpace()
                                                          : QColorSpace();

    // ICC::transform assumes TYPE_BGRA_8 (4 bytes/pixel). Convert if needed so
    // lcms2's packer does not walk past a narrower buffer (crash site).
    if (image.format() != QImage::Format_ARGB32 &&
        image.format() != QImage::Format_RGB32) {
        image = image.convertToFormat(QImage::Format_ARGB32);
        if (image.isNull()) return;
    }

    /* ANY image that has been through the develop pipeline left it in OutputTransform's
       space (sRGB), so the image file's embedded profile is no longer its source space --
       using it would be a wrong transform, not merely a redundant one. An empty buffer
       makes ICC::transform assume sRGB, which is exactly right here.

       developApplied covers all three routes that render through OutputTransform: a
       devPreview, a RAW sensor decode, and applyDevelop() on a non-raw file. It was
       previously gated on loadedFromDevPreview alone, which caught only the first -- so a
       wide-gamut JPEG or TIFF with saved edits was developed to sRGB and then transformed
       again as though it were still AdobeRGB. Note the RAW path that falls back to the
       EMBEDDED PREVIEW deliberately does not set the flag: that image really is in the
       file's own space and does need the profile. */
    /* A HARVESTED devPreview is the one route where neither rule above holds: it is the
       file's picture (developApplied false) but no longer in the file's space -- it was
       converted to Display P3 when it was harvested. Its own profile is the source. */
    QByteArray iccBuf;
    if (loadedFromDevPreview) {
        if (previewSpace.isValid() && previewSpace != QColorSpace(QColorSpace::SRgb))
            iccBuf = previewSpace.iccProfile();
    }
    else if (!developApplied) iccBuf = sourceIcc();
    ICC::transform(iccBuf, image);
    // display-referred now; a P3 tag left on them would claim otherwise
    if (loadedFromDevPreview && iccBuf.size()) image.setColorSpace(QColorSpace());
}

void ImageDecoder::offerHarvest(qint64 ms)
{
/*
    Offer this decode to the devPreview HARVEST (MW::harvestDevPreview) when it is an
    unedited, slow non-raw: a 16-bit LZW TIFF measured over a second. The ImageCache's
    read-ahead decodes the neighbors nearest the current image anyway, so keeping the
    result costs a color conversion and a JPEG encode on a background thread -- never
    a second decode. The pixels handed over are oriented and still in the file's space.

    Cheap tests only, on this decoder thread: the measured time, the format, and two
    model reads. MW makes the rest of the decision on the GUI thread (the folder's
    catalog scope, the cache's fill, whether a harvest is already pending).

    The QImage is implicitly shared: colorManage() detaches this decoder's copy when it
    converts, so the pixels are copied once, and MW holds at most two at a time.
*/
    if (!harvestHook || !G::autoDevPreviews) return;
    if (isIndependent || modeDevelop || loadedFromDevPreview || developApplied) return;
    if (image.isNull() || !DevPreviewPolicy::sourceRenderFormat(ext)) return;
    if (VersionKey::isVersion(rowKey)) return;
    if (dmVal(G::DevelopColumn).toBool()) return;       // edited: a recipe preview
    if (!dmVal(G::DevPreviewKeyColumn).toString().isEmpty()) return;
    if (!DevPreviewPolicy::slowDecode(ms, image.width(), image.height())) return;
    harvestHook(rowKey, image, sourceIcc(), ms);
}

QByteArray ImageDecoder::sourceIcc() const
{
/*
    The embedded profile the decoded pixels are encoded in (empty = sRGB): what
    colorManage() converts FROM, and what InputTransform reads them through, so Browse
    and Develop agree on what the file's numbers mean. Formats outside
    Metadata::iccFormats are treated as sRGB by both.
*/
    if (!metadata || !metadata->iccFormats.contains(ext)) return QByteArray();
    return isIndependent ? indMeta.iccBuf
                         : haveGeoMeta ? geoMeta.iccBuf
                                       : dmVal(G::ICCBufColumn).toByteArray();
}

bool ImageDecoder::decodeIndependent(QImage &img, Metadata *metadata, ImageMetadata &m,
                                     const std::function<void(int, int)> &progress,
                                     const RawRender::Choice *render)
{
/*
    This function is called externally, does not require the DataModel and does not
    run in a separate thread.

    It is used by FindDuplicatesDlg.
*/
    QString srcFun = "  ImageDecoder::decodeIndependent";
    if (G::isLogger) G::log(srcFun, m.fPath);

    /*
    Decode from the supplied ImageMetadata, not the live DataModel. sfRow is
    left at -1 (used only for logging) because the path may no longer be in
    dm->sf, e.g. the user navigated to another folder while a focus stack is
    still processing.
    */
    this->metadata = metadata;
    isIndependent = true;
    indMeta = m;
    fPath = m.fPath;
    sfRow = -1;
    decodeProgress = progress;      // forwarded to the RAW demosaic by load()
    if (render) rawRender = *render; else rawRender.reset();
    captureModeSettings();

    if (load()) {
        if (metadata->rotateFormats.contains(ext)) rotate();
        applyDevelop();
        colorManage();
        img = image;
        return true;
    }
    /* The export, full screen, duplicates and focus-stack decode: load() logs most of
       its failures itself, but a missing file or an abort leaves only status. */
    if (!abort.loadAcquire())
        G::issueDedup("Warning", "Decode failed: " + (errMsg.isEmpty()
                      ? QString("status %1").arg(int(status)) : errMsg),
                      "ImageDecoder::decode", -1, fPath);
    return false;
}

std::shared_ptr<const WorkingImage> ImageDecoder::decodeRawWorking(const ImageMetadata &m,
                                                                   bool denoiseRaw,
                                                                   const std::function<void(int, int)> &progress,
                                                                   std::shared_ptr<const WorkingImage> *outClean,
                                                                   bool *outDenoiseApplied)
{
/*
    Uncached raw sensor decode -> pre-develop WorkingImage, for the "Denoise raw" base
    (MW::ensureRawDenoise). denoiseRaw runs PMRID pre-demosaic (in-house/Winnow engine only, see
    RawFormat::Decode). Consults only the supplied m (fPath + rawInfo + ISONum) so it is safe to
    call from the develop render pool. Does NOT touch WorkingImageCache.
*/
    if (G::isLogger) G::log("  ImageDecoder::decodeRawWorking", m.fPath);
    const QString ext = QFileInfo(m.fPath).suffix().toLower();
    std::unique_ptr<RawFormat> rawFormat = RawFormat::Create(ext);
    if (outDenoiseApplied) *outDenoiseApplied = false;   // every failure path reads "not denoised"
    if (!rawFormat) return nullptr;                     // no in-house decoder for this format

    // a cloud placeholder: opening it would download it (Utilities/cloudroots.h)
    if (CloudRoots::isDataless(m.fPath)) {
        G::issueDedup("Comment", "Raw decode for Denoise raw: not downloaded from the cloud.",
                      "ImageDecoder::decodeRawWorking", -1, m.fPath);
        return nullptr;
    }
    QFile file(m.fPath);
    if (!file.open(QIODevice::ReadOnly)) {
        G::issueDedup("Warning", "Raw decode for Denoise raw: could not open the file: " +
                      file.errorString(), "ImageDecoder::decodeRawWorking", -1, m.fPath);
        return nullptr;
    }

    QImage throwaway;                                    // develop skipped: identity edit
    const EditParams identity;
    std::shared_ptr<const WorkingImage> work;
    /* PMRID needs the CFA mosaic: this base is always Winnow's, whatever the default. */
    const RawRender::Choice winnow;
    const bool ok = rawFormat->Decode(file, m, throwaway, &identity, &abort, &work, denoiseRaw,
                                      progress, outClean, outDenoiseApplied, &winnow);
    file.close();
    if (!ok && !abort.loadAcquire())
        G::issueDedup("Warning", "Raw decode for Denoise raw failed: " +
                      rawFormat->lastError(), "ImageDecoder::decodeRawWorking", -1, m.fPath);
    return ok ? work : nullptr;
}
