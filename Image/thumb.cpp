#include "Image/thumb.h"
#include "Image/decodereason.h"
#include "Image/stalethumb.h"
#include "ImageFormats/Jxl/jxl.h"
#include "Metadata/previewturn.h"
#include "Utilities/fileops.h"
#include "Utilities/versionkey.h"
#include "Metadata/versions.h"
#include "Cache/thumbcache.h"
#include "Cache/devpreviewcache.h"
#include "ImageFormats/Raw/rawformat.h"
#include "Main/global.h"
#include "File/netfetch.h"

#ifdef Q_OS_MAC
// Defined in Image/thumb_mac.mm — fast HEIC/JPEG/TIFF thumbnail via ImageIO.
bool macImageIOThumbnail(const QString &fPath, int maxPixelSize, QImage &out);
#endif

/*
   Loads a thumbnail preview from a file based on metadata already extracted by
   mdCache. If the file contains a thumbnail jpg it is extracted. If not, then
   then entire image is read and scaled to thumbMax.
*/

namespace {

/*  Does this file BEGIN like a HEIC, whatever it is called? The ISO base media header is
    a 4-byte size, "ftyp", then the major brand -- so twelve bytes settle it. Used only
    when the extension's own decode path has already failed. */
bool sniffHeic(const QString &fPath)
{
    QFile f(fPath);
    if (!f.open(QIODevice::ReadOnly)) return false;
    const QByteArray head = f.read(12);
    f.close();
    if (head.size() < 12 || head.mid(4, 4) != "ftyp") return false;
    const QByteArray brand = head.mid(8, 4);
    return brand == "heic" || brand == "heix" || brand == "heim" || brand == "heis"
           || brand == "mif1" || brand == "msf1" || brand == "hevc" || brand == "hevx";
}

}  // namespace


Thumb::Thumb(DataModel *dm, FrameDecoder *frameDecoder)
{
    this->dm = dm;
    this->frameDecoder = frameDecoder;  // shared instance owned by MetaRead
    metadata = new Metadata;

    thumbMax.setWidth(G::maxIconSize);
    thumbMax.setHeight(G::maxIconSize);

    connect(this, &Thumb::setValKey, dm, &DataModel::setValKey, Qt::QueuedConnection);
    connect(this, &Thumb::setValSf, dm, &DataModel::setValSf, Qt::QueuedConnection);

    // FrameDecoder→DataModel signals are connected once in MetaRead.
    connect(this, &Thumb::videoFrameDecode, frameDecoder, &FrameDecoder::addToQueue);

    isDebug = false;
}

Thumb::~Thumb()
{
    // frameDecoder is shared and owned by MetaRead — do not delete here.
}

void Thumb::abortProcessing()
{
    QString fun = "Thumb::abortProcessing";
    if (isDebug)
    {
        qDebug() << fun;
    }
    // FrameDecoder is shared across all Thumb/Reader instances; stopping it
    // here would flush other Readers' pending video work. The global flush
    // happens in MetaRead::abortProcessing.

    // Now wait until idle or timeout
    QDeadlineTimer deadline(500);
    QMutexLocker lock(&mutex);
    abort = true;
    while (!idle) {
        const int ms = int(deadline.remainingTime());
        if (!idleCondition.wait(&mutex, ms)) break; // break on timeout
    }
    // Don't reset abort here. Let the code that *restarts* work clear it.
}

void Thumb::setIdle()
{
    QMutexLocker lock(&mutex);
    if (idle) return;
    idle = true;
    idleCondition.wakeAll();  // notify waiters
}

void Thumb::setBusy()
{
    QMutexLocker lock(&mutex);
    idle = false;
}

void Thumb::checkOrientation(QImage &image, int orientation, int rotationDegrees)
{
    QString fun = "Thumb::checkOrientation";
    if (isDebug)
        qDebug().noquote()
            << fun.leftJustified(col0Width)
            << "isGuiThread =" << G::isGuiThread()
            ;
    // check orientation and rotate if portrait
    QTransform trans;
    int degrees = 0;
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

    if (isDebug)
    {
    qDebug().noquote()
             << fun.leftJustified(col0Width)
             << "orientation =" << orientation
             << "rotationDegrees   =" << rotationDegrees
             << "degrees =" << QString::number(degrees).leftJustified(3, ' ')
                ;
    }
}

void Thumb::setImageDimensions(QString &fPath, QSize fullSize, QSize previewSize, int row)
{
/*
    Publish an image's dimensions from the thumbnail path.

    TWO SIZES, AND THEY ARE NOT THE SAME FACT. G::WidthColumn is how big the
    IMAGE is -- what the table shows, what MPix and Dimensions and Aspect Ratio
    are derived from, and what gets catalogued. G::WidthOrigPreviewColumn is how
    big the EMBEDDED PREVIEW is, which the image cache uses to budget memory.

    THIS FUNCTION USED TO WRITE THE SAME NUMBER TO BOTH, which was right for the
    paths that decode the whole file and wrong for the ones that decode the
    embedded thumbnail. A HEIC took the second kind on both platforms
    (Heic::decodeThumbnail on Windows, macImageIOThumbnail on macOS, both of
    which return the PREVIEW), so its width was overwritten with 160 -- and
    whichever of the metadata read and the thumbnail decode landed last decided
    what the row said. DataModel::catalogRows then catalogued whatever was
    there, so the index could hold a preview's dimensions for an image. It was
    found by fingerprinting a row served from the catalog against the same row
    read from its file, which is the only reason it was visible at all.

    AN INVALID fullSize MEANS "I ONLY DECODED THE PREVIEW", and the image
    dimensions are then left alone rather than guessed at. The metadata read has
    already set them; if it failed they stay 0, which is honest and which the
    cache and the delegates already handle. Writing the preview's size there
    would be a plausible number that is wrong, and a wrong number is worse than
    a missing one precisely because nothing downstream can tell.
*/
    QString fun = "Thumb::setImageDimensions";
    if (isDebug)
        qDebug().noquote()
            << fun.leftJustified(col0Width)
            << "row =" << row;
    if (G::isLogger) G::log(fun, "row = " + QString::number(row));

    QString src = "Thumb::setImageDimensions";

    if (previewSize.isValid() && previewSize.height() > 0) {
        emit setValKey(fPath, G::WidthOrigPreviewColumn, previewSize.width(), instance, src);
        emit setValKey(fPath, G::HeightOrigPreviewColumn, previewSize.height(), instance, src);
    }

    if (fullSize.isValid() && fullSize.height() > 0) {
        const int w = fullSize.width();
        const int h = fullSize.height();
        emit setValKey(fPath, G::WidthColumn, w, instance, src);
        emit setValKey(fPath, G::HeightColumn, h, instance, src);
        emit setValKey(fPath, G::AspectRatioColumn,
                      QString::number(w * 1.0 / h, 'f', 2), instance, src);
        emit setValKey(fPath, G::DimensionsColumn,
                      QString::number(w) + "x" + QString::number(h), instance, src);
    }
    else if (!previewSize.isValid() || previewSize.height() == 0) {
        /*  Neither size is usable, which is what the old height==0 guard caught.
            Nothing to publish, and MetaLoaded below would be a lie. */
        QString msg = "Image width and/or height = 0.";
        G::issue("Warning", msg, "Thumb::setImageDimensions", dmRow, fPath);
        return;
    }

    emit setValKey(fPath, G::MetadataStatusColumn, G::MetaLoaded, instance, src);

}

void Thumb::loadFromVideo(QString &fPath, int dmRow)
{
/*
    see top of FrameDecoder.cpp for documentation
*/
    QString fun = "Thumb::loadFromVideo";
    // if (isDebug)
        qDebug().noquote()
            << fun.leftJustified(col0Width)
            << "row =" << dmRow
            << "isGUI =" << G::isGuiThread()
            << fPath
            ;
    if (G::isLogger) G::log(fun, fPath);

    if (!abort)
        emit videoFrameDecode(fPath, G::maxIconSize, "dmThumb", dmRow, dm->instance);
    // NEW: Tell MetaRead the icon is "loaded" so it doesn't get stuck in a redo loop
    // and prematurely abort before calling folderChangeCompleted()
    emit setValKey(fPath, G::IconLoadedColumn, true, dm->instance, "Thumb::loadFromVideo");
}

bool Thumb::netReady(const QString &fPath)
{
/*
    A thumbnail made from the whole image -- a TIFF with none of its own, a PNG -- reads
    the whole file. On a network share that is the link's speed (a 272 MB TIFF: ~30 s
    at 9 MB/s), and every reader doing it at once made none of them finish. NetFetch
    reads it once, two at a time, with progress in the status bar, stoppable by Esc;
    the decode after it reads from memory. A local or small file returns at once.
*/
    if (lastNetStopped) return false;       // stopped already in this loadThumb
    QString err;
    const int want = instance;
    const NetFetch::Result r = NetFetch::instance().fetch(fPath, [this, want] {
        return abort || G::stop || want != G::dmInstance.load();
    }, &err);
    switch (r) {
    case NetFetch::Result::Ok:
        return true;
    case NetFetch::Result::Cancelled:
        lastNetStopped = true;
        return false;
    case NetFetch::Result::Failed:
        G::issueDedup("Warning", "Could not read the file from the network: " + err,
                      "Thumb::netReady", dmRow, fPath);
        return false;
    case NetFetch::Result::Aborted:
        break;
    }
    return false;
}

Thumb::Status Thumb::loadFromEntireFile(QString &fPath, QImage &image, int row,
                                        QSize knownFull)
{
    QString fun = "Thumb::loadFromEntireFile";
    if (isDebug)
        qDebug().noquote()
            << fun.leftJustified(col0Width)
            << "row =" << row << fPath;
    if (G::isLogger)
        G::log(fun, fPath);
    if (instance != dm->instance) {
        return Status::Fail;
    }

    QFile imFile(fPath);
    if (imFile.isOpen()) {
        G::log(fun, fPath + " isAlready open");
        return Status::Open;
    }

    if (!netReady(fPath)) return Status::Fail;
    QImageReader qReader(fPath);
    qReader.setAutoTransform(false);
    const QSize srcSize = qReader.size();
    if (srcSize.isValid()) {
        const QSize target = srcSize.scaled(thumbMax, Qt::KeepAspectRatio);
        qReader.setScaledSize(target);
    }

    if (!abort && !qReader.read(&image)) {
        QString msg = "Could not read thumb using QImageReader::read: "
                      + qReader.errorString();
        G::issue("Warning", msg, "Thumb::loadFromEntireFile", dmRow, fPath);
        return Status::Fail;
    }

    /*  srcSize is QImageReader::size() -- the FULL image. When it is invalid no
        scaled size was set either, so the image just read IS the full image and
        serves as both. */
    /*  knownFull is the metadata read's answer, and it WINS. QImageReader::size()
        looks like the full image and is not reliably so: on macOS a raw goes
        through the ImageIO plugin, which reports the dimensions of whatever
        representation it decoded -- for a NEF that was the 160px embedded
        preview. Trusting it overwrote a correct 6016 with 160, and since only
        the thumbnail path writes these columns there was nothing to put it
        back.

        So the file's own header, already parsed, is preferred; srcSize is the
        fallback for the formats that have no metadata read of their own. */
    const QSize fullSize = knownFull.isValid() && knownFull.height() > 0
                               ? knownFull
                               : (srcSize.isValid() ? srcSize : image.size());
    if (!abort) setImageDimensions(fPath, fullSize, image.size(), row);

    if (image.isNull()) {
        QString msg = "Null image returned from thumbReader.";
        G::issue("Warning", msg, "Thumb::loadFromEntireFile", dmRow, fPath);
        return Status::Fail;
    }

    return Status::Success;
}

Thumb::Status Thumb::loadFromJpgData(QString &fPath, QImage &image)
{
    QString fun = "Thumb::loadFromJpgData";
    if (G::isLogger) G::log(fun, fPath);
    if (isDebug)
        qDebug().noquote()
            << fun.leftJustified(col0Width)
            << fPath
            ;

    QFile imFile(fPath);
    if (imFile.isOpen()) {
        QString msg = "File is already open.";
        G::issue("Warning", msg, "Thumb::loadFromJpgData", dmRow, fPath);
        return Status::Open;
    }

    if (abort) return Status::Fail;

    if (imFile.open(QIODevice::ReadOnly)) {
        bool success = false;
        QString why = "aborted";
        if (!abort) {
            if (imFile.seek(offsetThumb)) {
                QByteArray buf = imFile.read(lengthThumb);
                if (buf.size() < qsizetype(lengthThumb))
                    G::issueDedup("Warning", "Embedded thumbnail is shorter than its stated "
                                  "length (the file may be truncated)",
                                  "Thumb::loadFromJpgData", dmRow, fPath);
                success =  image.loadFromData(buf, "JPEG");
                /* Embedded thumb is JPEG for all current formats; fall back to
                   Qt format auto-detection (content sniffing) in case a format
                   stores a non-JPEG thumb. */
                if (!success) success = image.loadFromData(buf);
                if (!success) why = DecodeReason::fromData(buf, nullptr);
            }
            else why = "the thumbnail offset is past the end of the file";
        }
        imFile.close();
        if (image.isNull()) {
            QString msg = "Null image: " + why;
            G::issue("Warning", msg, "Thumb::loadFromJpgData", dmRow, fPath);
            return Status::Fail;
        }
        if (success) return Status::Success;
        else return Status::Fail;
    }
    else {
        /* Status::Open is retried as "busy" for about a second; a file that cannot be
           opened at all (permission, offline volume) only looks busy, so say why. */
        G::issueDedup("Warning", "Thumbnail: could not open the file: " +
                      imFile.errorString(), "Thumb::loadFromJpgData", dmRow, fPath);
        return Status::Open;
    }
}

Thumb::Status Thumb::loadFromTiff(QString &fPath, QImage &image, int dmRow,
                                  const ImageMetadata &m)
{
/*
    From Tiff::parse set during DataModel::DataModel::addMetadataForItem
        - m.offsetThumb
        - m.lengthThumb
        - m.thumbFormat
        - m.isEmbeddedThumbMissing

        Based on priority:
            1. IRB Jpg thumb
            2. else chained IFD tiff thumb
            3. else subIFD tiff thumb
            4. else m.isEmbeddedThumbMissing = true, then sample main tiff

*/
    QString fun = "Thumb::loadFromTiff";
    if (G::isLogger) G::log(fun, fPath);
    if (isDebug)
        qDebug().noquote()
            << fun.leftJustified(col0Width)
            << "row =" << dmRow
            << "m.offsetThumb =" << m.offsetThumb
            << "m.m.isEmbeddedThumbMissing =" << m.isEmbeddedThumbMissing
            << fPath
            ;

    if (abort) return Status::Fail;

    QFile imFile(fPath);
    if (imFile.isOpen()) {
        QString msg = "File is already open.";
        G::issue("Warning", msg, "Thumb::loadFromTiff", dmRow, fPath);
        return Status::Open;
    }

    if (abort) return Status::Fail;
    Tiff tiff("Thumb::loadFromTiff");
    if (abort) return Status::Fail;

    // if no thumbnail then sample full image
    if (m.isEmbeddedThumbMissing) {
        if (!netReady(fPath)) return Status::Fail;
        if (!tiff.readSample(fPath, &image, G::maxIconSize, m.offsetFull)) {
            QString errMsg = "Could not sample the TIFF: " + Tiff::takeLibTiffError();
            G::issue("Error", errMsg, "Thumb::loadFromTiff", dmRow, fPath);
            // qDebug() << fun << errMsg;
            return Status::Fail;
        }
    }
    // read thumbnail
    else {
        if (!tiff.read(fPath, &image, m.offsetThumb)) {
            QString errMsg = "Could not read the TIFF thumbnail: " + Tiff::takeLibTiffError();
            G::issue("Error", errMsg, "Thumb::loadFromTiff", dmRow, fPath);
            return Status::Fail;
        }
        embeddedThumbSrgb = true;           // see sourceColorSpace
    }

    image = image.scaled(G::maxIconSize, G::maxIconSize, Qt::KeepAspectRatio, Qt::FastTransformation);
    return Status::Success;
}

Thumb::Status Thumb::loadFromHeic(QString &fPath, QImage &image)
{
    QString fun = "Thumb::loadFromHeic";
    if (isDebug)
        qDebug().noquote()
            << fun.leftJustified(col0Width)
            << fPath
            ;
    if (G::isLogger) G::log(fun, fPath);

    if (abort) return Status::Fail;
    QFile imFile(fPath);
    if (imFile.isOpen()) {
        return Status::Open;
    }

    #ifdef Q_OS_WIN
    Heic heic;
    // try to read heic thumbnail
    if (heic.decodeThumbnail(fPath, image)) {
        if (image.isNull()) {
            QString msg = "Could not read thumb using Heic::decodeThumbnail.";
            G::issue("Warning", msg, "Thumb::loadFromHeic", dmRow, fPath);
            return Status::Fail;
        }
        return Status::Success;
    }

    // try read entire image
    if (heic.decodePrimaryImage(fPath, image)) {
        if (image.isNull()) {
            QString msg = "Could not read thumb using Heic::decodePrimaryImage.";
            G::issue("Warning", msg, "Thumb::loadFromHeic", dmRow, fPath);
            return Status::Fail;
        }
        return Status::Success;
    }

    return Status::Fail;
    #else
    if (abort) return Status::Fail;

    #ifdef Q_OS_MAC
    // Fast path: ImageIO returns the embedded thumbnail when present, or
    // decodes at the requested size. Either is far cheaper than a full
    // QImage::load() + scaled() of the primary image.
    if (macImageIOThumbnail(fPath, G::maxIconSize, image) && !image.isNull()) {
        decodeConverted = true;             // ImageIO converted it (sourceColorSpace)
        return Status::Success;
    }
    #endif

    // Fallback: Heic via Qt's image plugin (Mac native; Linux kimageformats).
    if (image.load(fPath)) {
        if (image.isNull()) {
            QString msg = "Could not read thumb using QImage::load.";
            G::issue("Warning", msg, "Thumb::loadFromHeic", dmRow, fPath);
            return Status::Fail;
        }
        return Status::Success;
    }
    return Status::Fail;
    #endif
}

Thumb::Status Thumb::loadFromJxl(QString &fPath, QImage &image, const ImageMetadata &m)
{
/*
    A JPEG XL thumbnail, cheapest source first (Jxl::DecodeThumb): the codestream's
    preview frame; the Exif IFD1 JPEG, if parseJXL found one in a plain Exif box (the
    offsetThumb/lengthThumb members); the 1:8 DC image of a lossy file; a full decode.
    Each must reach the thumbnail size (or the image's own) to be used.

    The Exif JPEG is checked against the codestream size like any embedded thumb
    (Image/stalethumb.h), and like a TIFF's it is taken to be sRGB (embeddedThumbSrgb):
    the file's profile describes the codestream, not the thumbnail.

    Measured on a 24 MP lossy file: the DC image 58 ms, a full decode 90 ms (both on the
    pool); a lossless file has no DC step and decodes in full. With G::isPerfProbe each
    thumbnail logs [JxlThumb] with its source and time, to confirm the order on a real
    folder.
*/
    QString fun = "Thumb::loadFromJxl";
    if (G::isLogger) G::log(fun, fPath);
    if (isDebug) qDebug().noquote() << fun.leftJustified(col0Width) << fPath;
    if (abort) return Status::Fail;

    const int longSide = G::maxIconSize;
    const bool haveExifThumb = offsetThumb && lengthThumb;
    auto tryExif = [&]() -> bool {
        if (!haveExifThumb || abort) return false;
        QImage exifThumb;
        if (loadFromJpgData(fPath, exifThumb) != Status::Success) return false;
        const int need = qMin(longSide, qMax(m.width, m.height));
        if (qMax(exifThumb.width(), exifThumb.height()) < need) return false;
        if (m.width > 0 && m.height > 0
            && StaleThumb::embeddedIsStale(exifThumb.size(), m.width, m.height)) {
            G::issueDedup("Comment", "Exif thumbnail does not match the JPEG XL image; "
                          "decoding the image instead", fun, dmRow, fPath);
            return false;
        }
        image = exifThumb;
        return true;
    };

    QElapsedTimer t;
    t.start();
    Jxl::ThumbSource source = Jxl::ThumbSource::None;
    QString err;
    if (!Jxl::DecodeThumb(fPath, longSide, image, source, tryExif, &err)) {
        if (!abort)
            G::issue("Warning", "Could not read the JPEG XL thumbnail: " + err, fun,
                     dmRow, fPath);
        image = QImage();
        return Status::Fail;
    }
    if (source == Jxl::ThumbSource::Other) embeddedThumbSrgb = true;
    if (G::isPerfProbe)
        qDebug().noquote() << "[JxlThumb]" << Jxl::ThumbSourceName(source)
                           << t.elapsed() << "ms" << image.size() << fPath;
    return Status::Success;
}

Thumb::Status Thumb::loadFromImageIO(QString &fPath, QImage &image)
{
/*
    Decode a thumbnail via the platform image framework. Used as a fallback for
    Canon CR3 files shot in HDR PQ mode, whose embedded THMB/preview is a
    headerless HEVC bitstream (not JPEG), so loadFromJpgData cannot decode it.
    On macOS, ImageIO natively supports CR3 and returns the embedded preview
    (or a downscaled decode of the raw). On Windows there is no safe equivalent
    here (libheif rejects CR3 and Heic::decodeThumbnail does not guard read
    failures), so this returns Fail and loadThumb falls through to
    loadFromEntireFile.
*/
    QString fun = "Thumb::loadFromImageIO";
    if (G::isLogger) G::log(fun, fPath);
    if (isDebug)
        qDebug().noquote() << fun.leftJustified(col0Width) << fPath;

    if (abort) return Status::Fail;

    #ifdef Q_OS_MAC
    if (macImageIOThumbnail(fPath, G::maxIconSize, image) && !image.isNull()) {
        decodeConverted = true;             // ImageIO converted it (sourceColorSpace)
        return Status::Success;
    }
    return Status::Fail;
    #else
    Q_UNUSED(fPath)
    Q_UNUSED(image)
    return Status::Fail;
    #endif
}

void Thumb::presetOffset(uint offset, uint length)
{
/*
    MetaRead reads the metadata and then the thumbnail.  If the thumbnail is embedded
    the offset and length are in the metadata, which is saved in the DataModel.  The
    thumbnail is decoded next, but the DataModel may not yet have been updated, so the
    MetaRead Reader presets the offset and length here.
*/
    QString fun = "Thumb::presetOffset";
    if (isDebug)
        qDebug().noquote()
            << fun.leftJustified(col0Width)
            << "offset =" << offset << "length =" << length << "isGUI =" << G::isGuiThread();
    if (G::isLogger) G::log(fun);
    offsetThumb = offset;
    lengthThumb = length;
    isPresetOffset = true;
}

QColorSpace Thumb::sourceColorSpace(const QImage &image, const QString &fPath,
                                    const QString &ext, const ImageMetadata &m) const
{
/*
    What a thumbnail's decoded pixels are encoded in, for loadThumb to convert to sRGB.
    Invalid = nothing to do (sRGB already, or the decoder converted them).

    THE SAME RULE AS THE LOUPE (ImageDecoder::colorManage / sourceIcc): the file's
    embedded profile, for formats in Metadata::iccFormats, otherwise sRGB. A profile-less
    file is NOT converted by its color-space id, because the loupe does not do that
    either and the two must agree.

      1. A decoder that tagged the image (Qt's JPEG / PNG / TIFF readers read the
         embedded profile) has said what it is.
      2. Otherwise the pixels are the file's own -- its embedded thumbnail, Winnow's TIFF
         reader, libheif -- and are in the FILE's space: m.iccBuf, but only when m is
         THIS file's. On an icon-only read Reader::readIcon hands over whatever m it
         last had, which can be the previous row's. Then the model row, found by path
         (RowStore reads are locked, so this is safe on a Reader thread).
      3. EXCEPT A TIFF'S EMBEDDED THUMBNAIL (embeddedThumbSrgb). The TIFF's profile
         (tag 34675 in IFD0) describes the main image only; Lightroom's 256 px SubIFD
         and Photoshop's IRB JPEG thumbnail are written in sRGB. Converting one from a
         ProPhoto profile converted it twice: a Lightroom ProPhoto TIFF of blue water
         showed cyan in the grid and deep blue in the loupe. A sampled main image
         (isEmbeddedThumbMissing) still takes the file's profile.
*/
    if (decodeConverted) return QColorSpace();
    if (image.colorSpace().isValid())
        return image.colorSpace() == QColorSpace(QColorSpace::SRgb) ? QColorSpace()
                                                                     : image.colorSpace();
    if (embeddedThumbSrgb) return QColorSpace();
    if (!metadata || !metadata->iccFormats.contains(ext)) return QColorSpace();

    QByteArray icc;
    if (m.fPath == fPath) icc = m.iccBuf;
    else if (dm) {
        const int row = dm->rowFromKey(fPath);
        if (row >= 0) icc = dm->index(row, G::ICCBufColumn).data().toByteArray();
    }
    if (icc.isEmpty()) return QColorSpace();
    const QColorSpace cs = QColorSpace::fromIccProfile(icc);
    if (!cs.isValid() || cs == QColorSpace(QColorSpace::SRgb)) return QColorSpace();
    return cs;
}

bool Thumb::showsDeveloped()
{
    return G::operationMode == G::OperationMode::Develop
           || G::previewSource == G::PreviewSource::Developed;
}

bool Thumb::canShowDefaultRender(const QString &rowKey, bool hasRecipe)
{
    if (hasRecipe || !showsDeveloped()) return false;
    return RawFormat::HasSensorDecoder(
        QFileInfo(VersionKey::sourceOf(rowKey)).suffix().toLower());
}

QByteArray Thumb::defaultRenderKeyOf(const QString &rowKey)
{
    return Metadata::defaultRenderKey(rowKey).toLatin1();
}

QImage Thumb::defaultRenderIcon(const QString &rowKey, bool hasRecipe,
                                qint64 srcSize, qint64 srcMtime)
{
/*
    See the header. The pixels arrive oriented (developCompositeStack), so they must not
    be turned again.
*/
    if (!canShowDefaultRender(rowKey, hasRecipe)) return QImage();
    const QByteArray jpg = DevPreviewCache::instance().defaultRenderThumb(
        rowKey, &Thumb::defaultRenderKeyOf, srcSize, srcMtime);
    QImage im;
    if (jpg.isEmpty() || !im.loadFromData(jpg, "JPG") || im.isNull()) return QImage();
    if (qMax(im.width(), im.height()) > G::maxIconSize)
        im = im.scaled(G::maxIconSize, G::maxIconSize, Qt::KeepAspectRatio,
                       Qt::SmoothTransformation);
    im.convertTo(QImage::Format_RGB32);
    return im;
}

bool Thumb::loadDevThumb(QString &fPath, QImage &image)
{
/*
    The 256px JPEG of the developed image cached in the XMP sidecar
    (winnow:DevelopPreview), or false when there is none.

    Metadata::readDevThumb returns nothing unless the stored key still matches the
    recipe beside it, so a sidecar rewritten by another application can never show stale
    pixels here -- it just falls through to the camera thumbnail. It also returns
    immediately when no sidecar exists, which is the common case and costs one stat.

    The image arrives already oriented and cropped (developCompositeStack applies EXIF
    rotation and geometry), so the caller must NOT rotate it again.
*/
    /* Original: the user has asked for the camera's picture, so the developed thumbnail is
       the wrong answer even where one exists. Develop mode always shows developed -- you
       cannot edit what you cannot see -- regardless of the setting. */
    if (!showsDeveloped()) return false;

    const QByteArray jpg = Metadata::readDevThumb(fPath);
    if (jpg.isEmpty()) return false;
    if (!image.loadFromData(jpg, "JPG") || image.isNull()) return false;

    /* Written at G::maxIconSize, but a preview from an older build or a larger icon
       setting must not paint over its cell. */
    if (image.width() > thumbMax.width() || image.height() > thumbMax.height())
        image = image.scaled(thumbMax, Qt::KeepAspectRatio, Qt::FastTransformation);
    image.convertTo(QImage::Format_RGB32);
    return true;
}

/*  Accumulate an interval into one of the icon-decomposition probes (G::isPerfProbe).
    Atomic because the Reader threads all run this concurrently; the totals therefore sum
    to more than the wall clock, which is what makes them comparable to each other. */
struct ScopedIconNs {
    std::atomic<qint64> &acc;
    QElapsedTimer t;
    bool on;
    ScopedIconNs(std::atomic<qint64> &a, bool on_) : acc(a), on(on_) { if (on) t.start(); }
    ~ScopedIconNs() {
        if (on) acc.fetch_add(t.nsecsElapsed(), std::memory_order_relaxed);
    }
};

bool Thumb::loadVersionThumb(const QString &key, int dmRow, QImage &image,
                             int instance, Metadata *metadata, QString src)
{
/*
    A version is a different edit of the same photograph. Its icon is its own 256px
    developed preview from winnow:Versions when that preview was made from the
    version's current recipe -- the same key check Metadata::readDevThumb makes for the
    master. Otherwise (an identity version, or a stale preview) it is the SOURCE file's
    original camera thumbnail: the as-shot picture is the honest fallback, and the
    master's developed thumbnail would be the wrong edit. The devPreview builder fills
    the version's own preview in.

    Never ThumbCache::putImage: that index is keyed by file path.
*/
    const QString srcPath = VersionKey::sourceOf(key);
    const int id = VersionKey::idOf(key);
    if (id <= 0) return false;

    const ImageVersion v = Versions::readVersion(srcPath, id);
    if (v.id && v.isDeveloped() && !v.preview.isEmpty()
        && v.previewKey == Metadata::devPreviewKey(v.develop, key)) {
        if (image.loadFromData(QByteArray::fromBase64(v.preview), "JPG") && !image.isNull()) {
            if (qMax(image.width(), image.height()) > G::maxIconSize)
                image = image.scaled(G::maxIconSize, G::maxIconSize, Qt::KeepAspectRatio,
                                     Qt::SmoothTransformation);
            image = image.convertToFormat(QImage::Format_RGB32);
            return true;
        }
    }

    // an unedited version's own default render, as the loupe shows it
    image = defaultRenderIcon(key, v.id && v.isDeveloped());
    if (!image.isNull()) return true;

    // the source's original thumbnail: the index first, then the file
    image = ThumbCache::instance().getImage(srcPath, false);
    if (!image.isNull()) return true;
    if (!metadata) return false;

    if (!metadata->loadImageMetadata(QFileInfo(srcPath), dmRow, instance, true, true,
                                     false, true, src, true))
        return false;
    ImageMetadata srcMeta = metadata->m;
    srcMeta.developEdited = false;              // the as-shot picture, not the master's
    if (srcMeta.offsetThumb && srcMeta.lengthThumb)
        presetOffset(srcMeta.offsetThumb, srcMeta.lengthThumb);
    QString p = srcPath;
    return loadThumb(p, dmRow, image, instance, srcMeta, src) && !image.isNull();
}

bool Thumb::loadThumb(QString &fPath, int dmRow , QImage &image, int instance,
                      const ImageMetadata &m, QString src)
{
/*
    Load a thumbnail preview as a decoration icon in the datamodel dm in column 0.
    Raw, jpg, heic and tif files can contain smaller previews. Check if they do and
    load the smaller preview as that is faster than loading the entire full
    resolution image just to get a thumbnail. This thumbnail is used by the grid and
    filmstrip views.

    - if video then loadFromVideo
    - set isEmbeddedThumb
    - get thumb:
        - if isEmbeddedThumb loadFromJpgData
        - if heic loadFromHeic
        - if tif loadFromTiff
        - else loadFromEntireFile

    Called by Reader::readIcon.
*/
    QString fun = "Thumb::loadThumb";
    if (isDebug)
        qDebug().noquote()
            << fun.leftJustified(col0Width)
            << "Instance =" << instance << src << fPath;
    if (G::isLogger) G::log(fun, fPath);

    setBusy();
    abort = false;
    lastWasDevThumb = false;
    lastNetStopped = false;
    this->dmRow = dmRow;

    if (G::instanceClash(instance, "Thumb::loadThumb")) {
        QString msg = "Instance clash.";
        G::issueDedup("Comment", msg, "Thumb::loadThumb", dmRow, fPath);
        if (isDebug)
        {
        qDebug().noquote()
            << fun.leftJustified(col0Width)
            << "Instance Clash" << "row =" << dmRow
            << "G::instance =" << G::dmInstance << "instance =" << instance
            << fPath;
        }
        return false;
    }
    this->instance = instance;
    // a version row's key is not a file (Utilities/versionkey.h)
    if (FileOps::refuseVersionKey(fPath, "Thumb::loadThumb")) return false;

    QFileInfo fileInfo(fPath);
    QString ext = fileInfo.suffix().toLower();
    const bool isHeicExt = (ext == "heic");
    bool heicSniffed = false;
    bool isHeicContent = false;

    // videos are loaded using videoFrameDecode
    bool isVideo = metadata->videoFormats.contains(ext);
    if (isVideo) {
        if (G::renderVideoThumb) {
            if (!abort) loadFromVideo(fPath, dmRow);
            idle = true;
            return true;
        }
    }

    /* A cached develop preview wins over the camera's embedded thumbnail: it is what the
       image actually looks like now. Checked here, BEFORE the permission fiddling and the
       retry loop, because it reads the sidecar and never touches the image file -- and
       before the tail below, which scales and applies checkOrientation. The preview comes
       out of developCompositeStack already rotated and cropped, so running it through
       that tail would rotate it a second time. */
    {
        ScopedIconNs _t(G::probeIconDevThumbNs, G::isPerfProbe);
        if (!abort && loadDevThumb(fPath, image)) {
            lastWasDevThumb = true;
            setIdle();
            if (G::isPerfProbe) G::probeIconCount.fetch_add(1, std::memory_order_relaxed);
            return true;
        }
        // an unedited raw's default render, likewise (Reader has usually asked already)
        if (!abort) {
            const QImage icon = defaultRenderIcon(fPath, m.developEdited);
            if (!icon.isNull()) {
                image = icon;
                lastWasDevThumb = true;
                setIdle();
                return true;
            }
        }
    }

    // check permissions
    oldPermissions = fileInfo.permissions();
    if (!(oldPermissions & QFileDevice::ReadUser)) {
        QFileDevice::Permissions newPermissions = fileInfo.permissions() | QFileDevice::ReadUser;
        QFile(fPath).setPermissions(newPermissions);
    }

    if (abort) {idle = true; return false;}

    // get offset and length (both zero if not embedded thumb)
    if (!isPresetOffset) {
        offsetThumb = m.offsetThumb;
        lengthThumb = m.lengthThumb;
    }
    isPresetOffset = false;
    isEmbeddedThumb = offsetThumb && lengthThumb;
    if (isDebug)
    qDebug().noquote()
             << fun.leftJustified(col0Width)
             << "dmRow =" << dmRow
             << "offsetThumb =" << offsetThumb
             << "lengthThumb =" << lengthThumb
             << "isEmbeddedThumb =" << isEmbeddedThumb
             << fPath
                ;

    Status status = Status::None;
    decodeConverted = false;
    embeddedThumbSrgb = false;
    int attempts = 0;
    int maxAttempts = 10;

    /*  THE LOADER LOOP IS THE FIRST OF THE FIVE PROBED STAGES -- the file read and the
        JPEG (or HEIC/TIFF) decode. The 100 ms retry waits are inside it and are counted
        separately by G::probeThumbRetryCount, so a large load(ms) with a nonzero
        thumbRetries is contention, not decode. */
    QElapsedTimer tLoad;
    if (G::isPerfProbe) tLoad.start();

    // try up to 10 times if file is open (probably ImageCaching)
    while ((status == Status::None || status == Status::Open) && attempts < maxAttempts) {

        if (abort) {idle = true; return false;}

        /*  Try again after 100 ms.  A PLAIN SLEEP, not G::wait: this runs on a Reader's
            own thread inside a queued Reader::read, and G::wait's nested event loop would
            run that thread's other queued calls in the middle of this load -- including
            MetaRead's BlockingQueued Reader::stop, which quits the thread under it.
            Abort is unaffected: Thumb::abortProcessing sets the flag directly from the
            caller's thread, and it is tested on both sides of the wait. */
        if (status == Status::Open) {
            attempts++;
            if (G::isPerfProbe) G::probeThumbRetryCount.fetch_add(1, std::memory_order_relaxed);
            QThread::msleep(100);
        }
        if (abort) {idle = true; return false;}

        /* Raw image file or tiff with embedded jpg thumbnail. The embedded thumb
           is JPEG for all current formats; the only non-JPEG embedded thumbs are
           TIFF-format thumbs in tif IFDs, which leave lengthThumb == 0 (so
           isEmbeddedThumb is false) and are handled by loadFromTiff below.
           loadFromJpgData also content-sniffs as a fallback for safety. */
        /*  JPEG XL: its own order of sources, the Exif thumbnail among them
            (loadFromJxl). Never the full size: an invalid QSize says so, as for HEIC. */
        if (ext == "jxl" && !abort) {
            status = loadFromJxl(fPath, image, m);
            if (status == Status::Success) {
                setImageDimensions(fPath, QSize(), image.size(), dmRow);
                break;
            }
        }

        if (isEmbeddedThumb) {
            status = loadFromJpgData(fPath, image);
            /*  A STALE EMBEDDED THUMB (Image/stalethumb.h): the image was rotated by a
                tool that left its thumbnail behind. It is dropped, the icon is made
                from the image itself, and MW is told so it can offer the repair.
                Judged against the FRAME HEADER, not m.width/m.height: a catalog row
                can still hold the size Jpeg::parse once took from the Exif tags,
                which is wrong in exactly these files -- it both invented ~100 false
                reports and hid real ones. The file is open for the thumb anyway; the
                header walk is a few small reads. Unreadable header = never stale. */
            if (status == Status::Success && StaleThumb::isChecked(ext)) {
                const QSize frame = StaleThumb::jpegFrameSize(fPath);
                if (StaleThumb::embeddedIsStale(image.size(), frame.width(),
                                                frame.height())) {
                    QString msg = "Embedded thumbnail orientation does not match the "
                                  "image; building the thumbnail from the image.";
                    G::issueDedup("Comment", msg, "Thumb::loadThumb", dmRow, fPath);
                    isEmbeddedThumb = false;
                    image = QImage();
                    status = Status::None;
                    emit staleEmbeddedThumb(fPath);
                }
            }
            if (status == Status::Success) {
                // a TIFF's IRB JPEG thumbnail is sRGB (see sourceColorSpace)
                if (ext == "tif" || ext == "tiff") embeddedThumbSrgb = true;
                break;
            }
        }

        /* Canon CR3 shot in HDR PQ mode stores its embedded preview as a
           headerless HEVC bitstream rather than JPEG, so loadFromJpgData above
           fails. Decode the thumbnail with the platform image framework
           (ImageIO supports CR3 on macOS). Standard CR3 files succeed in
           loadFromJpgData above and never reach here. The Open guard preserves
           the file-locked retry loop. */
        if (ext == "cr3" && status != Status::Success && status != Status::Open) {
            status = loadFromImageIO(fPath, image);
            if (status == Status::Success) break;
        }

        /*  A HEIC WITH THE WRONG EXTENSION IS STILL A HEIC. Phones and conversion tools
            hand out .JPG files whose contents are ftypheic -- Metadata::parseJPG already
            sniffs for exactly that and reroutes -- and here the mislabelled file simply
            failed the JPEG path and fell through to the generic reader, which cannot read
            it either, so it ended up with the error icon. Sniffed only ONCE and only
            after the extension's own path has failed, so a folder of real JPEGs pays
            nothing for it. */
        if (!isHeicExt && !heicSniffed && status != Status::Success
                       && status != Status::Open) {
            heicSniffed = true;
            isHeicContent = sniffHeic(fPath);
        }

        if (isHeicExt || isHeicContent) {
            status = loadFromHeic(fPath, image);
            if (status == Status::Success) {
                /*  The HEIC paths return the EMBEDDED PREVIEW on both platforms
                    (Heic::decodeThumbnail, macImageIOThumbnail), so there is no
                    full size to publish -- an invalid QSize says so rather than
                    passing the preview off as the image. */
                if (!abort) setImageDimensions(fPath, QSize(), image.size(), dmRow);
                break;
            }
        }

        if (ext == "tif" && G::useMyTiff) {
            if (!abort) status = loadFromTiff(fPath, image, dmRow, m);
            if (status == Status::Success) break;

            // if (m.isEmbeddedThumbMissing) {
            //     // process on another thread
            //     qDebug().noquote() << fun.leftJustified(col0Width) << dmRow << "no embedded thumb";
            //     tiffThumbDecoder->addToQueue(fPath, dmIdx, instance, m.offsetFull);
            // }
            // else {
            //     qDebug().noquote() << fun.leftJustified(col0Width) << dmRow << "embedded thumb";
            //     if (!abort) status = loadFromTiff(fPath, image, dmRow, m);
            //     if (status == Status::Success) break;
            // }
        }

        // all other image files
        // read the image file (supported by Qt), scaling to thumbnail size
        if (!abort) status = loadFromEntireFile(fPath, image, dmRow,
                                                QSize(m.width, m.height));
        if (status == Status::Success) break;

    }

    /*  Closes the load(ms) interval. A read that aborted early returns above without
        recording, which is what we want: an aborted read is not a decode. */
    if (G::isPerfProbe)
        G::probeIconLoadNs.fetch_add(tLoad.nsecsElapsed(), std::memory_order_relaxed);

    if (abort) {idle = true; return false;}

    QFile(fPath).setPermissions(oldPermissions);

    if (status == Status::Success) {
        /* Read before scaling: the source space is the decoded image's tag, if any. */
        const QColorSpace srcSpace = sourceColorSpace(image, fPath, ext, m);
        {
            ScopedIconNs _t(G::probeIconScaleNs, G::isPerfProbe);
            // scale to max icon size
            image = image.scaled(thumbMax, Qt::KeepAspectRatio);
            image.convertTo(QImage::Format_RGB32);
        }
        /* THUMBNAILS ARE sRGB, like the developed thumbnails in the sidecars and the
           devPreviews. A wide-gamut file's pixels used to go into the icon (and into
           ThumbCache) as they were, so an Adobe RGB export showed about a quarter less
           saturated in the grid than in the loupe, which converts through the same
           embedded profile (ImageDecoder::colorManage). Converted after the scale, so
           it costs a 256 px image. */
        if (srcSpace.isValid()) {
            image.setColorSpace(srcSpace);
            image.convertToColorSpace(QColorSpace::SRgb);
            image.setColorSpace(QColorSpace());     // the cache stores untagged sRGB
        }

        // rotate if there is orientation metadata
        if (!abort)
            if (metadata->rotateFormats.contains(ext)) {
                ScopedIconNs _t(G::probeIconOrientNs, G::isPerfProbe);
                /* less the turn the embedded preview already has (Nikon Capture,
                   Metadata/previewturn.h) */
                checkOrientation(image,
                                 PreviewTurn::forPreview(m.orientation, m.previewTurn),
                                 m.rotationDegrees);
            }
        if (G::isPerfProbe) G::probeIconCount.fetch_add(1, std::memory_order_relaxed);
    }

    setIdle();

    if (status == Status::Success) return true;
    else return false;
}


