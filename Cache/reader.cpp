#include "reader.h"
#include "Cache/thumbcache.h"
#include "Image/stalethumb.h"
#include "Cache/catalog.h"
#include "Metadata/indexmetadata.h"
#include "Main/global.h"
#include "Metadata/versions.h"
#include "Utilities/versionkey.h"
#include "Cache/mountsnapshot.h"
#include "Utilities/cloudroots.h"
#include "Utilities/cloudthumbs.h"

Reader::Reader(int id, DataModel *dm, ImageCache *imageCache,
               FrameDecoder *frameDecoder): QObject(nullptr)
{
    this->dm = dm;
    metadata = new Metadata;
    /* Point m at this Reader's own metadata struct up front. readMetadata() also sets it,
       but an icon-only read (needIcon && !needMeta) skips readMetadata, and without this
       m would be a wild pointer on the reader's first such task — loadThumb then crashes
       dereferencing it. See read(). */
    m = &metadata->m;
    this->imageCache = imageCache;
    this->frameDecoder = frameDecoder;  // shared instance owned by MetaRead
    threadId = id;
    instance = 0;

    // Switched from BlockingQueuedConnection to QueuedConnection:
    // BQC forced every metadata/icon emission to wait on the UI thread, so with 14
    // readers × 158 images rapid folder-clicks flooded the UI event queue and froze
    // the beachball. Both slots already reject stale emissions via the instance
    // guard (DataModel::addMetadataForItem line ~1658, DataModel::setIcon1 line ~2397),
    // so non-blocking delivery is safe.
    connect(this, &Reader::addToDatamodel, dm, &DataModel::addMetadataForItemFromReader,
            Qt::QueuedConnection);
    connect(this, &Reader::setIcon, dm, &DataModel::setIcon1,
            Qt::QueuedConnection);

    thumb = new Thumb(dm, frameDecoder);
    // relayed to MetaRead, then MW (MW::noteStaleEmbeddedThumb)
    connect(thumb, &Thumb::staleEmbeddedThumb, this, &Reader::staleEmbeddedThumb);

    /* FrameDecoder→DataModel signals are connected once in MetaRead. Here we
       only wire this Reader's videoFrameDecode emission into the shared queue. */
    connect(this, &Reader::videoFrameDecode, frameDecoder, &FrameDecoder::addToQueue);
    connect(this, &Reader::setValKey, dm, &DataModel::setValKey, Qt::QueuedConnection);

    isDebug = false;
    debugLog = false;
}

Reader::~Reader()
{
    // frameDecoder is shared and owned by MetaRead — do not delete here.
}

void Reader::signalAbort()
{
    thumb->abortProcessing();
    // FrameDecoder::stop is driven globally by MetaRead — see abortProcessing.
    QMutexLocker lock(&mutex);
    abort = true;
}

bool Reader::isPending()
{
    QMutexLocker lock(&mutex);
    return pending;
}

QString Reader::fPathSnapshot() const
{
    QMutexLocker lock(&mutex);
    return fPath;
}

void Reader::setPending(bool v)
{
    QMutexLocker lock(&mutex);
    if (pending == v) return;
    pending = v;
    if (!pending) pendingCondition.wakeAll();  // notify waiters
}

inline bool Reader::instanceOk()
{
    /*
    qDebug() << "Reader::instanceOk"
             << "reader instance =" << instance
             << "datamodel instance =" << dm->instance;//*/
    return instance == dm->instance;
}

bool Reader::readMetadataFromIndex(const QFileInfo &fileInfo)
{
/*
    Fill metadata->m from the local index, or return false and leave it alone.

    THE MAPPING ITSELF LIVES IN Metadata/indexmetadata.h, because DataModel::addAllMetadata
    needs the same thing in bulk and a second copy would be a second place that knows how
    a shutter speed is spelled.
*/
    const bool got = IndexMetadata::read(metadata, fileInfo, dmRow, instance);
    if (G::isPerfProbe) {
        (got ? G::probeIndexMetaHits : G::probeIndexMetaMisses)
            .fetch_add(1, std::memory_order_relaxed);
    }
    return got;
}

bool Reader::readMetadata()
{
    QString fun = "Reader::readMetadata";
    if (G::isLogger) G::log(fun, fPath);
    if (isDebug)
    {
        qDebug().noquote()
        << fun.leftJustified(col0Width)
        << "id =" << QString::number(threadId).leftJustified(2, ' ')
            << "row =" << QString::number(dmRow).leftJustified(4, ' ')
        // << "isGUI" << G::isGuiThread()
        << (fPath.isEmpty() ? "EMPTY PATH" : fPath)
            ;
    }

    // read metadata from file into metadata->m
    QFileInfo fileInfo(fPath);
    bool isMetaLoaded = false;

    /*  THE INDEX FIRST, when it can answer. A metadata read is ~20 ms for a raw
        and almost all of it is walking the file's own header; the catalog
        already holds everything that is displayed, sorted, filtered and
        searched. What it does NOT hold is the decode geometry, so a row filled
        this way is marked m.fromIndex and its scratch columns are left unset --
        ImageDecoder reads the header itself at the point it actually decodes.
        The header walk moves from every row at load time to only the rows the
        user opens.

        Default off (G::useIndexMetadata): this changes the contract between the
        loader and the decoder. */
    /*  A CLOUD PLACEHOLDER asks the index whatever G::useIndexMetadata says: it is the
        only source that does not download the file. */
    if ((G::useIndexMetadata || inCloud) && !abort) {
        isMetaLoaded = readMetadataFromIndex(fileInfo);
    }

    if (!isMetaLoaded && !abort && !inCloud)
        isMetaLoaded = metadata->loadImageMetadata(fileInfo, dmRow, instance, true, true, false, true, "Reader::readMetadata");
    if (abort) return false;

    /*  Not in the index and not on this machine: the row keeps the file facts the
        folder load gave it (name, size, dates) and nothing else until it is downloaded.
        clearMetadata, so the struct sent below is this file's and not the previous
        row's. MetaFailed marks it attempted -- MetaRead does not ask again -- and the
        download re-reads it (MW::refreshStaleRows). Not a failure: nothing is logged. */
    if (!isMetaLoaded && inCloud) {
        metadata->clearMetadata();
        metadata->m.fPath = fPath;
        metadata->m.size = fileInfo.size();
        metadata->m.ext = fileInfo.suffix().toLower();
        metadata->m.type = metadata->m.ext;
        metadata->m.video = metadata->videoFormats.contains(metadata->m.ext);
    }

    #ifdef TIMER
    t2 = t.restart();
    #endif

    /*  FREE HERE, A SYSCALL LATER. Both metadata paths above have already stat'd this
        QFileInfo -- loadImageMetadata takes m.size from it, the index path stats for
        IndexMetadata::candidate -- and QFileInfo caches its stat, so these two reads
        cost nothing and save ThumbCache::getImage doing the same stat again for the
        icon. Same terms the cache stores: size in bytes, mtime in whole seconds. */
    if (fileInfo.exists()) {
        srcSize = fileInfo.size();
        srcMtime = fileInfo.lastModified().toSecsSinceEpoch();
    }

    m = &metadata->m;
    m->row = dmRow;
    m->instance = instance;
    m->metaStatus = isMetaLoaded ? G::MetaLoaded : G::MetaFailed;
    // Do not set m->metadataReading = true (causes some video repeats 2025-07-04

    // req'd to readIcon, in case it runs before datamodel has been updated
    offsetThumb = m->offsetThumb;
    lengthThumb = m->lengthThumb;

    if (!abort) {
        // Backpressure: bump pending counter; DataModel::addMetadataForItem decrements.
        dm->queuedReaderEvents.fetch_add(1, std::memory_order_relaxed);
        emit addToDatamodel(metadata->m, fPath, "Reader::readMetadata");
    }
    if (abort) {status = Status::Aborted; return false;}

    #ifdef TIMER
    t3 = t.restart();
    #endif

    if (!isMetaLoaded && !inCloud) {
        status = Status::MetaFailed;
        QString msg = "Failed to load metadata.";
        G::issueDedup("Warning", msg, "Reader::readMetadata", dmRow, fPath);
        if (isDebug)
        {
            qDebug().noquote()
            << fun.leftJustified(col0Width)
            << "id =" << QString::number(threadId).leftJustified(2, ' ')
            << "row =" << QString::number(dmRow).leftJustified(4, ' ')
            << msg
                ;
        }
    }

    return isMetaLoaded;
}

void Reader::readIcon()
{
/*
    if isVideo emit videoFrameDecode
    else thumb->loadThumb
*/
    QString fun = "Reader::readIcon";
    if (G::isLogger) G::log(fun, fPath);
    if (isDebug)
    {
        qDebug().noquote()
        << fun.leftJustified(col0Width)
        << "id =" << QString::number(threadId).leftJustified(2, ' ')
        << "row =" << QString::number(dmRow).leftJustified(4, ' ')
        << (fPath.isEmpty() ? "EMPTY PATH" : fPath)
            ;
    }

    QElapsedTimer tIcon;
    tIcon.start();

    if (fPath.isEmpty()) {
        qDebug().noquote()
        << fun.leftJustified(col0Width)
        << "id =" << QString::number(threadId).leftJustified(2, ' ')
        << "row =" << QString::number(dmRow).leftJustified(4, ' ')
        << "EMPTY PATH";
        status = Status::IconFailed;
        return;
    }

    QString msg;
    QImage image;

    /* tiff missing embedded thumbnail
    if (m->ext == "tif" && m->isEmbeddedThumbMissing) {
        emit tiffMissingThumbDecode(fPath, dmRow, instance, m->offsetFull);
        return;
    } // */

    /*  video (an unreachable one gets the placeholder below: FrameDecoder cannot open it;
        nor may it open a cloud placeholder, which would download the whole video) */
    if (isVideo && !unreachable && !inCloud) {
        if (G::renderVideoThumb) {
            /*
            qDebug() << "Reader::readIcon"
                     << fPath
                     << " instance =" << instance
                     << "isReading =" << dm->index(dmRow, G::MetadataReadingColumn).data().toBool()
                ; //*/
            emit videoFrameDecode(fPath, G::maxIconSize, "dmThumb", dmRow, instance);
        }
        return;
    }

    if (abort) {status = Status::Aborted; return;}

    /*  A VERSION ROW (virtual copy) has a key, not a file, and its picture is its own
        developed preview -- never the path-keyed thumbnail cache, which holds the
        master's. See readVersionIcon. */
    const bool isVersion = VersionKey::isVersion(fPath);
    if (isVersion && !inCloud) loadedIcon = readVersionIcon(image);

    /*  THE INDEX FIRST. This is what the whole thumbnail cache is for: a hit
        replaces opening the file, walking to its embedded preview's segment and
        decoding that, with one indexed read and a small JPEG decode. A miss
        costs one stat and one indexed lookup and falls through unchanged.

        ThumbCache::getImage stands aside in Develop mode and when the preview
        source is Developed, because loadThumb returns a different picture in
        those modes -- see wantsOriginalThumb in Cache/thumbcache.h. */
    /*  Did the picture come out of the thumbnail cache? If it did there is nothing to
        write back -- see the putImage call below. */
    bool fromThumbCache = false;
    // the cached thumb was stale: the rebuilt one must overwrite it, not be skipped
    bool replaceCachedThumb = false;

    /*  THE TURN this row's icon needs (ThumbCache::iconTurn): what Thumb::loadThumb's
        checkOrientation gives it now. A cached thumbnail made before a rotation comes
        back turned to it; one made with an unrecorded turn that must turn is a miss. */
    const int wantTurn = m ? ThumbCache::iconTurn(
                                 metadata->rotateFormats.contains(
                                     QFileInfo(fPath).suffix().toLower()),
                                 m->orientation, m->rotationDegrees,
                                 m->previewTurn)
                           : -1;

    /*  AN UNEDITED RAW WITH A DEFAULT RENDER shows that, because the loupe does
        (ImageDecoder::loadDevPreview). Asked before the thumbnail cache, which holds the
        camera's picture. Never written there: see the putImage test below. */
    bool fromDefaultRender = false;
    if (!abort && !isVersion && m) {
        image = Thumb::defaultRenderIcon(fPath, m->developEdited,
                                         unreachable ? rowSrcSize : srcSize,
                                         unreachable ? rowSrcMtime : srcMtime);
        if (!image.isNull()) { loadedIcon = true; fromDefaultRender = true; }
    }

    if (!abort && !isVersion && !loadedIcon) {
        QElapsedTimer tGet;
        if (G::isPerfProbe) tGet.start();
        /*  Unreachable: the model's stamps, as MW::prefetchIconsFromIndex uses. Its
            own -1s would make getImage stat a file that is not there, and miss. */
        image = ThumbCache::instance().getImage(fPath, m && m->developEdited,
                                               unreachable ? rowSrcSize : srcSize,
                                               unreachable ? rowSrcMtime : srcMtime,
                                               wantTurn);
        if (!image.isNull()) { loadedIcon = true; fromThumbCache = true; }
        /*  A CACHED STALE THUMB. Before Image/stalethumb.h, a JPEG whose embedded
            thumbnail was left behind by a rotation was cached on its side, and the
            stamps (size, mtime) cannot tell -- the file never changed. Its shape
            against the image's (m is this row's here: read() fills width, height and
            orientation from the model on an icon-only read) makes it a MISS, the
            icon is rebuilt by loadThumb below, and the put REPLACES the row. A
            developed thumb may be cropped to any shape, so it is not judged. */
        if (fromThumbCache && m && !m->developEdited && !unreachable && !inCloud
            && StaleThumb::isChecked(QFileInfo(fPath).suffix())
            && StaleThumb::cachedIsStale(image.size(), m->width, m->height,
                                         m->orientation, m->rotationDegrees)
            /*  Confirmed from the file: m's size may be a catalog row's stale Exif
                size (see StaleThumb::jpegFrameSize), and a false miss here would
                re-decode the icon on every visit. */
            && [&] {
                const QSize frame = StaleThumb::jpegFrameSize(fPath);
                return StaleThumb::cachedIsStale(image.size(), frame.width(),
                                                 frame.height(), m->orientation,
                                                 m->rotationDegrees);
            }()) {
            image = QImage();
            loadedIcon = false;
            fromThumbCache = false;
            replaceCachedThumb = true;
        }
        if (G::isPerfProbe) {
            G::probeIconCacheGetNs.fetch_add(tGet.nsecsElapsed(), std::memory_order_relaxed);
            (loadedIcon ? G::probeIconCacheHits : G::probeIconCacheMisses)
                .fetch_add(1, std::memory_order_relaxed);
        }
    }

    if (abort) {status = Status::Aborted; return;}

    /*  NOT IN THE INDEX AND NOT ON DISK. Opening it can only fail, and failing paints
        the red error icon, which says "this file is broken" about a file that is
        merely unplugged. The placeholder says what is true instead, and as a real
        icon it stops MetaRead asking again. MW::applyAvailability drops it when the
        drive returns (DataModel::takePlaceholderIcon), so the real one is read then. */
    /*  A CLOUD PLACEHOLDER likewise: a thumbnail cached before it was evicted is served
        above (the stat is local), and otherwise the tile says it is in the cloud.
        Opening the file to read its embedded preview would download all of it. */
    if ((unreachable || inCloud) && !loadedIcon) {
        Placeholder kind = Placeholder::InCloud;
        if (!inCloud) kind = MountSnapshot::take().isPathMounted(fPath) ? Placeholder::Missing
                                                                        : Placeholder::Offline;
        dm->notePlaceholderIcon(fPath);
        dm->queuedReaderEvents.fetch_add(1, std::memory_order_relaxed);
        emit setIcon(dmRow, unreachablePlaceholder(kind), instance,
                     inCloud ? "Reader::inCloud" : "Reader::unreachable", fPath);
        /*  ...and the provider's own thumbnail asked for, which replaces the tile when
            it arrives -- the file is not touched (Utilities/cloudthumbs.h). */
        if (inCloud)
            CloudThumbs::instance().request(fPath, VersionKey::sourceOf(fPath), instance);
        return;
    }

    if (!loadedIcon && !isVersion) {
        /*  THE ICON NEEDS THE SEGMENT OFFSETS TOO. A row whose metadata came
            from the index has none -- the catalog stores what is displayed and
            searched, not where the embedded preview lives -- so loadThumb had to
            find the thumbnail without them and, for the formats that depend on
            them, fell back to the error icon. It showed up as an Icon Aspect
            Ratio of exactly 1: error_image256.png is square.

            ImageDecoder::ensureDecodeGeometry covers the DECODE path; this is
            the same gap in the ICON path, and the answer is the same. It costs
            nothing extra here: the cache has already missed, so this thread is
            about to open the file regardless. */
        /*  WHAT TO ASK DEPENDS ON WHETHER `m` IS THIS ROW'S.

            After a metadata read it is, so m->fromIndex is the right question: a row the
            catalog answered for has no segment offsets and the header must be walked.

            On an ICON-ONLY read it is NOT. readMetadata() was skipped, so `m` still holds
            the PREVIOUS row's metadata (or a default-constructed struct on the reader's
            first task) and m->fromIndex is that row's answer, not this one's. It is false
            by default, so the header walk below was skipped for exactly the rows that
            needed it -- a hydrated catalog row, whose offsets were preset from the model
            and are therefore 0, because the decode geometry is deliberately not stored.

            A JPEG survives that: loadThumb can find an embedded thumbnail unaided. A RAW
            cannot -- the preview's location is only in the header -- so it produced no
            image, fell back to the error icon, and never reached the putImage below. The
            thumbnail was therefore never cached, so the next load missed the cache and
            failed the same way. MEASURED on a 41,464-row catalog: 1,241 of the 1,352 rows
            the index could not serve were raw (1,190 arw, 46 cr2), the same ones on every
            load, while every jpg and tif in the chunk cached on first sight.

            So the icon-only path asks the only question it can answer locally, and the
            one that actually matters: do I have usable offsets? */
        const bool haveThumbOffsets = (offsetThumb != 0 && lengthThumb != 0);
        const bool needGeometry = metaReadThisTask ? (m && m->fromIndex)
                                                   : !haveThumbOffsets;
        if (needGeometry && !abort) {
            QFileInfo fi(fPath);
            if (metadata->loadImageMetadata(fi, dmRow, instance, true, true, false, true,
                                            "Reader::readIcon geometry")) {
                m = &metadata->m;
                offsetThumb = m->offsetThumb;
                lengthThumb = m->lengthThumb;
                /*  USED LOCALLY, NOT PUBLISHED. Emitting addToDatamodel here
                    seemed the tidy thing -- the row would stop being a partial
                    one and the decoder would not repeat the walk -- and it was
                    wrong: DataModel::addMetadataForItem APPENDS to the row's
                    searchable text rather than rebuilding it, so a second call
                    for the same row doubled every field in it. Twenty-three rows
                    in fifty ended with their dimensions and camera twice over,
                    which nothing would have noticed until a search matched the
                    wrong thing.

                    The decoder has its own ensureDecodeGeometry for the same
                    gap, so nothing is lost by keeping this local. */
            }
        }

        // pass embedded thumb offset and length in case datamodel not updated yet
        if (offsetThumb && lengthThumb) thumb->presetOffset(offsetThumb, lengthThumb);

        if (abort) {status = Status::Aborted; return;}

        // get thumbnail or err.png or generic video
        loadedIcon = thumb->loadThumb(fPath, dmRow, image, instance, *m,
                                      "MetaRead::readIcon");
    }

    if (isDebug)
    {
    qDebug().noquote()
        << fun.leftJustified(col0Width)
        << "id =" << QString::number(threadId).leftJustified(2, ' ')
        << "row =" << QString::number(dmRow).leftJustified(4, ' ')
        << "loadedIcon" << loadedIcon
        << "abort =" << abort
        ;
    }

    if (abort) {status = Status::Aborted; return;}

    if (loadedIcon) {
        /*  Cache the thumbnail in the local index BEFORE handing it to the GUI.
            Here rather than at DataModel::setIcon1 because this is already off
            the GUI thread and the image is already in hand -- setIcon1 runs on
            the GUI thread, where a JPEG encode and a database write per icon
            would land squarely on the load path that folder-load latency work
            has repeatedly had to defend. ThumbCache::putImage skips the encode
            it returns immediately, handing the image to one batching writer
            thread -- doing the work inline here was measured at +47% on the
            icon path, see putImage in Cache/thumbcache.h. */
        /*  NOT WHEN IT CAME FROM THE CACHE, which is what this whole path exists to
            make the common case. A hit was re-queued straight back into the writer:
            ThumbCache::writeBatch skips it (containsLocked) so nothing was written and
            nothing was corrupt, but getting as far as that skip costs the mMutex the
            writer holds for a whole batch transaction -- so every Reader thread queued
            behind the writer to have its work thrown away. Measured on 1,048 raws with
            the cache warm, that was essentially the entire load. */
        /*  NOR WHEN IT IS THE DEVELOPED THUMBNAIL. ThumbCache is keyed by path and holds
            the CAMERA's picture; putImage's own guard trusts m->developEdited, and a flag
            that was ever wrong for this row (a stale m, a model column not yet updated)
            stored the developed render as the camera thumb. Nothing invalidates it when
            the recipe is later reset -- the file's size and mtime never change -- so an
            unedited image went on showing an old edit's crop and color (seen on a D7200
            NEF, 2026-10-10). The source of the pixels is the only reliable answer. */
        if (!image.isNull() && !fromThumbCache && !fromDefaultRender && !isVersion
            && !thumb->lastWasDevThumb) {
            QElapsedTimer tCache;
            if (G::isPerfProbe) tCache.start();
            /*  LABELLED WITH THE TURN IT WAS BUILT WITH, which is not always wantTurn.
                wantTurn came from the model before the lookup; the geometry read above
                can replace m with the file's own metadata, and loadThumb turned the
                icon by THAT. When the two disagreed (a catalog row not yet re-read after
                schema 36: model previewTurn 0, file 270) an upright icon was stored as
                turn 270, and the next read "corrected" it onto its side
                (20040801_0017.NEF, 2026-12-02). */
            const int builtTurn = m ? ThumbCache::iconTurn(
                                          metadata->rotateFormats.contains(
                                              QFileInfo(fPath).suffix().toLower()),
                                          m->orientation, m->rotationDegrees,
                                          m->previewTurn)
                                    : wantTurn;
            ThumbCache::instance().putImage(fPath, image, m && m->developEdited,
                                            replaceCachedThumb, builtTurn);
            if (G::isPerfProbe)
                G::probeIconCacheNs.fetch_add(tCache.nsecsElapsed(),
                                              std::memory_order_relaxed);
        }

        /* Thumb::loadThumb already scaled to G::maxIconSize (thumbMax), aspect-kept and
           RGB32, so the prior second scale here was a redundant resample + allocation per
           icon. Emit the loaded image directly. */
        if (isDebug)
        qDebug().noquote()
            << fun.leftJustified(col0Width)
            << "id =" << QString::number(threadId).leftJustified(2, ' ')
            << "row =" << QString::number(dmRow).leftJustified(4, ' ')
            << "Emitting setIcon" << "thumb = " << pm << "instance =" << instance;
        // Backpressure: bump pending counter; DataModel::setIcon1 decrements.
        dm->queuedReaderEvents.fetch_add(1, std::memory_order_relaxed);
        emit setIcon(dmRow, image, instance, "MetaRead::readIcon", fPath);

        // qint64 msToDecode = tIcon.elapsed();
        qint64 msToDecode = tIcon.nsecsElapsed()/1000;
        // qDebug() << fun << "instance =" << instance << "dmRow =" << dmRow << "microsec =" << msToDecode;
        emit setValKey(fPath, G::NSThumbColumn, msToDecode, instance,
                       "Reader::readIcon");

        if (!image.isNull()) return;
    }

    /*  STOPPED, NOT BROKEN. The thumbnail needed the whole file from a network share and
        the user stopped the read (Esc, File/netfetch.h). The tile says so, and as a real
        icon it stops MetaRead asking again; selecting the image reads it (MW::
        updateNetForeground drops the tile, DataModel::takePlaceholderIcon). */
    if (thumb->lastNetStopped && !abort) {
        dm->notePlaceholderIcon(fPath);
        dm->queuedReaderEvents.fetch_add(1, std::memory_order_relaxed);
        emit setIcon(dmRow, unreachablePlaceholder(Placeholder::Stopped), instance,
                     "Reader::netStopped", fPath);
        return;
    }

    // failed to load icon, load error icon
    QImage im = QImage(":/images/error_image256.png");
    dm->queuedReaderEvents.fetch_add(1, std::memory_order_relaxed);
    emit setIcon(dmRow, im, instance, "MetaRead::readIcon", fPath);
    if (status == Status::MetaFailed) status = Status::MetaIconFailed;
    else status = Status::IconFailed;
    msg = "Failed to load thumbnail.";
    G::issueDedup("Warning", msg, "Reader::readIcon", dmRow, fPath);
    if (isDebug)
    {
        qDebug().noquote()
        << fun.leftJustified(col0Width)
        << "id =" << QString::number(threadId).leftJustified(2, ' ')
        << "row =" << QString::number(dmRow).leftJustified(4, ' ')
        << msg
            ;
    }
}

QImage Reader::unreachablePlaceholder(Placeholder kind)
{
/*
    The icon of an image whose file cannot be reached and whose thumbnail the index
    does not hold: a plain tile with the reason, in the cell badge's color. Built once
    per kind (thread-safe statics) -- every offline row shares it. QImage and QPainter
    are safe on a worker thread.
*/
    auto make = [](const QString &text, const QColor &color) {
        QImage im(256, 171, QImage::Format_RGB32);
        im.fill(QColor(60, 60, 60));
        QPainter p(&im);
        p.setRenderHint(QPainter::TextAntialiasing);
        QFont f;
        f.setPixelSize(26);
        p.setFont(f);
        p.setPen(color.isValid() ? color : QColor(110, 130, 190));
        p.drawText(im.rect(), Qt::AlignCenter, text);
        return im;
    };
    static const QImage offlineIm = make(QObject::tr("Offline\nno thumbnail"),
                                         G::offlineColor);
    static const QImage missingIm = make(QObject::tr("File not found"),
                                         QColor(200, 120, 120));
    static const QImage cloudIm = make(QObject::tr("In cloud\nnot downloaded"),
                                       G::cloudColor);
    static const QImage stoppedIm = make(QObject::tr("Not read\nselect to read"),
                                         G::offlineColor);
    switch (kind) {
    case Placeholder::Offline: return offlineIm;
    case Placeholder::InCloud: return cloudIm;
    case Placeholder::Stopped: return stoppedIm;
    case Placeholder::Missing: break;
    }
    return missingIm;
}

bool Reader::readVersionIcon(QImage &image)
{
/*
    The icon for a VERSION row (fPath is its key). See Thumb::loadVersionThumb. Nothing is
    written to ThumbCache: it is keyed by file path, and a version's picture under the
    source's key would replace the master's.
*/
    if (G::isLogger) G::log("Reader::readVersionIcon", fPath);
    return thumb->loadVersionThumb(fPath, dmRow, image, instance, metadata,
                                   "Reader::readVersionIcon");
}

void Reader::read(int dmRow, QString filePath, int instance,
                  bool needMeta, bool needIcon)
{
    QString fun = "Reader::read";
    QString need = "needMeta = "  + QVariant(needMeta).toString() +
                   " needIcon = " + QVariant(needIcon).toString() + " ";
    if (G::isLogger) G::log(fun, need + filePath);
    if (isDebug)
        qDebug().noquote() << fun << "instance =" << instance << "dmRow =" << dmRow << need;
    if (filePath.isEmpty()) {
        G::issueDedup("Error", "Reader dispatched with no file path (invariant broken)",
                      fun);
    }

    t.restart();

    // If a folder change is in progress or memory cap was breached,
    // don't start a new read.
    if (G::stop || dm->abort
        || G::memoryOverrunFlag.load(std::memory_order_relaxed))
    {
        setPending(false);
        // still cycle the reader so MetaRead::dispatch can wind down.
        if (!abort) emit done(threadId, true);
        return;
    }
    abort = false;
    this->dmRow = dmRow;
    {
        QMutexLocker lock(&mutex);
        fPath = filePath;
    }
    this->instance = instance;
    /*  THE ROW AS IT IS NOW (4.4.15). This reader reads the live model by row below
        (video flag, and on an icon-only read the thumb offsets, orientation, Develop
        flag and size). A removal since MetaRead dispatched shifts the row, and those
        reads then describe another image. liveRow is where the key is now; -1 means it
        left the model, so there is nothing to read. Results go back by key either way. */
    const int liveRow = dm->rowForKey(dmRow, filePath);
    if (liveRow < 0) {
        setPending(false);
        if (!abort) emit done(threadId, true);
        return;
    }
    isVideo = dm->index(liveRow, G::VideoColumn).data().toBool();
    status = Status::Success;
    setPending(true);
    loadedIcon = false;
    offsetThumb = 0;
    lengthThumb = 0;
    /*  No stat for THIS file yet -- see srcSize in the header. */
    srcSize = -1;
    srcMtime = -1;
    /*  ONE STAT, AND ONLY FOR AN ICON: is the file there at all? On an unplugged drive
        every attempt to open it fails, and each failure used to become the red error
        icon -- painted over a thumbnail the index was holding for exactly this case
        (Yukon ejected, 2026-12-15: 199 red crosses, 125 of them cached). */
    unreachable = needIcon && !VersionKey::isVersion(filePath)
                  && !QFileInfo::exists(filePath);
    rowSrcSize = -1;
    rowSrcMtime = -1;
    if (unreachable) {
        rowSrcSize = dm->index(liveRow, G::ByteSizeColumn).data().toLongLong();
        rowSrcMtime = dm->index(liveRow, G::ModifiedColumn).data()
                          .toDateTime().toSecsSinceEpoch();
    }
    /*  ONE MORE STAT, FOR EVERY TASK: is it a cloud placeholder? Opening one downloads
        it -- a folder of raw files would pull gigabytes and hold every reader thread
        until it arrived. A version's file is its master's. The folder load marks the
        rows it can see are placeholders (DataModel::addFileDataForRow); one reached
        another way -- a symlink into a cloud drive, a file evicted since -- is marked
        here, so its badge, tooltip and the Availability filter tell the truth. */
    inCloud = !unreachable && CloudRoots::isDataless(VersionKey::sourceOf(filePath));
    if (inCloud && dm->index(liveRow, G::AvailabilityColumn).data().toInt()
                       != int(Catalog::Availability::InCloud)) {
        emit setValKey(filePath, G::AvailabilityColumn,
                       int(Catalog::Availability::InCloud), instance, "Reader::read");
    }

    if (isDebug)
    {
        qDebug().noquote()
        << fun.leftJustified(col0Width)
        << "id =" << QString::number(threadId).leftJustified(2, ' ')
        << "row =" << QString::number(dmRow).leftJustified(4, ' ')
        << "okReadMeta =" << needMeta
        << "okReadIcon =" << needIcon
        // << "isGUI =" << G::isGuiThread()
        // << "status =" << statusText.at(status)
        // << "isRunning =" << isRunning()
        // << "instanceOk() =" << instanceOk()
        << (fPath.isEmpty() ? "EMPTY PATH" : fPath)
            ;
    }

    /*  A version row's metadata is its master's, filled by the DataModel when the
        master's sidecar is read (DataModel::fillVersionRow) -- there is no file behind
        the key to read it from. */
    if (VersionKey::isVersion(filePath)) needMeta = false;
    metaReadThisTask = needMeta;
    if (!abort && needMeta) readMetadata();
    if (!abort && needIcon) {
        /* Icon-only read: readMetadata() was skipped, so m still points at the previous
           row's metadata (or, on the reader's first task, a default-constructed struct).
           Pull this row's embedded-thumb offsets from the DataModel and preset them, so
           loadThumb uses the correct offsets and skips reading them from the stale m. */
        if (!needMeta) {
            offsetThumb = dm->index(liveRow, G::OffsetThumbColumn).data().toUInt();
            lengthThumb = dm->index(liveRow, G::LengthThumbColumn).data().toUInt();
            thumb->presetOffset(offsetThumb, lengthThumb);
            /*  And every other field of m the icon path READS, for the same reason.
                loadThumb rotates the thumbnail by m->orientation, so on an icon-only read
                it was turned by whatever image this reader parsed LAST -- invisible while
                the grid rarely re-read a loaded icon, glaring once a rotation (Cmd+[ /
                Cmd+]) made it re-read one: the icon snapped back, or turned the wrong way.
                developEdited decides whether ThumbCache may answer at all, and the size
                feeds a whole-file decode. The model holds this row's current values,
                including a rotation made seconds ago. */
            m->orientation = dm->index(liveRow, G::OrientationColumn).data().toInt();
            m->rotationDegrees = dm->index(liveRow, G::RotationDegreesColumn).data().toInt();
            m->previewTurn = dm->index(liveRow, G::PreviewTurnColumn).data().toInt();
            m->developEdited = dm->index(liveRow, G::DevelopColumn).data().toBool();
            m->width = dm->index(liveRow, G::WidthColumn).data().toInt();
            m->height = dm->index(liveRow, G::HeightColumn).data().toInt();
        }
        readIcon();
    }

    // cycle backk to MetaRead::dispatchReaders
    bool isReturning = true;
    if (!abort) emit done(threadId, isReturning);

    setPending(false);

    if (G::isLogger) G::log("Reader::read", "Finished");
    fun = "Reader::read done and returning";
    if (isDebug)
    {
        qDebug().noquote()
        << fun.leftJustified(col0Width)
        << "id =" << QString::number(threadId).leftJustified(2, ' ')
        << "row =" << QString::number(dmRow).leftJustified(5, ' ')
        << "ms =" << t.elapsed()
        << fPath
            ;
    }
}
