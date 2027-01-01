#include "Develop/rawrender.h"
#include "Metadata/metadata.h"
#include "Utilities/geo.h"
#include "Metadata/previewturn.h"
#include "Utilities/cloudroots.h"
#include <QDebug>
#include <QCryptographicHash>
#include <QStorageInfo>
#include <QMutexLocker>
#include "ImageFormats/Heic/heic.h"
#include "ImageFormats/Jxl/jxl.h"
#include "ImageFormats/Jxl/jxlboxes.h"
#include "Main/global.h"
#include "Metadata/metareport.h"
#include "Metadata/metatext.h"
#include "Metadata/keywordpaths.h"   // keywordFold, for writeXMP's change detection
#include "Cache/devpreviewcache.h"
#include "Utilities/fileops.h"
#include "Utilities/versionkey.h"
#include "ImageFormats/Raw/decoderrevision.h"
#include "Develop/developrevision.h"
#include "Develop/bodybaseline.h"
#include "ImageFormats/Raw/applerawdecode.h"
#include "Metadata/versions.h"
#include "Metadata/stacks.h"
#include "Metadata/colorspaces.h"
#include "Develop/editstack.h"
#include "Develop/Transform/croptransform.h"
#include "Metadata/xmpembed.h"
#include "ImageFormats/Video/mov.h"
#include "Metadata/createddate.h"

Metadata::Metadata(QObject *parent) : QObject(parent)
{
    if (G::isLogger) G::log("Metadata::Metadata");
    // some initialization
    initOrientationHash();
    initSupportedFiles();
    initSupportedLabelsRatings();
    p.report = false;

    canon = new Canon;
    canonCR3 = new CanonCR3;
    dng = new DNG;
    fuji = new Fuji;
    nikon = new Nikon;
    olympus = new Olympus;
    panasonic = new Panasonic;
    sony = new Sony;
    tiff = new Tiff("Metadata::Metadata");

    #ifdef Q_OS_WIN
    exifToolPath = qApp->applicationDirPath() + "/et.exe";
    #endif
    #ifdef Q_OS_MAC
    exifToolPath = qApp->applicationDirPath() + "/ExifTool/exiftool";
    #endif
    #ifdef Q_OS_LINUX
    /* The copy bundled beside the exe (the AppImage's, the same ExifTool the Mac ships),
       else the distro's (libimage-exiftool-perl) for a build-tree run. */
    exifToolPath = qApp->applicationDirPath() + "/ExifTool/exiftool";
    if (!QFileInfo::exists(exifToolPath))
        exifToolPath = QStandardPaths::findExecutable("exiftool");
    #endif
}

/* METADATA NOTES

Endian:

    Big endian = 4D4D and reads bytes from left to right
                 ie 3F2A = 16170
                 ie 00000001 = 1

    Litte endian = 4949 and reads bytes from right to left
                 ie 3f2A gets read as 2A3F = 10815
                 ie 00000001 gets read as 01000000 = 16777216

TIF data types:
    Value	Type
    1       unsigned byte
    2       ascii strings
    3       unsigned short
    4       unsigned quint32
    5       unsigned rational
    6       signed byte
    7       undefined
    8       signed short
    9       signed quint32
    10      signed rational
    11      single float
    12      double float
    13      quint32 (used for tiff IFD offsets)


*/

void Metadata::initSupportedLabelsRatings()
{
    if (G::isLogger) G::log("Metadata::initSupportedLabelsRatings");
    ratings << "" << "1" << "2" << "3" << "4" << "5";
    labels << "Red" << "Yellow" << "Green" << "Blue" << "Purple";
}

void Metadata::initSupportedFiles()
{
    if (G::isLogger) G::log("Metadata::initSupportedFiles");
    // add raw file types here as they are supported
    hasJpg              << "arw"
                        << "cr2"
                        << "cr3"
                        << "dng"
                        << "nef"
                        << "orf"
                        << "raf"
                        << "sr2"
                        << "rw2"
                           ;

    hasHeic
                        // << "cr3"
                        << "heic"
                        << "hif"
                           ;

    hasMetadataFormats  << "arw"
                        << "cr2"
                        << "cr3"
                        << "dng"
                        << "heic"
                        << "hif"
                        << "nef"
                        << "orf"
                        << "png"
                        << "raf"
                        << "sr2"
                        << "rw2"
                        << "jpg"
                        << "jpeg"
                        << "tif"
                           ;

    canEmbedThumb       << "jpg"
                        << "jpeg"
                        << "tif"
                           ;

    // rotate based on metadata for orientation (heif/hif rotated by library)
    rotateFormats       << "arw"
                        << "cr2"
                        << "cr3"
                        << "dng"
                        << "heic"
                        << "nef"
                        << "orf"
                        << "raf"
                        << "sr2"
                        << "rw2"
                        << "jpg"
                        << "jpeg"
                        << "tif"
                           ;

    embeddedICCFormats  << "jpg"
                        << "jpeg"
                        << "png"
                           ;

    sidecarFormats      << "arw"
                        << "cr2"
                        << "cr3"
                        << "nef"
                        << "orf"
                        << "raf"
                        << "rw2"
                        << "sr2"
                        << "jpg"
                        << "jpeg"
                        << "png"
                        << "xmp"
                        << "tif"
                           ;

    internalXmpFormats  << "notyetjpg";

    iccFormats          << "jpg"
                        << "jpeg"
                        << "arw"
                        << "cr2"
                        << "cr3"
                        << "nef"
                        << "orf"
                        << "png"
                        << "raf"
                        << "rw2"
                        << "sr2"
                        << "tif"
                        /* HEIC was missing: iPhone files are Display P3 and were being
                           rendered as sRGB (visibly undersaturated) because nothing here
                           opted them into color management. Heic::colrBox now captures
                           the profile -- see the note there. */
                        << "heic"
                        << "hif"
                           ;

    noMetadataFormats   << "bmp"
                        << "cur"
                        << "dds"
                        << "gif"
                        << "hif"
                        << "icns"
                        << "ico"
                        << "jp2"
                        << "jpe"
                        << "mng"
                        << "pbm"
                        << "pgm"
                        << "ppm"
                        << "svg"
                        << "svgz"
                        << "tga"
                        << "wbmp"
                        << "webp"
                        << "xbm"
                        << "xpm"
                        // video formats
                        << "asf"
                        << "amv"
                        << "avi"
                        << "flv"
                        << "gifv"
                        << "mng"
                        << "mts"
                        << "m2ts"
                        << "ogg"
                        << "ogv"
                        << "m2v"
                        << "m4v"
                        << "mkv"
                        << "mov"    // createDate
                        << "mp2"
                        << "mp4"
                        << "mpg"
                        << "m4p"
                        << "mpe"
                        << "mpeg"
                        << "mpv"
                        << "qt"
                        << "svi"
                        << "vob"
                        << "webm"
                        << "wmv"
                        << "yuv"
                           ;

    supportedFormats    << "arw"
                        << "bmp"
                        << "cr2"
                        << "cr3"
                        << "cur"
                        << "dds"
                        << "dng"
                        << "gif"
                        << "hif"
                        << "heic"
                        << "icns"
                        << "ico"
                        << "jpeg"
                        << "jpg"
                        << "jp2"
                        << "jpe"
                        << "mng"
                        << "nef"
                        << "orf"
                        << "pbm"
                        << "pgm"
                        << "png"
                        << "ppm"
                        << "raf"
                        << "rw2"
                        << "sr2"
                        << "svg"
                        << "svgz"
                        << "tga"
                        << "tif"
                        << "wbmp"
                        << "webp"
                        << "xbm"
                        << "xpm"
                        // video formats (just show thumbnail "Video")
                        << "asf"
                        << "amv"
                        << "avi"
                        << "flv"
                        << "gifv"
                        << "mng"
                        << "mts"
                        << "m2ts"
                        << "ogg"
                        << "ogv"
                        << "m2v"
                        << "m4v"
                        << "mkv"
                        << "mov"
                        << "mp2"
                        << "mp4"
                        << "mpg"
                        << "m4p"
                        << "mpe"
                        << "mpeg"
                        << "mpv"
                        << "qt"
                        << "svi"
                        << "vob"
                        << "webm"
                        << "wmv"
                        << "yuv"
                           ;

        videoFormats    << "asf"
                        << "amv"
                        << "avi"
                        << "flv"
                        << "gifv"
                        << "mng"
                        << "mts"
                        << "m2ts"
                        << "ogg"
                        << "ogv"
                        << "m2v"
                        << "m4v"
                        << "mkv"
                        << "mp2"
                        << "mp4"
                        << "mpg"
                        << "mov"
                        << "m4p"
                        << "mpe"
                        << "mpeg"
                        << "mpv"
                        << "qt"
                        << "svi"
                        << "vob"
                        << "webm"
                        << "wmv"
                        << "yuv"
                           ;

    /*  STANDALONE JPEG XL, only when this build has libjxl (ImageFormats/Jxl/jxl.h):
        nothing else in Qt reads it on Mac or Windows, and a build that lists files it
        cannot show fills the grid with error icons. The codestream carries its own
        orientation and color profile; ratings, labels and keywords go to the XMP
        sidecar (writing XMP into the .jxl is not supported). */
    if (Jxl::Available()) {
        supportedFormats   << "jxl";
        hasMetadataFormats << "jxl";
        rotateFormats      << "jxl";
        iccFormats         << "jxl";
        sidecarFormats     << "jxl";
    }

        /* The early nikons used a different raw file format, where the metadata is arranged
           differently.  NOT BEING USED */
        earlyNikons     << "NIKON D2H"
                        << "NIKON D100 "    // space in quotes is necessary
                        << "NIKON D1H"
                        << "NIKON D1"
                           ;
}

void Metadata::initOrientationHash()
{
    if (G::isLogger) G::log("Metadata::initOrientationHash");
    orientationDescription[1] = "Horizontal";
    orientationDescription[2] = "Mirrow horizontal";
    orientationDescription[3] = "Rotate 180";
    orientationDescription[4] = "Mirror vertical";
    orientationDescription[5] = "Mirror horizontal and rotate 270";
    orientationDescription[6] = "Rotate 90";
    orientationDescription[7] = "Mirror horizontal and rotate 90";
    orientationDescription[8] = "Rotate 270";

    orientationToDegrees[1] = 0;
    orientationToDegrees[3] = 180;
    orientationToDegrees[6] = 90;
    orientationToDegrees[8] = 270;

    orientationFromDegrees[0] = 1;
    orientationFromDegrees[90] = 6;
    orientationFromDegrees[180] = 3;
    orientationFromDegrees[270] = 8;
}

void Metadata::reportMetadata()
{

    if (G::isLogger) G::log("Metadata::reportMetadata");
    QString createdExif = m.createdDate.toString("yyyy-MM-dd hh:mm:ss");
    MetaReport::header("Winnow datamodel", p.rpt);
//    p.rpt << "\nDATAMODEL:\n\n";
    p.rpt.reset();
    p.rpt.setFieldAlignment(QTextStream::AlignLeft);
    int n = 25;

    p.rpt << G::sj("fPath", n) << G::s(m.fPath) << "\n";
    p.rpt << G::sj("fName", n) << G::s(m.fName) << "\n";
    p.rpt << G::sj("type", n) << G::s(m.type) << "\n";
    p.rpt << G::sj("video", n) << G::s(m.video) << "\n";
    p.rpt << G::sj("sidecar", n) << G::s(m.sidecar) << "\n";
    p.rpt << G::sj("size", n) << G::s(m.size) << "\n";
    p.rpt << G::sj("createdDate", n) << G::s(m.createdDate) << "\n";
    p.rpt << G::sj("modifiedDate", n) << G::s(m.modifiedDate) << "\n";
    p.rpt << G::sj("year", n) << G::s(m.year) << "\n";
    p.rpt << G::sj("day", n) << G::s(m.day) << "\n";
    p.rpt << "\n";
    p.rpt << G::sj("pick", n) << G::s(m.pick) << "\n";
    p.rpt << G::sj("ingested", n) << G::s(m.ingested) << "\n";
    p.rpt << G::sj("metaStatus", n) << G::s(m.metaStatus) << "\n";
    // p.rpt << G::sj("missingEmbeddedThumb", n) << G::s(m.isEmbeddedThumbMissing) << "\n";
    p.rpt << G::sj("isSearch", n) << G::s(m.isSearch) << "\n";
    p.rpt << "\n";
    p.rpt << G::sj("width", n) << G::s(m.width) << "\n";
    p.rpt << G::sj("height", n) << G::s(m.height) << "\n";
    p.rpt << G::sj("widthOrigPreview", n) << G::s(m.widthOrigPreview) << "\n";
    p.rpt << G::sj("heightOrigPreview", n) << G::s(m.heightOrigPreview) << "\n";
    p.rpt << G::sj("dimensions", n) << G::s(m.dimensions) << "\n";
    p.rpt << G::sj("megapixels", n) << G::s(m.megapixels) << "\n";
    p.rpt << G::sj("loadMsecPerMp", n) << G::s(m.loadMsecPerMp) << "\n";
    p.rpt << G::sj("aspectRatio", n) << G::s(m.aspectRatio) << "\n";
    p.rpt << G::sj("orientation", n) << G::s(m.orientation) << "\n";
    p.rpt << G::sj("orientationOffset", n) << G::s(m.orientationOffset) << "\n";
    p.rpt << G::sj("rotationDegrees", n) << G::s(m.rotationDegrees) << "\n";
    p.rpt << G::sj("previewTurn", n) << G::s(m.previewTurn) << "\n";
    p.rpt << G::sj("focusX", n) << G::s(m.focusX) << "\n";
    p.rpt << G::sj("focusY", n) << G::s(m.focusY) << "\n";
    p.rpt << "\n";
    p.rpt << G::sj("make", n) << G::s(m.make) << "\n";
    p.rpt << G::sj("model", n) << G::s(m.model) << "\n";
    p.rpt << G::sj("exposureTime", n) << G::s(m.exposureTime) << "\n";
    p.rpt << G::sj("aperture", n) << G::s(m.aperture) << "\n";
    p.rpt << G::sj("ISO", n) << G::s(m.ISO) << "\n";
    p.rpt << G::sj("exposureCompensation", n) << G::s(m.exposureCompensation) << "\n";
    p.rpt << G::sj("focalLength", n) << G::s(m.focalLength) << "\n";
    p.rpt << G::sj("lens", n) << G::s(m.lens) << "\n";
    p.rpt << G::sj("shootingInfo", n) << G::s(m.shootingInfo) << "\n";
    p.rpt << G::sj("gpsCoord", n) << G::s(m.gpsCoord) << "\n";
    p.rpt << G::sj("keywords", n) << G::s(Utilities::stringListToString(m.keywords)) << "\n";
    p.rpt << G::sj("duration", n) << G::s(m.duration) << "\n";
    p.rpt << G::sj("cameraSN", n) << G::s(m.cameraSN) << "\n";
    p.rpt << G::sj("lensSN", n) << G::s(m.lensSN) << "\n";
    p.rpt << G::sj("shutterCount", n) << G::s(m.shutterCount) << "\n";
    p.rpt << G::sj("nikonLensCode", n) << G::s(m.nikonLensCode) << "\n";
    p.rpt << "\n";
    p.rpt << G::sj("title", n) << G::s(m.title) << "\n";
    p.rpt << G::sj("_title", n) << G::s(m._title) << "\n";
    p.rpt << G::sj("creator", n) << G::s(m.creator) << "\n";
    p.rpt << G::sj("_creator", n) << G::s(m._creator) << "\n";
    p.rpt << G::sj("copyright", n) << G::s(m.copyright) << "\n";
    p.rpt << G::sj("_copyright", n) << G::s(m._copyright) << "\n";
    p.rpt << G::sj("email", n) << G::s(m.email) << "\n";
    p.rpt << G::sj("_email", n) << G::s(m._email) << "\n";
    p.rpt << G::sj("url", n) << G::s(m.url) << "\n";
    p.rpt << G::sj("_url", n) << G::s(m._url) << "\n";
    p.rpt << G::sj("label", n) << G::s(m.label) << "\n";
    p.rpt << G::sj("_label", n) << G::s(m._label) << "\n";
    p.rpt << G::sj("rating", n) << G::s(m.rating) << "\n";
    p.rpt << G::sj("_rating", n) << G::s(m._rating) << "\n";
    p.rpt << "\n";
    p.rpt << G::sj("offsetFull", n) << G::s(m.offsetFull) << "\n";
    p.rpt << G::sj("lengthFull", n) << G::s(m.lengthFull) << "\n";
    p.rpt << G::sj("offsetThumb", n) << G::s(m.offsetThumb) << "\n";
    p.rpt << G::sj("lengthThumb", n) << G::s(m.lengthThumb) << "\n";
    p.rpt << G::sj("samplesPerPixel", n) << G::s(m.samplesPerPixel) << "\n";
    p.rpt << G::sj("isBigEndian", n) << G::s(m.isBigEnd) << "\n";
    p.rpt << G::sj("ifd0Offset", n) << G::s(m.ifd0Offset) << "\n";
    p.rpt << G::sj("isXmp", n) << G::s(m.isXmp) << "\n";
    p.rpt << G::sj("xmpSegmentOffset", n) << G::s(m.xmpSegmentOffset) << "\n";
    p.rpt << G::sj("xmpSegmentLength", n) << G::s(m.xmpSegmentLength) << "\n";
    p.rpt << G::sj("iccSegmentOffset", n) << G::s(m.iccSegmentOffset) << "\n";
    p.rpt << G::sj("iccSegmentLength", n) << G::s(m.iccSegmentLength) << "\n";
    p.rpt << G::sj("colorSpace", n) << G::s(m.colorSpace) << " "
          << ColorSpaces::name(m.colorSpace) << "\n";
    p.rpt << "\n";
    p.rpt << G::sj("searchStr", n) << G::s(m.searchStr) << "\n";

    if (m.isXmp) {
        // embedded sidecar xmp
        MetaReport::header("Embedded XMP Extract", p.rpt);
        Xmp xmp(p.file, m.xmpSegmentOffset, m.xmpSegmentLength, p.instance);
        if (xmp.isValid) p.rpt << xmp.docToQString();
        else {
            p.rpt << "ERROR: " << xmp.errMsg[xmp.err] << "\n";
            p.rpt << xmp.docToQString();
        }
    }

    if (m.sidecar) {
        // separate sidecar xmp file
        QString sidecarPath = FileOps::existingSidecar(m.fPath);
        QString sidecarName = QFileInfo(sidecarPath).fileName();
        qDebug() << "    m.fPath =" << m.fPath;
        qDebug() << "sidecarPath =" << sidecarPath;
        QFile sidecarFile(sidecarPath);
        if (sidecarFile.open(QIODevice::ReadOnly)) {
            QString hdr = "Sidecar: " + sidecarName;
            MetaReport::header(hdr, p.rpt);
            Xmp xmp(sidecarFile, 0, sidecarFile.size(), p.instance);
            if (xmp.isValid) p.rpt << xmp.docToQString();
            else {
                p.rpt << "ERROR: " << xmp.errMsg[xmp.err] << "\n";
                p.rpt << xmp.docToQString();
            }
        }
    }
}

QString Metadata::diagnostics(QString fPath)
{
    readMetadata(true, fPath, "Metadata::diagnostics");
    return reportString;
}

QString Metadata::fileCategory(QString &fPath, QStringList &paths)
{
    if (G::isLogger) G::log("Metadata::fileCategory");

    QString ext = Utilities::getSuffix(fPath);

    // image file
    if (supportedFormats.contains(ext)) return "image";

    // sidecar (shares same file base name as an image in list)
    QString fBase = Utilities::getFileBase(fPath);
    QString aPath;
    foreach (aPath, paths) {
        if (aPath == fPath) continue;
        QString aExt = Utilities::getSuffix(aPath);
        QString aBase = Utilities::getFileBase(aPath);
        if (supportedFormats.contains(aExt) && aBase == fBase) return "sidecar";
    }

    // non image file
    return "other";
}

void Metadata::missingThumbnailWarning()
{
    return;
    QString msg =
            "JPG and/or TIFF files were found without embedded thumbnails.<p>"
            "Add missing thumbnails is turned off in preferences.<p>"
            "Turning on add missing thumbnails will dramatically improve<br>"
            "folder loading performance.<p>"
            "WARNING: this will change your TIFF/JPG file.  Please make<br>"
            "sure you have backups until you are sure this does not corrupt<br>"
            "your images.<p>"
            "Press ESC to continue.";
    G::popup->showPopup(msg, 0, true, 0.75, Qt::AlignLeft);
}

static void applySidecarOrientation(ImageMetadata &m, int sidecarOrientation)
{
/*
    A sidecar's tiff:Orientation replaces the file's. Except, for a NEF whose previews
    Nikon Capture already turned (m.previewTurn, Metadata/previewturn.h), a sidecar that
    only REPEATS the file's own EXIF value: Lightroom writes the EXIF value into every
    sidecar it makes, so honoring that "1" would undo the Nikon Capture turn the user
    chose to keep. A different value is a real rotation and wins as it always has.
    (Rotating such an image back to the file's EXIF value in Winnow writes that same
    value, so the Nikon Capture turn comes back on the next read.)
*/
    if (m.previewTurn
        && (sidecarOrientation == 0 ? 1 : sidecarOrientation)
               == PreviewTurn::fileOrientation(m.orientation, m.previewTurn))
        return;
    m.orientation = sidecarOrientation;
    m._orientation = sidecarOrientation;
}

int Metadata::getNewOrientation(int orientation, int rotation)
{
    if (G::isLogger) G::log("Metadata::getNewOrientation");
    int degrees = orientationToDegrees[orientation];
    degrees += rotation;
    if (degrees > 270) degrees -= 360;
    return orientationFromDegrees[degrees];
}

/*
    The develop preview cache folder holds renders, not photographs, and the cache deletes
    any file its index does not name -- so a sidecar written beside a cached preview is
    both meaningless and gone at the next launch. Every sidecar writer refuses there.
    See DevPreviewCache::isCachePath.
*/
static bool isPreviewCachePath(const QString &fPath, const QString &src)
{
    if (!DevPreviewCache::instance().isCachePath(fPath)) return false;
    G::issue("Warning", "Refusing to write sidecar: "
             + DevPreviewCache::readOnlyReason() + ".", src, -1, fPath);
    return true;
}

void Metadata::writeOrientation(QString fPath, QString orientationNumber)
{
/*
    Persist the new orientation.

    INTO THE FILE only for JPEG, TIFF and DNG, and only with "Permit image file
    modification": XmpEmbed::writeOrientation patches the 2-byte value of the EXIF
    Orientation entry in place (native; this used to run ExifTool). Raw and HEIC always
    use the sidecar, as Lightroom does -- the ExifTool path used to write into raw files
    too. A file with no Orientation entry to patch (every PNG, some JPEGs) falls back to
    the sidecar as well.

    After a successful patch any tiff:Orientation in the sidecar is REMOVED: parseSidecar
    applies it over the file's own value, so a stale one would undo this rotation on the
    next read.

    Runs on a pool thread (QtConcurrent from MW::setRotation).
*/
    if (G::isLogger) G::log("Metadata::writeOrientation");
    if (FileOps::refuseVersionKey(fPath, "Metadata::writeOrientation")) return;
    if (isPreviewCachePath(fPath, "Metadata::writeOrientation")) return;
    QMutexLocker sidecarLocker(&FileOps::sidecarLock(fPath));
    const QString src = "Metadata::writeOrientation";
    const QString ext = QFileInfo(fPath).suffix().toLower();
    const bool patchable = ext == "jpg" || ext == "jpeg" || ext == "tif" || ext == "tiff"
                           || ext == "dng";
    if (G::modifySourceFiles && patchable && !QFileInfo(fPath).isSymLink()) {
        XmpEmbed::Result r = XmpEmbed::Result::IoError;
        if (G::backupBeforeModifying && !Utilities::backup(fPath, "backup")) {
            G::issue("Warning", "Backup failed; orientation saved to the sidecar instead.",
                     src, -1, fPath);
        }
        else {
            r = XmpEmbed::writeOrientation(fPath, orientationNumber.toInt());
        }
        if (r == XmpEmbed::Result::Ok) {
            const QString sc = FileOps::existingSidecar(fPath);
            if (sc.isEmpty() || QFileInfo(sc).isSymLink()) return;
            QFile f(sc);
            /* A sidecar that cannot be opened or parsed keeps its tiff:Orientation, which
               parseSidecar applies over the file's: the rotation is undone on the next
               read. */
            if (!f.open(QIODevice::ReadWrite)) {
                G::issue("Warning", "Rotation will be undone on the next read: could not "
                         "open the sidecar to clear its orientation: " + f.errorString(),
                         src, -1, sc);
                return;
            }
            Xmp xmp(f, G::dmInstance);
            if (!xmp.isValid)
                G::issue("Warning", "Rotation may be undone on the next read: the sidecar "
                         "could not be parsed to clear its orientation", src, -1, sc);
            if (xmp.isValid && !xmp.getItem("orientation").isEmpty()) {
                xmp.setItem("orientation", "");
                if (!xmp.writeSidecar(f))
                    G::issue("Warning", "Failed to clear the sidecar's orientation: " + xmp.writeError,
                             src, -1, sc);
            }
            f.close();
            return;
        }
        if (r != XmpEmbed::Result::Unsupported) {
            G::issue("Warning", "Could not write orientation into the file ("
                     + XmpEmbed::describe(r) + "). It was saved to the sidecar instead.",
                     src, -1, fPath);
        }
    }

    QString sidecarPath = FileOps::prepareSidecarForWrite(fPath);
    // Refuse to write through a symlink so a planted sidecar can't redirect to a sensitive target.
    if (QFileInfo(sidecarPath).isSymLink()) {
        QString msg = "Refusing to write sidecar: path is a symlink.";
        G::issue("Warning", msg, "Metadata::writeOrientation", -1, sidecarPath);
        return;
    }
    QFile sidecarFile(sidecarPath);
    if (!sidecarFile.open(QIODevice::ReadWrite)) {
        QString msg = "Failed to open sidecar to write orientation.";
        G::issue("Warning", msg, "Metadata::writeOrientation", -1, sidecarPath);
        return;
    }
    Xmp xmp(sidecarFile, G::dmInstance);
    if (!xmp.isValid && !xmp.fix()) return;
    xmp.setItem("orientation", orientationNumber.toLatin1());
    QString modifyDate = QDateTime::currentDateTime().toOffsetFromUtc
        (QDateTime::currentDateTime().offsetFromUtc()).toString(Qt::ISODate);
    xmp.setItem("modifydate", modifyDate.toLatin1());
    if (!xmp.writeSidecar(sidecarFile)) {
        QString msg = "Failed to write orientation to sidecar: " + xmp.writeError;
        G::issue("Warning", msg, "Metadata::writeOrientation", -1, sidecarPath);
    }
    sidecarFile.close();
}

void Metadata::developCropFactors(const QString &blob, int width, int height,
                                  int orientation, float &fx, float &fy)
{
/*
    The geometry stage runs on the ORIENTED frame (EXIF rotation is applied before it),
    so a 6/8 orientation swaps the axes first; CropTransform::geometryTransform then gives
    the output size for that frame -- the same straighten -> warp -> crop sizing the
    render uses. Only the frame's aspect matters to it, so factors computed here scale
    to whatever size the row later reports.
*/
    fx = fy = 1.0f;
    if (blob.isEmpty() || width <= 0 || height <= 0) return;
    const EditStack stack = EditStack::fromBase64(blob);
    const Geometry &g = stack.geometry;
    if (!g.show || g.isIdentity()) return;
    const bool swap = orientation == 5 || orientation == 6
                      || orientation == 7 || orientation == 8;
    const double w = swap ? height : width;
    const double h = swap ? width : height;
    QSizeF out;
    CropTransform::geometryTransform(w, h, g, &out);
    if (out.width() <= 0 || out.height() <= 0) return;
    fx = float(out.width() / w);
    fy = float(out.height() / h);
}

/*
    THE APPLE DECODER VERSION, for the render keys below: versions 8 and 9 decode the same
    file to visibly different pixels, so a preview made under one must miss under the
    other. Folded in only for the Apple engine, so Winnow keys are unchanged; Apple keys
    all changed once, when the version first became part of them (2026-10-13), which is
    right -- those previews were Core Image's default, version 8, and the decode now uses
    the newest. The "c2" changed them once more: the Apple decode had been rendering
    linear sRGB into the Rec.2020 working space (oversaturated, greens cyan), and every
    preview built that way must miss. "c3": the boost (Apple's tone curve) and its
    sharpening were turned off, so the output is scene-linear like Winnow's. "c4": the
    local tone map returned to Apple's per-image default (ProRAW's gain table map) and
    extended dynamic range was turned on (decodes had clipped at 1.0). "c5": iPhone
    ProRAW keeps Apple's own rendering (tone boost on, no Winnow tone mapping).

    THE PIN IS NOT THE VERSION A FILE DECODES WITH: under "newest" a camera Apple adds
    to decoder 9 moves from 8 to 9 with the key unchanged, and its version-8 previews
    went on being served beside a version-9 loupe. SupportFingerprint folds in what can
    make that move -- the OS build, RawCamera.bundle, the downloaded camera assets -- so
    any change to Apple's support misses the Apple previews once.
*/
/*
    The remembered "Denoise raw" amounts (G::denoiseLumaDefault / denoiseChromaDefault)
    as a key part. An image with UNSET amounts renders with them, so a change must miss the
    previews built under the old values. Empty while they are the factory values, so every
    key that existed before the amounts were remembered is unchanged -- no mass rebuild
    until the user actually moves a slider. Hashed for every recipe (not only unset ones):
    an explicit recipe then rebuilds once needlessly, but never shows the wrong picture.
*/
static QString denoiseAmountsKeyPart()
{
    if (G::denoiseLumaDefault == EditParams::kDefaultDenoiseLuma &&
        G::denoiseChromaDefault == EditParams::kDefaultDenoiseChroma)
        return QString();
    return QString("|dnL=%1|dnC=%2").arg(qRound(G::denoiseLumaDefault * 100.0f))
                                    .arg(qRound(G::denoiseChromaDefault * 100.0f));
}

/*
    The raw denoiser's revision (RawDecoder::kDenoiserRevision) as a key part, present
    only when the render actually runs PMRID: the Winnow engine (the Apple engine has no
    CFA) with the denoise wanted (EditParams::wantsDenoiseRaw -- Auto run, or the recipe
    opted in). So a denoiser fix misses exactly the previews it changed. A recipe's
    denoiseRaw is probed by substring first, as RawRender::fromBlob does, so most
    recipes are not parsed.
*/
static QString denoiserKeyPart(const RawRender::Choice &render, const QString &blob)
{
    if (RawDecoder::kDenoiserRevision == 0 || render.apple) return QString();
    bool wants = G::autoRunDenoise;
    if (!wants && !blob.isEmpty() &&
        QByteArray::fromBase64(blob.toLatin1()).contains("\"denoiseRaw\"")) {
        const EditStack s = EditStack::fromBase64(blob);
        wants = !s.scopes.isEmpty() && s.scopes.first().params.wantsDenoiseRaw(false);
    }
    return wants ? QString("|denoiser=%1").arg(RawDecoder::kDenoiserRevision) : QString();
}

/*
    The revision of the shared mosaic stages (RawDecoder::kDemosaicRevision: hot pixels,
    the highlight rebuild and the demosaic) as a key part, present only for Winnow-engine
    renders (the Apple engine runs neither), so a change there misses exactly the
    previews it changed. Then the decode quality (RawRender::qualityKey: "" for Faster,
    so a Faster key is what it was before Better existed): Better's demosaic and its
    denoiser make different pixels, so a flip misses the other quality's previews.
*/
static QString demosaicKeyPart(const RawRender::Choice &render)
{
    if (render.apple) return QString();
    const QString q = RawRender::qualityKey(RawRender::quality());
    if (RawDecoder::kDemosaicRevision == 0) return q;
    return QString("|demosaic=%1").arg(RawDecoder::kDemosaicRevision) + q;
}

/*  The engine and Apple parts come from the RENDERER, per image since 2026-10-14
    (Develop/rawrender.h): the recipe's own choice, else the default. For a recipe that
    never chose, RawRender::engineKey / appleKeyPart produce exactly what the global
    setting did, so no existing key moved. */

QString Metadata::devPreviewKey(const QString &blob)
{
/*
    The devPreview key for an EDITED image: the recipe, plus the same two renderer facts
    defaultRenderKey hashes for an unedited one.

    THE RECIPE IS NOT THE WHOLE STORY. Raw engine (Winnow demosaic vs Apple Core Image)
    and Auto-run denoise change the pixels while leaving the recipe untouched, so on the
    recipe alone a preference toggle left every edited image serving pixels built under the
    old setting -- the unedited half of the folder re-rendered and the edited half did not.
    Auto run matters even to a recipe that DOES carry EditParams::denoiseRaw, because the
    unset state means "follow the preference"; hashing it unconditionally costs one extra
    rebuild for images that pinned it, and never shows the wrong picture.
*/
    if (blob.isEmpty()) return QString();
    const RawRender::Choice render = RawRender::fromBlob(blob);
    /* autoCA is appended only when ON, so the default (off) leaves every key that
       existed before the preference did unchanged -- no mass rebuild. */
    const QString d = blob + QString("|engine=%1|autoDenoise=%2")
                                 .arg(RawRender::engineKey(render))
                                 .arg(G::autoRunDenoise ? 1 : 0)
                    + (G::autoRemoveCA ? QString("|autoCA=1") : QString())
                    + (G::autoLensProfile ? QString("|autoLens=1") : QString())
                    + denoiseAmountsKeyPart()
                    + denoiserKeyPart(render, blob)
                    + demosaicKeyPart(render)
                    + RawRender::appleKeyPart(render)
                    + DevelopRevision::skyMaskKeyPart(blob);
    const QByteArray h = QCryptographicHash::hash(d.toLatin1(),
                                                  QCryptographicHash::Sha1);
    return QString::fromLatin1(h.toHex().left(12));
}

QString Metadata::devPreviewKey(const QString &blob, const QString &fPath)
{
    return renderKey(devPreviewKey(blob), fPath);
}

QString Metadata::renderKey(const QString &baseKey, const QString &fPath)
{
/*
    Folds the sensor decoder's revision for fPath's format into a base key, so a decoder
    fix (RawDecoder::revision bumped for that format) misses every devPreview and sidecar
    thumbnail it rendered, and nothing else.

    Applied at the point of USE, not stored: the base key lives in G::DevPreviewKeyColumn
    and in the catalog, which outlive a build, so a revision baked in there would keep
    serving the old pixels from rows restored without a sidecar re-read. Revision 0 is
    the identity, so formats never bumped keep their existing keys and caches.
*/
    if (baseKey.isEmpty()) return baseKey;
    const QString src = VersionKey::isVersion(fPath) ? VersionKey::sourceOf(fPath) : fPath;
    const int rev = RawDecoder::revision(QFileInfo(src).suffix());
    /* The develop maths revision (Develop/developrevision.h) folds in the same way: a
       retuned op misses the previews it rendered. Empty while never bumped. */
    const QString dev = DevelopRevision::keyPart(baseKey);
    if (rev == 0 && dev.isEmpty()) return baseKey;
    const QString d = baseKey + (rev ? QString("|decoder=%1").arg(rev) : QString()) + dev;
    const QByteArray h = QCryptographicHash::hash(d.toLatin1(), QCryptographicHash::Sha1);
    return baseKey.startsWith('R') ? "R" + QString::fromLatin1(h.toHex().left(11))
                                   : QString::fromLatin1(h.toHex().left(12));
}

QString Metadata::defaultRenderKey(const QString &fPath)
{
/*
    The devPreview key for a raw with NO develop recipe -- the "default render": the image
    put through the normal develop pipeline with identity adjustments, which is what the
    user would see on entering Develop without touching a slider. Cheap enough to call per
    image (one SHA-1 over a short string).

    devPreviewKey cannot serve here: it hashes the recipe, and an unedited image has none
    (it returns empty, and an empty key is what ImageDecoder::loadDevPreview treats as "no
    preview"). So the key hashes the RENDERER instead -- everything outside the recipe that
    changes the pixels:

      engine   Winnow demosaic vs Apple Core Image produce visibly different images.
      denoise  With G::autoRunDenoise on, PMRID is baked into the render; toggling it must
               therefore MISS every preview built under the other setting rather than serve
               it. This is why autoRunDenoise is a global (see Main/global.h).
      v        Bump when a pipeline change makes existing default renders wrong. Previews
               under the old key are simply never asked for again and age out via the LRU;
               nothing has to find and delete them. A fix confined to ONE format's
               decoder bumps RawDecoder::revision instead (renderKey), sparing the rest.

    Prefixed 'R' -- not a hex digit -- so the default-render and recipe key spaces are
    provably disjoint and a recipe hash can never be mistaken for a render hash.
*/
    const RawRender::Choice render = RawRender::defaultChoice();   // no recipe: the default
    const QString d = QString("defaultRender|v1|engine=%1|autoDenoise=%2")
                          .arg(RawRender::engineKey(render))
                          .arg(G::autoRunDenoise ? 1 : 0)
                    + (G::autoRemoveCA ? QString("|autoCA=1") : QString())    // see devPreviewKey
                    + (G::autoLensProfile ? QString("|autoLens=1") : QString())
                    + (G::autoRunDenoise ? denoiseAmountsKeyPart() : QString())
                    + denoiserKeyPart(render, QString())
                    + demosaicKeyPart(render)
                    + RawRender::appleKeyPart(render)
                    /* A body Adobe's table does not list renders at its LEARNED baseline
                       once there is one (Develop/bodybaseline.h): its unedited previews
                       must miss then. Empty for every other file, so no key moves. An
                       edited image carries its own pin in the recipe instead. */
                    + BodyBaseline::KeyPart(fPath);
    const QByteArray h = QCryptographicHash::hash(d.toLatin1(), QCryptographicHash::Sha1);
    return renderKey("R" + QString::fromLatin1(h.toHex().left(11)), fPath);
}

QString Metadata::sourceRenderKey(const QString &fPath)
{
/*
    The devPreview key for an unedited non-raw file (a 16-bit TIFF, a large PNG) whose
    preview was HARVESTED from the loupe's own decode (MW::harvestDevPreview). There is
    no recipe and no renderer to hash: the pixels are the file's, converted from its
    embedded profile to Display P3. So the key names only what could make an existing
    harvest wrong -- the conversion's target and a version to bump when the harvest
    changes. Which FILE it depicts is the source stamp's job (DevPreviewCache records the
    file's size and mtime), exactly as for every other entry.

    Prefixed 'S' -- not a hex digit, not 'R' -- so the three key spaces are disjoint, and
    ImageDecoder::loadDevPreview can tell a harvested preview (same picture as the file,
    served whatever Show Edits says) from a developed one.

    fPath is unused today; it is taken so the signature matches defaultRenderKey and a
    per-format revision can be folded in later without touching the callers.
*/
    Q_UNUSED(fPath)
    const QByteArray h = QCryptographicHash::hash("sourceRender|v1|space=DisplayP3",
                                                  QCryptographicHash::Sha1);
    return "S" + QString::fromLatin1(h.toHex().left(11));
}

void Metadata::writeDevelopSidecar(QString fPath, QString blob, QString previewB64)
{
/*
    Persist the per-image Develop edit state (base64 of the EditStack JSON) to the
    image's XMP sidecar winnow:Develop attribute. Develop edits are Winnow-private and
    always live in the sidecar (never written into the source file), so there is no
    ExifTool branch. An empty blob clears the attribute (image reset to identity); we
    avoid creating a sidecar just to store nothing. Mirrors writeOrientation and is safe
    to call off the GUI thread via QtConcurrent.

    previewB64 is the cached 256px developed thumbnail (base64 JPEG) that feeds the icon
    grid, written here rather than in a second pass so the recipe, the preview and the
    key that ties them together are always one atomic sidecar write. An empty preview
    CLEARS the pair: a preview that does not match the recipe beside it would show the
    user a stale image, which is worse than showing the camera thumbnail.
*/
    if (G::isLogger) G::log("Metadata::writeDevelopSidecar");
    /*  A VERSION's recipe lives in its record in winnow:Versions, not in winnow:Develop
        (the master's). Same contract: recipe, preview and key in one atomic write, and
        no preview without its recipe. A version deleted meanwhile is NOT recreated. */
    if (VersionKey::isVersion(fPath)) {
        const QString src = VersionKey::sourceOf(fPath);
        const int id = VersionKey::idOf(fPath);
        const QString preview = blob.isEmpty() ? QString() : previewB64;
        const QString key = preview.isEmpty() ? QString() : devPreviewKey(blob, fPath);
        bool found = false;
        Versions::update(src, [&](VersionSet &set) {
            ImageVersion *v = set.find(id);
            if (!v) return;
            found = true;
            v->develop = blob;
            v->preview = preview.toLatin1();
            v->previewKey = key;
        });
        if (!found)
            G::issue("Warning", "Version no longer exists; its edits were not saved.",
                     "Metadata::writeDevelopSidecar", -1, fPath);
        return;
    }
    if (isPreviewCachePath(fPath, "Metadata::writeDevelopSidecar")) return;
    QMutexLocker sidecarLocker(&FileOps::sidecarLock(fPath));

    QFileInfo info(fPath);
    QString sidecarPath = FileOps::sidecarPath(fPath);
    const bool exists = !FileOps::existingSidecar(fPath).isEmpty();
    if (blob.isEmpty() && !exists) return;          // nothing to write or clear

    // Refuse to write through a symlink so a planted sidecar can't redirect to a sensitive target.
    if (QFileInfo(sidecarPath).isSymLink()) {
        QString msg = "Refusing to write sidecar: path is a symlink.";
        G::issue("Warning", msg, "Metadata::writeDevelopSidecar", -1, sidecarPath);
        return;
    }

    /*  A READ-ONLY VOLUME IS DECLINED ONCE, NOT PER IMAGE. Editing a folder on a locked
        SD card or a read-only archive mount used to fall through to the open() below and
        report a failed write for every image touched, which buries the one fact the user
        needs -- nothing here can be saved -- under a warning per file. Tested per path,
        because a recursive load and a catalog result set both span volumes and the
        writable half must still be written.

        Utilities::folderIsWritable, NOT QStorageInfo::isReadOnly: on macOS the latter
        resolves every path under /Users to the sealed system volume and declines the
        whole internal drive.

        This is not data loss deferred. The recipe stays in the live EditStack for the
        session and the Develop panel says the volume is read-only (MW::
        currentImageFolderIsWritable), so the user can copy the images somewhere writable
        and keep their work. */
    if (!Utilities::folderIsWritable(info.absoluteDir().path())) {
        if (G::isLogger)
            G::log("Metadata::writeDevelopSidecar", "read-only volume, declined " + sidecarPath);
        // once per folder: the panel already tells the user, this is for the report
        G::issueDedup("Info", "Develop settings not saved: the folder is read-only",
                      "Metadata::writeDevelopSidecar", -1, info.absoluteDir().path());
        return;
    }

    sidecarPath = FileOps::prepareSidecarForWrite(fPath);
    QFile sidecarFile(sidecarPath);
    if (!sidecarFile.open(QIODevice::ReadWrite)) {
        QString msg = "Failed to open sidecar to write develop settings.";
        G::issue("Warning", msg, "Metadata::writeDevelopSidecar", -1, sidecarPath);
        return;
    }
    Xmp xmp(sidecarFile, G::dmInstance);
    if (!xmp.isValid && !xmp.fix()) return;
    xmp.setItem("develop", blob.toLatin1());        // "" removes the attribute

    /* The preview and its key are written in the same pass as the recipe, so the three
       are never out of step. No recipe means no preview, whatever the caller passed. */
    const QString preview = blob.isEmpty() ? QString() : previewB64;
    xmp.setItem("developpreview", preview.toLatin1());
    xmp.setItem("developpreviewkey",
                preview.isEmpty() ? QByteArray() : devPreviewKey(blob, fPath).toLatin1());

    QString modifyDate = QDateTime::currentDateTime().toOffsetFromUtc
        (QDateTime::currentDateTime().offsetFromUtc()).toString(Qt::ISODate);
    xmp.setItem("modifydate", modifyDate.toLatin1());
    if (!xmp.writeSidecar(sidecarFile)) {
        QString msg = "Failed to write develop settings to sidecar: " + xmp.writeError;
        G::issue("Warning", msg, "Metadata::writeDevelopSidecar", -1, sidecarPath);
    }
    sidecarFile.close();
}

QString Metadata::readDevelopSidecar(QString fPath)
{
/*
    Read the per-image Develop edit state (base64 blob) from the sidecar's winnow:Develop
    attribute, or "" if there is no sidecar / no develop data.
*/
    if (G::isLogger) G::log("Metadata::readDevelopSidecar");
    // a version's recipe is its record in winnow:Versions (Metadata/versions.h)
    if (VersionKey::isVersion(fPath))
        return Versions::readRecipe(VersionKey::sourceOf(fPath), VersionKey::idOf(fPath));

    const QString sidecarPath = FileOps::existingSidecar(fPath);
    if (sidecarPath.isEmpty()) return "";

    QFile sidecarFile(sidecarPath);
    if (!sidecarFile.open(QIODevice::ReadOnly)) return "";
    Xmp xmp(sidecarFile, G::dmInstance);
    QString blob = xmp.getItem("develop");
    sidecarFile.close();
    return blob;
}

QByteArray Metadata::readDevThumb(QString fPath)
{
/*
    Read the cached 256px developed thumbnail (base64 JPEG) from winnow:DevelopPreview.

    Returns "" unless the stored winnow:DevelopPreviewKey matches the recipe currently in
    winnow:Develop. Both are written together by writeDevelopSidecar, so a mismatch means
    another application rewrote the sidecar and the pixels no longer describe the current
    edit -- in which case the caller falls back to the camera's embedded thumbnail. This
    runs on the Reader worker threads during folder load, so callers should first check
    that a sidecar exists at all (G::SidecarColumn) rather than paying an open per image.
*/
    if (G::isLogger) G::log("Metadata::readDevThumb");
    // a version's preview is in its record, checked against its own recipe
    if (VersionKey::isVersion(fPath)) {
        const ImageVersion v = Versions::readVersion(VersionKey::sourceOf(fPath),
                                                     VersionKey::idOf(fPath));
        if (v.develop.isEmpty() || v.preview.isEmpty()) return QByteArray();
        if (v.previewKey != devPreviewKey(v.develop, fPath)) return QByteArray();
        return QByteArray::fromBase64(v.preview);
    }

    const QString sidecarPath = FileOps::existingSidecar(fPath);
    if (sidecarPath.isEmpty()) return QByteArray();

    QFile sidecarFile(sidecarPath);
    // a cloud placeholder: opening it would download it (Utilities/cloudroots.h)
    if (CloudRoots::isDataless(sidecarPath)) return QByteArray();
    if (!sidecarFile.open(QIODevice::ReadOnly)) return QByteArray();
    Xmp xmp(sidecarFile, G::dmInstance);
    const QString blob = xmp.getItem("develop");
    const QString preview = xmp.getItem("developpreview");
    const QString key = xmp.getItem("developpreviewkey");
    sidecarFile.close();

    if (blob.isEmpty() || preview.isEmpty()) return QByteArray();
    if (key != devPreviewKey(blob, fPath)) return QByteArray();
    return QByteArray::fromBase64(preview.toLatin1());
}

void Metadata::setKeywords(const QStringList &subject, const QStringList &hierarchical)
{
/*
    What writeXMP will emit for this image. Call AFTER dm->imMetadata(fPath, true), which
    is what loads m and takes the shadows the change detection compares against.

    dc:subject and lr:hierarchicalSubject are one fact in two properties, so they are set
    together. Writing only one of them would leave a file that contradicts itself, and the
    next read would resolve the contradiction by leaf consumption in whichever direction
    happened to win.
*/
    if (G::isLogger) G::log("Metadata::setKeywords");
    m.keywords = subject;
    m.keywordPaths = hierarchical;
}

bool Metadata::writeKeywordsToSidecar(const QString &fPath, const QStringList &subject,
                                      const QStringList &hierarchical)
{
/*
    The two keyword properties, and nothing else.

    WHY THIS EXISTS BESIDE writeXMP. writeXMP decides what to write by comparing the
    shared ImageMetadata m against its shadows, so it can only be used for an image the
    datamodel has loaded. A retag after a keyword rename reaches every image carrying the
    old path, which spans folders that are not loaded and may never be. Reconstructing a
    whole ImageMetadata for each of them -- to write two properties -- would mean getting
    every OTHER field right as well, and getting one wrong would silently rewrite it.

    So this opens the sidecar and replaces the two properties in place. Every other
    property in the document is left exactly as it was found, because rapidxml is
    re-serialising the document it parsed rather than a document we composed. That is a
    narrower and safer operation than the general writer, not a shortcut around it.

    AN EMPTY PAIR REMOVES BOTH PROPERTIES -- setItemList's contract -- which is how the
    last keyword comes off an image.
*/
    if (G::isLogger) G::log("Metadata::writeKeywordsToSidecar", fPath);
    if (FileOps::refuseVersionKey(fPath, "Metadata::writeKeywordsToSidecar")) return false;
    if (isPreviewCachePath(fPath, "Metadata::writeKeywordsToSidecar")) return false;
    QMutexLocker sidecarLocker(&FileOps::sidecarLock(fPath));

    QString embedError;         // why the file could not take it, for the popup
    // into the file when permitted, never into a cloud placeholder -- see writeXMP
    if (G::modifySourceFiles && XmpEmbed::canEmbed(fPath) && !CloudRoots::isDataless(fPath)) {
        auto edit = [&](Xmp &xmp) {
            xmp.setItemList("subject", subject);
            xmp.setItemList("hierarchicalsubject", hierarchical);
            xmp.setItem("modifydate", xmpNow());
        };
        if (embedXmp(fPath, edit, "Metadata::writeKeywordsToSidecar", &embedError)) {
            markSidecarEmbedded(fPath);
            return true;
        }
    }

    /*  AN EMPTY PAIR IS WRITTEN EVEN WHEN THERE IS NO SIDECAR YET. Callers come here only
        to change an image's keywords, so with no sidecar the keywords being removed are
        inside the image file, which was not written above (not permitted, in the cloud,
        or it failed). A sidecar without dc:subject is what says they are gone
        (parseSidecar); returning here instead reported success and the next read of the
        file brought them back. */
    const QString sPath = FileOps::prepareSidecarForWrite(fPath);

    // Refuse to write through a symlink, as every other sidecar writer here does.
    if (QFileInfo(sPath).isSymLink()) {
        G::issue("Warning", "Refusing to write sidecar: path is a symlink.",
                 "Metadata::writeKeywordsToSidecar", -1, sPath);
        return false;
    }

    QFile sidecarFile(sPath);
    if (!sidecarFile.open(QIODevice::ReadWrite)) {
        G::issue("Warning", "Failed to open sidecar to write keywords.",
                 "Metadata::writeKeywordsToSidecar", -1, sPath);
        return false;
    }

    Xmp xmp(sidecarFile, G::dmInstance);
    if (!xmp.isValid && !xmp.fix()) return false;

    xmp.setItemList("subject", subject);
    xmp.setItemList("hierarchicalsubject", hierarchical);
    /*  A stripped sidecar (the image took its metadata while permitted) that now holds
        keywords again speaks for them; the scalars it lacks are skipped on read by their
        isEmpty guards, so the file's own keep showing. */
    xmp.setItem("metadataembedded", "");
    xmp.setItem("modifydate", xmpNow());

    const bool ok = xmp.writeSidecar(sidecarFile);
    if (!ok) {
        G::issue("Warning", "Failed to write keywords to sidecar: " + xmp.writeError,
                 "Metadata::writeKeywordsToSidecar", -1, sPath);
    }
    sidecarFile.close();
    if (ok && !embedError.isEmpty()) reportSidecarFallback(fPath, embedError);
    return ok;
}

bool Metadata::writeGpsToSidecar(const QString &fPath, double lat, double lon)
{
/*
    The two GPS properties (and exif:GPSVersionID, which Lightroom writes beside them),
    and nothing else -- the same narrow, in-place edit writeKeywordsToSidecar makes,
    for the same reason: every other property is left exactly as the file has it.

    A STRIPPED SIDECAR STAYS STRIPPED. If the image took its metadata while "Permit
    image file modification" was on (metadataembedded = True), the flag is kept: the
    keywords and scalars still live in the file, and parseSidecar reads the location
    before it honours that flag.
*/
    if (G::isLogger) G::log("Metadata::writeGpsToSidecar", fPath);
    const QString srcFun = "Metadata::writeGpsToSidecar";
    if (FileOps::refuseVersionKey(fPath, srcFun)) return false;
    if (isPreviewCachePath(fPath, srcFun)) return false;
    if (!std::isfinite(lat) || !std::isfinite(lon) || std::abs(lat) > 90
        || std::abs(lon) > 180) return false;
    QMutexLocker sidecarLocker(&FileOps::sidecarLock(fPath));

    const QString sPath = FileOps::prepareSidecarForWrite(fPath);
    // Refuse to write through a symlink, as every other sidecar writer here does.
    if (QFileInfo(fPath).isSymLink() || QFileInfo(sPath).isSymLink()) {
        G::issue("Warning", "Refusing to write sidecar: path is a symlink.", srcFun, -1,
                 sPath);
        return false;
    }
    QFile sidecarFile(sPath);
    if (!sidecarFile.open(QIODevice::ReadWrite)) {
        G::issue("Warning", "Failed to open sidecar to write the location.", srcFun, -1,
                 sPath);
        return false;
    }
    Xmp xmp(sidecarFile, G::dmInstance);
    if (!xmp.isValid && !xmp.fix()) return false;
    xmp.setItem("gpsversionid", "2.2.0.0");
    xmp.setItem("gpslatitude", Geo::toXmpCoord(lat, true).toLatin1());
    xmp.setItem("gpslongitude", Geo::toXmpCoord(lon, false).toLatin1());
    xmp.setItem("modifydate", xmpNow());
    const bool ok = xmp.writeSidecar(sidecarFile);
    sidecarFile.close();
    if (!ok) {
        G::issue("Warning", "Failed to write the location to the sidecar: " +
                 xmp.writeError, srcFun, -1,
                 sPath);
        return false;
    }
    emit updateSidecarStatus(fPath);
    return true;
}

bool Metadata::writeItemsToSidecar(const QString &fPath,
                                   const QList<QPair<QByteArray, QByteArray>> &items,
                                   bool allowEmbed, const QString &src)
{
/*
    See metadata.h. The same narrow, in-place edit as writeKeywordsToSidecar and
    writeGpsToSidecar: every property not named is left exactly as the file has it.

    A STRIPPED SIDECAR IS LEFT STRIPPED. When the image took its metadata into the file
    (metadataembedded = True) the sidecar's copy of a scalar is ignored on read; clearing
    the flag here would make the sidecar's ABSENT keywords read as every keyword removed.
    Such an image is written through embedXmp when allowEmbed permits, as writeXMP does.
*/
    if (G::isLogger) G::log("Metadata::writeItemsToSidecar", fPath);
    if (items.isEmpty()) return true;
    if (FileOps::refuseVersionKey(fPath, src)) return false;
    if (isPreviewCachePath(fPath, src)) return false;
    QMutexLocker sidecarLocker(&FileOps::sidecarLock(fPath));

    QString embedError;         // why the file could not take it, for the popup
    if (allowEmbed && G::modifySourceFiles && XmpEmbed::canEmbed(fPath)
        && !CloudRoots::isDataless(fPath)) {                // see writeXMP
        auto edit = [&](Xmp &xmp) {
            for (const auto &it : items) xmp.setItem(it.first, it.second);
            xmp.setItem("modifydate", xmpNow());
        };
        if (embedXmp(fPath, edit, src, &embedError)) {
            markSidecarEmbedded(fPath);
            return true;
        }
    }

    const QString sPath = FileOps::prepareSidecarForWrite(fPath);
    if (QFileInfo(fPath).isSymLink() || QFileInfo(sPath).isSymLink()) {
        G::issue("Warning", "Refusing to write sidecar: path is a symlink.", src, -1,
                 sPath);
        return false;
    }
    QFile sidecarFile(sPath);
    if (!sidecarFile.open(QIODevice::ReadWrite)) {
        G::issue("Warning", "Failed to open sidecar to write metadata.", src, -1, sPath);
        return false;
    }
    Xmp xmp(sidecarFile, G::dmInstance);
    if (!xmp.isValid && !xmp.fix()) return false;
    for (const auto &it : items) xmp.setItem(it.first, it.second);
    xmp.setItem("modifydate", xmpNow());
    const bool ok = xmp.writeSidecar(sidecarFile);
    sidecarFile.close();
    if (!ok) {
        G::issue("Warning", "Failed to write metadata to the sidecar: " + xmp.writeError,
                 src, -1, sPath);
        return false;
    }
    if (!embedError.isEmpty()) reportSidecarFallback(fPath, embedError);
    emit updateSidecarStatus(fPath);
    return true;
}

QHash<QByteArray, QString> Metadata::readSidecarItems(const QString &fPath,
                                                      const QList<QByteArray> &items)
{
    QHash<QByteArray, QString> out;
    for (const QByteArray &i : items) out.insert(i, QString());
    const QString sPath = FileOps::existingSidecar(fPath);
    if (sPath.isEmpty()) return out;
    QMutexLocker sidecarLocker(&FileOps::sidecarLock(fPath));
    QFile f(sPath);
    if (!f.open(QIODevice::ReadOnly)) return out;
    Xmp xmp(f, G::dmInstance);
    if (!xmp.isValid) return out;
    for (const QByteArray &i : items) out[i] = xmp.getItem(i);
    return out;
}

QByteArray Metadata::xmpNow()
{
    const QDateTime now = QDateTime::currentDateTime();
    return now.toOffsetFromUtc(now.offsetFromUtc()).toString(Qt::ISODate).toLatin1();
}

bool Metadata::embedXmp(const QString &fPath, const std::function<void(Xmp &)> &edit,
                        const QString &src, QString *why)
{
/*
    Apply edit to the XMP packet INSIDE fPath and write it back. Returns false, having
    reported why, when the file cannot take it -- the caller then writes the sidecar.

    A PACKET THAT CANNOT BE PARSED IS NEVER REPLACED. Xmp::fix() answers a parse failure
    by starting from an empty skeleton, which is right for Winnow's own sidecar and
    wrong here: the packet may carry another application's data (Lightroom's develop
    settings, a phone's depth map reference) that a fresh document would silently
    delete. Only the one repair that adds rather than removes (a missing rdf:about) is
    allowed on a packet that was found.
*/
    if (G::isLogger) G::log("Metadata::embedXmp", fPath);
    auto fail = [&](const QString &reason) {
        if (why) *why = reason;
        G::issue("Warning", "Could not write metadata into the file (" + reason
                 + "). It was saved to the sidecar instead.", src, -1, fPath);
        return false;
    };

    QByteArray xmpmeta;
    const XmpEmbed::Result r = XmpEmbed::read(fPath, xmpmeta);
    if (r != XmpEmbed::Result::Ok && r != XmpEmbed::Result::NoPacket)
        return fail(XmpEmbed::describe(r));

    Xmp xmp(xmpmeta, G::dmInstance);
    if (!xmp.isValid) {
        if (r == XmpEmbed::Result::Ok && xmp.err != Xmp::Err::NoRdfAbout)
            return fail("its existing XMP could not be parsed");
        if (!xmp.fix()) return fail("its XMP could not be repaired");
    }
    edit(xmp);

    if (G::backupBeforeModifying && !Utilities::backup(fPath, "backup"))
        return fail("the backup failed");

    /* Metadata only: the pixels a devPreview depicts are untouched, so carry its entry
       across the size/mtime change this write makes. Without it the next lookup reads
       the write as a different image and drops the preview -- one rating on a developed
       TIFF and Browse showed it undeveloped. See DevPreviewCache::restamp. */
    const auto before = DevPreviewCache::fileStamp(fPath);
    const XmpEmbed::Result w = XmpEmbed::write(fPath, xmp.docToByteArray());
    if (w != XmpEmbed::Result::Ok) return fail(XmpEmbed::describe(w));
    DevPreviewCache::instance().restamp(fPath, before.first, before.second);
    return true;
}

void Metadata::reportSidecarFallback(const QString &fPath, const QString &why)
{
/*
    One popup for a whole edit, not one per image: the paths collect here and the popup is
    raised once the writing loop has returned to the event loop. It waits for any popup
    already showing (an edit's own result, a progress bar) rather than replacing it.
*/
    static QMutex mutex;
    static QStringList paths;           // told of together; empty = nothing scheduled
    static QString reason;              // the first one's
    {
        QMutexLocker lock(&mutex);
        if (paths.contains(fPath)) return;
        paths << fPath;
        if (paths.size() > 1) return;   // already scheduled
        reason = why;
    }
    struct Show {
        static void later()
        {
            QTimer::singleShot(300, qApp, [] {
                if (!G::popup) return;
                if (G::popup->isVisible()) { later(); return; }
                QStringList p;
                QString r;
                {
                    QMutexLocker lock(&mutex);
                    p.swap(paths);
                    r.swap(reason);
                }
                if (p.isEmpty()) return;
                const QString text = p.size() == 1
                    ? QString("The edit could not be saved in %1 (%2). It was saved to the "
                              "sidecar %3 instead.")
                          .arg(QFileInfo(p.first()).fileName().toHtmlEscaped(),
                               r.toHtmlEscaped(),
                               QFileInfo(FileOps::sidecarPath(p.first())).fileName()
                                   .toHtmlEscaped())
                    : QString("The edit could not be saved in %1 image files. It was saved "
                              "to their sidecars instead. See Help > Logs > View session "
                              "issues.").arg(p.size());
                G::popup->showPopup(text + " Lightroom will not see it.", 6000);
            });
        }
    };
    QMetaObject::invokeMethod(qApp, [] { Show::later(); }, Qt::QueuedConnection);
}

void Metadata::markSidecarEmbedded(const QString &fPath)
{
/*
    The image now carries its own metadata, so its sidecar's copy is stale: strip the
    standard fields and set winnow:MetadataEmbedded, which parseSidecar reads as "the
    image speaks for itself". Without it the next Develop edit -- which bumps the
    sidecar's ModifyDate -- would make the stale copy the newer one, and an absent
    dc:subject would read as every keyword removed. The Develop recipe, its preview and
    orientation stay. No sidecar, nothing to do.
*/
    if (FileOps::existingSidecar(fPath).isEmpty()) return;
    const QString sPath = FileOps::prepareSidecarForWrite(fPath);
    if (QFileInfo(sPath).isSymLink()) return;
    QFile f(sPath);
    if (!f.open(QIODevice::ReadWrite)) {
        G::issue("Warning", "Failed to open sidecar to mark metadata embedded.",
                 "Metadata::markSidecarEmbedded", -1, sPath);
        return;
    }
    Xmp xmp(f, G::dmInstance);
    if (!xmp.isValid) return;       // not ours to repair; parseSidecar skips it anyway
    for (const char *item : {"rating", "label", "title", "creator", "rights",
                             "email", "url"})
        xmp.setItem(item, "");
    xmp.setItemList("subject", {});
    xmp.setItemList("hierarchicalsubject", {});
    xmp.setItem("metadataembedded", "True");
    if (!xmp.writeSidecar(f)) {
        G::issue("Warning", "Failed to mark sidecar metadata embedded: " + xmp.writeError,
                 "Metadata::markSidecarEmbedded", -1, sPath);
    }
    f.close();
}

bool Metadata::writeXMP(const QString &fPath, QString src)
{
/*
    Called by MW::setRating, MW::setColorClass, InfoView::dataChanged

    fPath: the absolute path of the file to receive the xmp metadata
    buffer: byte array containing the xmp data

    m: the current state of the metadata for fPath MUST BE UPDATED BEFORE CALLING with
       dm->imMetadata(fPath);
    because dm is not available from Metadata.

    If it is a supported image type a copy of the image file is made and any metadata
    changes are updated in buffer. If it is a raw file in the sidecarFormats hash then
    the xmp data for existing and changed metadata is written to buffer and the original
    image file is copied unchanged.
*/
    QString srcFun = "Metadata::writeXMP";
    if (G::isLogger) G::log(srcFun);
    if (FileOps::refuseVersionKey(fPath, srcFun)) return false;
    if (isPreviewCachePath(fPath, srcFun)) return false;
    QMutexLocker sidecarLocker(&FileOps::sidecarLock(fPath));
    bool isDebug = false;

    // is xmp supported for this file
    QString sPath = FileOps::sidecarPath(fPath);
    QFileInfo info(sPath);
    QString suffix = info.suffix().toLower();

    // TEMP PREVENT WRITING TO ANYTHING BUT .XMP
    if (suffix != "xmp") return false;

    // new orientation
    int newOrientation = getNewOrientation(m.orientation, m.rotationDegrees);

    /* debug
    qDebug() << "Metadata::writeXMP" << "m.rating =" << m.rating << "m._rating = " << m._rating;
    qDebug() << "Metadata::writeXMP" << "m.label =" << m.label << "m._label = " << m._label;
    qDebug() << "Metadata::writeXMP" << "m.title =" << m.title << "m._title = " << m._title;
    qDebug() << "Metadata::writeXMP" << "m.creator =" << m.creator << "m._creator = " << m._creator;
    qDebug() << "Metadata::writeXMP" << "m.copyright =" << m.copyright << "m._copyright = " << m._copyright;
    qDebug() << "Metadata::writeXMP" << "m.email =" << m.email << "m._email = " << m._email;
    qDebug() << "Metadata::writeXMP" << "m.url =" << m.url << "m._url = " << m._url;

    // qDebug() << "Metadata::writeXMP" << "m.orientation =" << m.orientation << "m._orientation = " << m._orientation;
    // qDebug() << "Metadata::writeXMP" << "m.rotationDegrees =" << m.rotationDegrees << "m._rotationDegrees = " << m._rotationDegrees;
    qDebug();
    //*/

    // has metadata been edited? ( _ is original data)
    bool ratingChanged = m.rating != m._rating;
    bool labelChanged = m.label != m._label;
    bool titleChanged = m.title != m._title;
    bool creatorChanged = m.creator != m._creator;
    bool copyrightChanged = m.copyright != m._copyright;
    bool emailChanged = m.email != m._email;
    bool urlChanged = m.url != m._url;
    /*  The capture date: written when the caller says it was just edited, and kept in
        every write while it differs from the image's own (see applyEdits). */
    const bool createdChanged = m.createdDateWrite && m.createdDate.isValid();
    const bool createdEdited = m.createdDate.isValid()
                               && CreatedDate::differs(m.createdDate, m._createdDate);
    /*
        ORDER-INSENSITIVE, and it has to be. applyXmp reads the two properties in FILE
        order and this writes them sorted, so a plain list compare would report a change
        on every Lightroom-written file. writeXMP writes every changed field in one pass,
        so that would mean a RATING edit silently rewriting the user's keyword block --
        every time, on files Winnow had never been asked to retag.

        Folded as well as sorted, so a re-spelling that differs only in case is not an
        edit either. Both properties are compared because both are written together.
    */
    auto foldSorted = [](QStringList v) {
        for (QString &s : v) s = keywordFold(s);
        v.sort();
        return v;
    };
    bool keywordsChanged = foldSorted(m.keywords) != foldSorted(m._keywords)
                        || foldSorted(m.keywordPaths) != foldSorted(m._keywordPaths);
    // bool orientationChanged = m.orientation != m._orientation;
    // bool rotationChanged = m.rotationDegrees != m._rotationDegrees;
    if (   !ratingChanged
        && !labelChanged
        && !titleChanged
        && !creatorChanged
        && !copyrightChanged
        && !emailChanged
        && !urlChanged
        && !createdChanged
        && !keywordsChanged
        // && !orientationChanged
        // && !rotationChanged
       )
    {
        qWarning() << srcFun << "Unable to write xmp buffer. No metadata has been edited."
                 << "src =" << src;
        return false;
    }

    /*  THE DATAMODEL IS TOLD ON EVERY SUCCESSFUL WRITE, not only when the sidecar is
        NEW. This was gated on the file not already existing, on the reasoning that a
        sidecar that was already there cannot have changed the row's Sidecar flag. It can:
        the flag is set from the FILE SCAN, and a row whose scan predates the sidecar --
        or whose write went to a row the proxy was filtering out, see
        MW::updateSidecarStatus -- carries false with a sidecar sitting on disk.

        A STALE FALSE IS NOT COSMETIC. DataModel::catalogRowFor reads this flag to decide
        whether to stat the sidecar, so a false flag reports sidecarMtime = 0; the catalog
        then sees a freshness stamp identical to the one it stored (the image file itself
        is untouched by a sidecar write) and SKIPS the row. The edit reaches the file and
        the model and never the index -- and because the stamps still match, every later
        commit for that row is skipped too, so it stays wrong permanently. That is what
        left a keyword written to disk with no count against it in the Keyword list and
        nothing found when filtering on it, across restarts. */
    const bool updateSidecar = true;

    /*  The edits, applied to whichever document receives them -- the file's own packet
        or the sidecar. all = write every field, not only the changed ones: a sidecar
        that was stripped when the image took its metadata (see markSidecarEmbedded) has
        to be made whole again before it can speak for the image. UTF-8 throughout; these
        went through toLatin1(), which turned every accent outside Latin-1 and all CJK
        into '?'. */
    auto applyEdits = [&](Xmp &xmp, bool all) {
        if (all || urlChanged) xmp.setItem("url", m.url.toUtf8());
        if (all || emailChanged) xmp.setItem("email", m.email.toUtf8());
        if (all || copyrightChanged) xmp.setItem("rights", m.copyright.toUtf8());
        if (all || creatorChanged) xmp.setItem("creator", m.creator.toUtf8());
        if (all || titleChanged) xmp.setItem("title", m.title.toUtf8());
        if (all || labelChanged) xmp.setItem("Label", m.label.toUtf8());
        if (all || ratingChanged) xmp.setItem("Rating", m.rating.toUtf8());
        /*  BOTH, whenever EITHER changed: they are one fact in two properties.
            setItemList rather than setItem -- these are rdf:Bag lists, and setItem
            refuses them (it used to delete them). An empty list removes the property,
            which is how the last keyword is taken off an image. */
        if (all || keywordsChanged) {
            xmp.setItemList("subject", m.keywords);
            xmp.setItemList("hierarchicalsubject", m.keywordPaths);
        }
        /*  AN EDITED CAPTURE DATE GOES WITH EVERY WRITE, into whichever packet this is.
            It is written when made (createdChanged, from InfoView::dataChanged), but a
            later edit can move the image's metadata from the sidecar into the file (or
            back), and a date left behind in the other packet would be lost: a stripped
            sidecar is not read for it (markSidecarEmbedded). */
        if (createdChanged || createdEdited)
            xmp.setItem("datetimeoriginal", CreatedDate::toXmp(m.createdDate).toUtf8());
        xmp.setItem("ModifyDate", xmpNow());
    };

    /*  INTO THE FILE when the user permits it, as Lightroom does for these formats. A
        failure is reported and the edit still lands in the sidecar below, so it is never
        lost -- only not where the user asked for it. */
    /*  NOT INTO A CLOUD PLACEHOLDER: rewriting the file would download it first. The edit
        goes to the sidecar, as for a format that cannot embed (MW::isSidecarWritable). */
    QString embedError;         // why the file could not take it, for the popup
    if (G::modifySourceFiles && XmpEmbed::canEmbed(fPath) && !CloudRoots::isDataless(fPath)) {
        if (embedXmp(fPath, [&](Xmp &xmp) { applyEdits(xmp, false); }, srcFun,
                     &embedError)) {
            markSidecarEmbedded(fPath);
            return true;
        }
    }

    // data edited, open the sidecar
    if (p.file.isOpen()) {
        G::issueDedup("Warning", "Sidecar not written: the file handle was still open "
                      "from another read", "Metadata::writeXMP", -1, fPath);
        return false;
    }
    sPath = FileOps::prepareSidecarForWrite(fPath);
    p.file.setFileName(sPath);
    // Refuse to write through a symlink so a planted sidecar can't redirect to a sensitive target.
    if (QFileInfo(fPath).isSymLink() || QFileInfo(sPath).isSymLink()) {
        G::issue("Warning", "Refusing to write sidecar: path is a symlink.", "Metadata::writeXMP", -1, fPath);
        return false;
    }
    if (!p.file.open(QIODevice::ReadWrite)) {
        G::issueDedup("Warning", "Could not open the sidecar to save the edit: " +
                      p.file.errorString(), "Metadata::writeXMP", -1, sPath);
        return false;
    }

    // if current xmp is invalid then fix
    Xmp xmp(p.file, p.instance);
    if (!xmp.isValid && !xmp.fix()) return false;

    const bool wasEmbedded = xmp.getItem("metadataembedded") == "True";
    if (wasEmbedded) xmp.setItem("metadataembedded", "");
    applyEdits(xmp, wasEmbedded);


    // get the buffer to write to a new p.file
    /* write orientation directly into jpg
    if (suffix == "jpg") {
        QByteArray buffer;
        p.file.seek(0);
        buffer = p.file.readAll();
        // Update orientation first, as orientation is written to EXIF, not
        // XMP, for known formats. Writing subsequent xmp could change file length
        // and make the orientationOffset incorrect.

        if (orientationChanged && m.orientationOffset > 0) {
            QChar c = newOrientation & 0xFF;
            QByteArray ba;
            ba.append(c);
            buffer.replace(static_cast<int>(m.orientationOffset), 1, ba);
        }
        xmp.writeJPG(buffer);
    }
    //*/

    /*  THE RETURN VALUE IS CHECKED, unlike before. writeOrientation and
        writeDevelopSidecar both report a failed sidecar write and this did not, so a
        failure here was silent -- and with keywords in the payload a silent failure is a
        user losing tagging work they can see on screen and believe is saved. */
    if (!xmp.writeSidecar(p.file)) {
        G::issue("Warning", "Failed to write sidecar: " + xmp.writeError,
                 "Metadata::writeXMP", -1, fPath);
        p.file.close();
        return false;
    }

    if (!embedError.isEmpty()) reportSidecarFallback(fPath, embedError);
    if (updateSidecar) emit updateSidecarStatus(fPath);

    p.file.close();
    return true;
}

quint32 Metadata::findInFile(QString s, quint32 offset, quint32 range)
{
/*
Returns the file offset to the start of the search string. If not
found returns 0.

QFile p.file must be assigned and open.
*/
    if (G::isLogger) G::log("Metadata::findInFile");
    uint firstCharCode = static_cast<unsigned int>(s[0].unicode());
    p.file.seek(offset);
    for (quint32 i = offset; i < offset + range; i++) {
        if (Utilities::get8(p.file.read(1)) == firstCharCode) {
            bool rejected = false;
            for (int j = 1; j < s.length(); j++) {
                uint nextCharCode = static_cast<unsigned int>(s[j].unicode());
                uint byte = Utilities::get8(p.file.read(1));
                if (byte != nextCharCode) rejected = true;
                if (rejected) break;
            }
            if (!rejected) return static_cast<quint32>(p.file.pos() - s.length());
        }
    }
    return 0;
}

void Metadata::verifyEmbeddedJpg(quint32 &offset, quint32 &length)
{
/*
JPEGs start with FFD8 and end with FFD9.  This function confirms the embedded
JPEG is correct.  If it is not then the function sets the offset and length
to zero.  At the end of the readMetadata function the offsets and lengths are
checked to make sure there is valid data.

** Not being used **
*/
    if (G::isLogger) G::log("Metadata::verifyEmbeddedJpg");
    p.file.seek(offset);
    if (Utilities::get16(p.file.peek(2)) == 0xFFD8) {
        p.file.seek(offset + length - 2);
        if (Utilities::get16(p.file.peek(2)) == 0xFFD9) {
            // all is well
            return;
        }
    }
    // problem - set to zero
    offset = 0;
    length = 0;
}

/*
    A FORMAT PARSER THAT RETURNED FALSE. Most stop partway, after the fields that matter
    have been read (a MakerNote they cannot follow, a short IFD): the row keeps what was
    read, and a false would mark it MetaFailed, which Pixmap::load treats as an image it
    cannot show. So a stop still succeeds when the image can be shown -- an embedded
    preview, or the sensor size for a decode -- and is logged, once per format, with the
    file. A stop before either fails the read ("Unable to parse metadata").
*/
bool Metadata::parseOutcome(const char *format, bool ok)
{
    if (ok) return true;
    const bool usable = (m.offsetFull > 0 && m.lengthFull > 0)
                        || (m.offsetThumb > 0 && m.lengthThumb > 0)
                        || (m.width > 0 && m.height > 0);
    if (!usable) return false;
    G::issueDedup("Warning", QString("%1 metadata read stopped early; some fields may be "
                  "missing").arg(format), "Metadata::parse", -1, p.fPath);
    return true;
}

bool Metadata::parseNikon()
{
    if (G::isLogger) G::log("Metadata::parseNikon");
    if (nikon == nullptr) nikon = new Nikon;
    const bool ok = nikon->parse(p, m, ifd, exif, jpeg, gps);
    if (p.report) reportMetadata();
    return parseOutcome("Nikon", ok);
}

bool Metadata::parseCanon()
{
    if (G::isLogger) G::log("Metadata::parseCanon");
    if (canon == nullptr) canon = new Canon;
    const bool ok = canon->parse(p, m, ifd, exif, jpeg, gps);
    if (p.report) reportMetadata();
    return parseOutcome("Canon", ok);
}

bool Metadata::parseCanonCR3()
{
    if (G::isLogger) G::log("Metadata::parseCanonCR3");
//    CanonCR3 canonCR3(p, m, ifd, exif, jpeg);
//    canonCR3.parse();
    if (canonCR3 == nullptr) canonCR3 = new CanonCR3;
    const bool ok = canonCR3->parse(&p, &m, ifd, exif, jpeg, gps);
    if (p.report) reportMetadata();
    return parseOutcome("Canon CR3", ok);
}

bool Metadata::parseOlympus()
{
    if (G::isLogger) G::log("Metadata::parseOlympus");
    if (olympus == nullptr) olympus = new Olympus;
    const bool ok = olympus->parse(p, m, ifd, exif, jpeg, gps);
    if (p.report) reportMetadata();
    return parseOutcome("Olympus", ok);
}

bool Metadata::parseSony()
{
    if (G::isLogger) G::log("Metadata::parseSony");
    if (sony == nullptr) sony = new Sony;
    const bool ok = sony->parse(p, m, ifd, exif, jpeg, gps);
    if (p.report) reportMetadata();
    return parseOutcome("Sony", ok);
}

bool Metadata::parseFuji()
{
    if (G::isLogger) G::log("Metadata::parseFuji");
    if (fuji == nullptr) fuji = new Fuji;
    const bool ok = fuji->parse(p, m, ifd, exif, jpeg);
    if (p.report) reportMetadata();
    return parseOutcome("Fuji", ok);
}

bool Metadata::parseDNG()
{
    if (G::isLogger) G::log("Metadata::parseDNG");
    if (dng == nullptr) dng = new DNG;
    if (iptc == nullptr) iptc = new IPTC;
    const bool ok = dng->parse(p, m, ifd, iptc, exif, jpeg, gps);
    if (p.report) reportMetadata();
    return parseOutcome("DNG", ok);
}

bool Metadata::parseTIF()
{
    if (G::isLogger) G::log("Metadata::parseTIF");
    if (tiff == nullptr) tiff = new Tiff;
    if (irb == nullptr) irb = new IRB;
    const bool ok = tiff->parse(p, m, ifd, irb, iptc, exif, gps);
    if (p.report) reportMetadata();
    return parseOutcome("TIFF", ok);
}

bool Metadata::parsePNG()
{
    if (G::isLogger) G::log("Metadata::parsePNG");
    if (png == nullptr) png = new PNG;
    bool ok = png->parse(p, m, ifd, exif, gps);
    if (ok && p.report) reportMetadata();
    return ok;
}

bool Metadata::parseJXL()
{
    if (G::isLogger) G::log("Metadata::parseJXL");
    const bool ok = Jxl::ParseMetadata(p, m, ifd, exif, gps);
    if (p.report) reportMetadata();
    return parseOutcome("JPEG XL", ok);
}

bool Metadata::parsePanasonic()
{
    if (G::isLogger) G::log("Metadata::parsePanasonic");
    if (panasonic == nullptr) panasonic = new Panasonic;
    const bool ok = panasonic->parse(p, m, ifd, exif, jpeg);
    if (p.report) reportMetadata();
    return parseOutcome("Panasonic", ok);
}

bool Metadata::parseJPG(quint32 startOffset)
{
//    qDebug() << "Metadata::parseJPG" << p.file.fileName();
    if (G::isLogger)
        G::log("Metadata::parseJPG", p.fPath);
    if (!p.file.isOpen()) {
        QString msg = "File not open.";
        G::issueDedup("Warning", msg, "Metadata::parseJPG", m.row, p.fPath);
        return false;
    }

    // might be a HEIC
    if (p.file.read(14).contains("ftypheic")) {
        return parseHEIF();
    }
    p.file.seek(0);

    p.offset = startOffset;
    if (p.file.fileName() == "") {
        QString msg = "Blank file name.";
        G::issueDedup("Warning", msg, "Metadata::parseJPG", m.row);
        return false;
    }
    bool ok = jpeg->parse(p, m, ifd, iptc, exif, gps);
    if (ok && p.report) reportMetadata();

    // check if HEIC file with JPG extension
    if (!ok) {

    }

    // fix missing thumbnail (use external program ExifTool)
    if (ok && m.isEmbeddedThumbMissing && m.isReadWrite &&
        G::modifySourceFiles && G::autoAddMissingThumbnails)
    {
        p.file.close();
        m.isEmbeddedThumbMissing = !jpeg->embedThumbnail(m.fPath);
    }

    return ok;
}

bool Metadata::parseHEIF()
{
    if (G::isLogger) G::log("Metadata::parseHEIF");
    // might be a JPG
    if (Utilities::get16(p.file.read(2)) == 0xFFD8) {
        // qDebug() << "Metadata::parseHEIF is a jpg";
        bool ok = parseJPG(0);
        return ok;
    }
    #ifdef Q_OS_WIN
    // rgh remove heic
    if (heic == nullptr) heic = new Heic;
    bool ok = heic->parseLibHeif(p, m, ifd, exif, gps);
    if (ok && p.report) reportMetadata();
    return ok;
    #else
    heic = new Heic;
    bool ok = heic->parseHeic(p, m, ifd, exif, gps);
    delete heic;
    // qDebug() << "Metadata::parseHEIF heic->parseHeic" << ok << p.fPath;
    if (ok && p.report) reportMetadata();
    return ok;
    #endif
}

void Metadata::resolveCreatedDate()
{
/*
    The capture date Winnow shows. m._createdDate keeps the date the image records, and an
    XMP exif:DateTimeOriginal that differs from it (to the second) replaces m.createdDate:
    the user edited the date, in the Metadata panel (Created*) or in Lightroom. An XMP
    copy equal to the image's date changes nothing, so the image's subseconds survive.
    Called once the parser and the sidecar have both been read.
*/
    m._createdDate = m.createdDate;
    /*  AN IMAGE THAT RECORDS NO DATE (a scan) has the file's birth time as its original,
        as its Created column already does before any edit. Set HERE, so every holder of
        the original -- the datamodel, the catalog scanner, image.orig_captured -- gets
        the same one; left invalid, a scan's edited date had nothing to differ from and
        Created*'s '*' stayed white (2026-12-05). */
    if (!m._createdDate.isValid() && !m.fPath.isEmpty())
        m._createdDate = QFileInfo(m.fPath).birthTime();
    if (m.xmpCreatedDate.isValid() && CreatedDate::differs(m.xmpCreatedDate, m.createdDate))
        m.createdDate = m.xmpCreatedDate;
    m.xmpCreatedDate = QDateTime();
}

bool Metadata::parseSidecar()
{
    if (G::isLogger) G::log("Metadata::parseSidecar");
    if (G::stop) return false;

    /* metadata->m is reused for every file, so this must be cleared on EVERY path
       through here -- including the early returns below -- or the previous image's
       develop badge leaks onto this one. */
    m.developEdited = false;
    m.devPreviewKey.clear();
    m.versions.clear();
    m.stackId.clear();
    m.stackPos = 0;
    m.cropFx = m.cropFy = 1.0f;

    QString sidecarPath = FileOps::existingSidecar(QFileInfo(p.file).absoluteFilePath());
    QFile sidecarFile(sidecarPath);
    /* debug
    qDebug() << "Metadata::parseSidecar"
             << "sidecarPath" << sidecarPath
             << "sidecarFile.exists()" << sidecarFile.exists()
                ;
                //*/

    // no sidecar file
    if (sidecarPath.isEmpty()) {
        return false;
    }

    if (G::instanceClash(p.instance, "Metadata::parseSidecar")) {
        return false;
    }

    /*  A sidecar still in the cloud (Utilities/cloudroots.h) is not opened: that would
        download it, blocking this reader for a network round trip per image. Its rating
        and keywords arrive when the sidecar does (the scroll verify pass notices). */
    if (CloudRoots::isDataless(sidecarPath)) {
        G::issueDedup("Comment", "Sidecar not downloaded from the cloud.",
                      "Metadata::parseSidecar", m.row, sidecarPath);
        return false;
    }

    if (!sidecarFile.open(QIODevice::ReadOnly)) {
        QString msg = "Failed to open sidecar file.";
        G::issueDedup("Warning", msg, "Metadata::parseSidecar", m.row, sidecarPath);
        return false;
    }

    // parse sidecar
    Xmp xmp(sidecarFile, p.instance);

    /* Does this image carry Develop edits? Read while the sidecar is already open and
       parsed on this worker thread, so the develop badge costs no extra I/O. */
    if (xmp.isValid) {
        const QString blob = xmp.getItem("develop");
        m.developEdited = !blob.isEmpty();
        /* Keyed on the RECIPE, not on the stored preview key, so the value means "what
           this image should look like" rather than "what was last rendered". A devPreview
           whose key does not match simply misses. */
        if (m.developEdited) m.devPreviewKey = devPreviewKey(blob);
        /* The format parse ran first, so the dimensions are known. */
        developCropFactors(blob, m.width, m.height, m.orientation, m.cropFx, m.cropFy);

        /* The versions, from the same parsed document. A corrupt set reads as none
           here; Versions::update refuses to overwrite it, so nothing is lost. */
        const QString vb64 = xmp.getItem("versions");
        if (!vb64.isEmpty()) {
            const VersionSet set = VersionSet::fromBase64(vb64, VersionSet::Detail::Recipe);
            /* The BASE key (one-argument overload): summaries feed the key column. */
            m.versions = Versions::summaries(
                set, static_cast<QString (*)(const QString &)>(&Metadata::devPreviewKey));
            // summaries keeps the set's order
            for (int i = 0; i < m.versions.size() && i < set.versions.size(); ++i)
                developCropFactors(set.versions.at(i).develop, m.width, m.height,
                                   m.orientation, m.versions[i].cropFx,
                                   m.versions[i].cropFy);
        }

        /* The stack, from the same parsed document (Metadata/stacks.h). */
        const StackRef stack = StackRef::fromString(xmp.getItem("stack"));
        m.stackId = stack.id;
        m.stackPos = stack.pos;
    }

    // report
    if (p.report) {
        MetaReport::header("Sidecar XMP Extract", p.rpt);
        if (!xmp.err) p.rpt << xmp.docToQString();
        else {
            p.rpt << "ERROR: " << xmp.errMsg[xmp.err] << "\n";
            p.rpt << xmp.docToQString();
        }
    }

    if (!xmp.isValid) {
        /* Nothing in it is loaded (rating, label, keywords, develop settings), and the
           next edit keeps a copy and starts a new one (Xmp::fix). */
        QString why = xmp.errMsg.value(xmp.err);
        if (!xmp.parseError.isEmpty()) why += ": " + xmp.parseError;
        G::issueDedup("Warning", "Sidecar could not be read, nothing in it was loaded: " +
                      why, "Metadata::parseSidecar", m.row, sidecarPath);
        sidecarFile.close();
        return false;
    }

    // extract metadata from sidecar xmp
    if (p.instance != G::dmInstance) {
        QString msg = "Instance clash.";
        G::issueDedup("Comment", msg, "Metadata::parseSidecar", m.row, sidecarPath);
    }

    // newer-wins: if embedded XMP carries a ModifyDate that is later than the sidecar's,
    // keep the embedded values already loaded by the format parser and skip the sidecar.
    QDateTime sidecarModifyDate = QDateTime::fromString(xmp.getItem("modifydate"), Qt::ISODate);
    if (p.xmpModifyDate.isValid() && sidecarModifyDate.isValid()
        && sidecarModifyDate < p.xmpModifyDate) {
        sidecarFile.close();
        return false;
    }

    /*  THE LOCATION, read first: a sidecar flagged metadataembedded still speaks for it
        (writeGpsToSidecar never embeds). Both axes or neither, and it WINS over the
        file's own GPS -- it is where a location set in Winnow, or in Lightroom for a
        raw file, lives. */
    {
        double la = 0, lo = 0;
        if (Geo::fromXmpCoord(xmp.getItem("gpslatitude"), true, la)
            && Geo::fromXmpCoord(xmp.getItem("gpslongitude"), false, lo)
            && !(la == 0 && lo == 0))
            m.gpsCoord = Geo::formatCoord(la, lo);
    }

    QString s;
    /*  THE IMAGE CARRIES ITS OWN METADATA. Written while "Permit image file
        modification" was on, which also stripped rating, title, keywords... out of this
        sidecar (Metadata::markSidecarEmbedded). Their ABSENCE here means nothing, and
        the keyword read below would take it as "all keywords removed". Orientation is
        still Winnow's to keep here: it is not embedded. */
    if (xmp.getItem("metadataembedded") == "True") {
        s = xmp.getItem("orientation");
        if (!s.isEmpty()) applySidecarOrientation(m, s.toInt());
        sidecarFile.close();
        return true;
    }
    s = xmp.getItem("rating"); if (!s.isEmpty()) {m.rating = s; m._rating = s;}
    s = xmp.getItem("label"); if (!s.isEmpty()) {m.label = s; m._label = s;}
    s = xmp.getItem("title"); if (!s.isEmpty()) {m.title = s; m._title = s;}
    s = xmp.getItem("creator"); if (!s.isEmpty()) {m.creator = s; m._creator = s;}
    s = xmp.getItem("rights"); if (!s.isEmpty()) {m.copyright = s; m._copyright = s;}
    s = xmp.getItem("email"); if (!s.isEmpty()) {m.email = s; m._email = s;}
    s = xmp.getItem("url"); if (!s.isEmpty()) {m.url = s; m._url = s;}
    s = xmp.getItem("orientation"); if (!s.isEmpty()) applySidecarOrientation(m, s.toInt());
    // an edited capture date (Metadata/createddate.h); resolveCreatedDate folds it in
    {
        const QDateTime dt = CreatedDate::fromXmp(xmp.getItem("datetimeoriginal"));
        if (dt.isValid()) m.xmpCreatedDate = dt;
    }

    /* KEYWORDS. This is the only route by which keywords reach a raw file: Lightroom
       does not write into a NEF, CR2, ARW or RW2, it writes a .xmp beside it, so a
       sidecar read that skipped dc:subject -- as this one did -- lost every keyword the
       user had ever applied to their raw library.

       Unlike the scalars above these are NOT guarded on isEmpty(). An empty list in a
       sidecar that is otherwise newer means the keywords were REMOVED, and honouring
       that is the whole point of the newer-wins rule this function already applies. */
    m.keywords = xmp.getItemList("subject");
    m.keywordPaths = xmp.getItemList("hierarchicalsubject");
    /*  The originals, for writeXMP's change detection. This is the LAST word on a raw
        file's keywords -- the sidecar is where Lightroom writes them -- so the shadow
        has to be taken here too, after the sidecar has overwritten whatever the image
        itself said. */
    m._keywords = m.keywords;
    m._keywordPaths = m.keywordPaths;
    /*
    qDebug() << "Metadata::parseSidecar" << s << sidecarPath;
    //*/

    sidecarFile.close();
    return true;

}

void Metadata::clearMetadata()
{
    if (G::isLogger) G::log("Metadata::clearMetadata");
    p.fPath = "";
    p.xmpModifyDate = QDateTime();
    m.fPath = "";
    m.fName = "";
    m.createdDate = QDateTime();
    m._createdDate = QDateTime();
    m.xmpCreatedDate = QDateTime();
    m.createdDateWrite = false;
    m.modifiedDate = QDateTime();
    m.year = "";
    m.day = "";
    m.metaStatus = G::MetaNotAttempted;
    m.offsetFull = 0;
    m.lengthFull = 0;
    m.widthOrigPreview = 0;
    m.heightOrigPreview = 0;
    m.offsetThumb = 0;
    m.lengthThumb = 0;
    m.isBigEnd = false;
    m.ifdOffsets.clear();
    m.ifd0Offset = 0;
    m.offsetFull = 0;
    m.lengthFull = 0;
    m.widthOrigPreview = 0;
    m.heightOrigPreview = 0;
    m.offsetThumb = 0;
    m.lengthThumb = 0;
    m.xmpSegmentOffset = 0;
    m.orientationOffset = 0;
    m.iccSegmentOffset = 0;
    m.iccSegmentLength = 0;
    m.iccBuf.clear();
    m.colorSpace = 0;
    m.isEmbeddedThumbMissing = false;
    m.compare = false;
    m.width = 0;
    m.height = 0;
    m.orientation = 1;
    m.rotationDegrees = 0;
    m.previewTurn = 0;
    m.make = "";
    m.model = "";
    m.exposureTime = "";
    m.exposureTimeNum = 0;
    m.aperture = "";
    m.apertureNum = 0;
    m.ISO = "";
    m.ISONum = 0;
    m.exposureCompensation = "";
    m.exposureCompensationNum = 0;  // crazy value so cane check if not
    m.shootingInfo = "";
    m.focalLength = "";
    m.focalLengthNum = 0;
    m.focusX = -1;
    m.focusY = -1;
    m.gpsCoord = "";
    m.keywords.clear();
    m.keywordPaths.clear();
    m.versions.clear();
    m.title = "";
    m.lens = "";
    m.creator = "";
    m.copyright = "";
    m.email = "";
    m.url = "";
    m.duration = "";
    m.shutterCount = 0;
    m.cameraSN = "";
    m.lensSN = "";
    m.rating = "";
    m.label = "";
    m._title = "";                    // original value
    m._creator = "";                  // original value
    m._copyright = "";                // original value
    m._email = "";                    // original value
    m._url = "";                      // original value
    m._rating = "";                   // original value
    m._label = "";                    // original value
    m.loadMsecPerMp = 0;
    nikonLensCode = "";
    m.err.clear();
}

void Metadata::testNewFileFormat(const QString &path)
{
    p.report = true;

    if (p.report) {
        p.rpt.flush();
        reportString = "";
        p.rpt.setString(&reportString);
        p.rpt << "\nFile name = " << path << "\n";
    }
    clearMetadata();
    p.file.setFileName(path);
    if (p.file.isOpen()) {
        return;
    }
    qDebug() << "Metadata::testNewFileFormat" << "Open " << p.file.fileName();
    p.file.open(QIODevice::ReadOnly);

    // edit test format to use:


    p.file.close();
//    qDebug() << "Metadata::testNewFileFormat" << "Close" << p.file.fileName();
//    reportMetadata();
}

QString Metadata::readExifToolTag(QString fPath, QString tag)
{
    QStringList args;
    args += "-T";
    args += "-" + tag;            // tag
    args += fPath;                    // src file
    QProcess process;
    process.start(exifToolPath, args);
    process.waitForFinished();
    QString output = process.readAllStandardOutput();
    if (output.endsWith("\n")) {
        output.chop(1);
    }
    //qDebug() << "Metadata::readExifToolTag" << output << fPath;
    return output;
}

Metadata::SniffResult Metadata::sniffFamily(QFile &file)
{
    SniffResult r;
    qint64 saved = file.pos();
    file.seek(0);
    QByteArray head = file.read(16);
    file.seek(saved);
    if (head.size() < 16) return r;

    const auto b = reinterpret_cast<const unsigned char *>(head.constData());

    // JPEG: FF D8
    if (b[0] == 0xFF && b[1] == 0xD8) { r.family = FileFamily::JPEG; return r; }

    // PNG: 89 50 4E 47 0D 0A 1A 0A
    if (b[0] == 0x89 && b[1] == 0x50 && b[2] == 0x4E && b[3] == 0x47 &&
        b[4] == 0x0D && b[5] == 0x0A && b[6] == 0x1A && b[7] == 0x0A) {
        r.family = FileFamily::PNG; return r;
    }

    // TIFF: "II" 2A 00 (little-endian) or "MM" 00 2A (big-endian).
    if ((b[0] == 'I' && b[1] == 'I' && b[2] == 0x2A && b[3] == 0x00) ||
        (b[0] == 'M' && b[1] == 'M' && b[2] == 0x00 && b[3] == 0x2A)) {
        r.family = FileFamily::TIFF; return r;
    }

    // ISO Base Media File Format: bytes 4-7 = "ftyp", brand at 8-11.
    if (b[4] == 'f' && b[5] == 't' && b[6] == 'y' && b[7] == 'p') {
        r.family = FileFamily::ISOBMFF;
        r.isobmffBrand = head.mid(8, 4);
        return r;
    }

    // Fuji RAF: "FUJIFILMCCD-RAW".
    if (head.startsWith("FUJIFILMCCD-RAW")) { r.family = FileFamily::RAF; return r; }

    // GIF: "GIF87a" or "GIF89a".
    if (head.startsWith("GIF87a") || head.startsWith("GIF89a")) {
        r.family = FileFamily::GIF; return r;
    }

    // BMP: "BM".
    if (b[0] == 'B' && b[1] == 'M') { r.family = FileFamily::BMP; return r; }

    /* JPEG XL: a bare codestream (FF 0A) or the container's signature box
       (ImageFormats/Jxl/jxlboxes.h). */
    if (JxlBoxes::sniff(head) != JxlBoxes::Kind::NotJxl) {
        r.family = FileFamily::JXL; return r;
    }

    // WEBP: "RIFF" .... "WEBP".
    if (b[0] == 'R' && b[1] == 'I' && b[2] == 'F' && b[3] == 'F' &&
        b[8] == 'W' && b[9] == 'E' && b[10] == 'B' && b[11] == 'P') {
        r.family = FileFamily::WEBP; return r;
    }

    return r;
}

Metadata::FileFamily Metadata::extensionFamily(const QString &ext) const
{
    if (ext == "jpg" || ext == "jpeg") return FileFamily::JPEG;
    if (ext == "tif" || ext == "tiff") return FileFamily::TIFF;
    // TIFF-based raws (per `hasJpg` minus the non-TIFF members: raf is RAF, cr3 is ISOBMFF).
    if (ext == "cr2" || ext == "nef" || ext == "dng" || ext == "orf" ||
        ext == "arw" || ext == "sr2" || ext == "rw2") return FileFamily::TIFF;
    if (ext == "png") return FileFamily::PNG;
    if (ext == "heic" || ext == "hif" || ext == "heif") return FileFamily::ISOBMFF;
    if (ext == "cr3") return FileFamily::ISOBMFF;
    // Common ISO-BMFF video extensions. Others in videoFormats (avi, mkv, asf, …) have their own magic.
    if (ext == "mp4" || ext == "mov" || ext == "m4v" || ext == "m4p" || ext == "qt") return FileFamily::ISOBMFF;
    if (ext == "raf") return FileFamily::RAF;
    if (ext == "gif") return FileFamily::GIF;
    if (ext == "bmp") return FileFamily::BMP;
    if (ext == "webp") return FileFamily::WEBP;
    if (ext == "jxl") return FileFamily::JXL;
    return FileFamily::Unknown;
}

QString Metadata::reconcileExt(const QString &ext, const SniffResult &sniff) const
{
    if (sniff.family == FileFamily::Unknown) return ext;

    const FileFamily extFam = extensionFamily(ext);

    // Within ISO-BMFF, brand may force a sub-family override (HEIC vs CR3 vs video).
    const bool heicBrand = sniff.isobmffBrand == QByteArray("heic")
                        || sniff.isobmffBrand == QByteArray("heix")
                        || sniff.isobmffBrand == QByteArray("mif1")
                        || sniff.isobmffBrand == QByteArray("msf1");
    const bool cr3Brand  = sniff.isobmffBrand == QByteArray("crx ");

    if (extFam == sniff.family) {
        if (sniff.family == FileFamily::ISOBMFF) {
            const bool extIsHeic = (ext == "heic" || ext == "hif" || ext == "heif");
            const bool extIsCr3  = (ext == "cr3");
            if (heicBrand && !extIsHeic) return "heic";
            if (cr3Brand  && !extIsCr3)  return "cr3";
        }
        return ext;
    }

    switch (sniff.family) {
        case FileFamily::JPEG: return "jpg";
        case FileFamily::TIFF: return "tif";
        case FileFamily::PNG:  return "png";
        case FileFamily::ISOBMFF:
            if (heicBrand) return "heic";
            if (cr3Brand)  return "cr3";
            return ext;   // unknown brand (mp42/isom/…) — don't guess.
        case FileFamily::RAF:  return "raf";
        case FileFamily::GIF:  return "gif";
        case FileFamily::BMP:  return "bmp";
        case FileFamily::WEBP: return "webp";
        case FileFamily::JXL:  return "jxl";
        default:               return ext;
    }
}

bool Metadata::readMetadata(bool isReport, const QString &path, QString source)
{
    if (G::isLogger)
        G::log("Metadata::readMetadata", path + " Source: " + source);
    // qDebug() << "Metadata::readMetadata" << source;

    // make sure file is available ie usb drive might have been ejected
    QFileInfo fileInfo(path);
    if (!fileInfo.exists()) return false;

    p.report = isReport;
    if (p.report) {
        p.rpt.flush();
        reportString = "";
        p.rpt.setString(&reportString);
        p.rpt << Utilities::centeredRptHdr('=', "Metadata Diagnostics for Current Image");
        p.rpt << "\n";
    }

    m.fPath = path;
    p.fPath = path;
    p.file.setFileName(path);

    if (p.file.isOpen()) {
        QString msg =  "File already open.";
        G::issueDedup("Warning", msg, "Metadata::readMetadata", m.row, path);
        return false;
    }

    if (p.report) {
        p.rpt << "\nFile name = " << path << "\n";
    }

    // check file permissions
    QFileDevice::Permissions oldPermissions = fileInfo.permissions();
    m.permissions = oldPermissions;
    m.isReadWrite = (oldPermissions & QFileDevice::ReadUser) && (oldPermissions & QFileDevice::WriteUser);
    if (!(oldPermissions & QFileDevice::ReadUser)) {
        QFileDevice::Permissions newPermissions = fileInfo.permissions() | QFileDevice::ReadUser;
        QFile(path).setPermissions(newPermissions);
    }

    QString ext = fileInfo.suffix().toLower();
    bool parsed = false;
    if (p.file.open(QIODevice::ReadOnly)) {
        if (jpeg == nullptr) jpeg = new Jpeg;
        if (ifd == nullptr) ifd = new IFD;
        ifd->exifColorSpace = -1;       // per image; see the fallback after the parse
        ifd->interopOffset = 0;
        ifd->dngPreviewColorSpace = -1;
        if (exif == nullptr) exif = new Exif;
        if (gps == nullptr) gps = new GPS;
        // Magic-byte sniffing overrides the extension when content disagrees with the name.
        // Subsumes the previous one-off `ftypheic` check.
        {
            const SniffResult sniff = sniffFamily(p.file);
            const QString routedExt = reconcileExt(ext, sniff);
            if (routedExt != ext) {
                G::issue("Info",
                         "Magic-byte/extension mismatch: routed to " + routedExt,
                         "Metadata::readMetadata", m.row, path);
                ext = routedExt;
            }
        }
        if (ext == "arw")  parsed = parseSony();
        if (ext == "cr2")  parsed = parseCanon();
        if (ext == "cr3")  parsed = parseCanonCR3();
        if (ext == "dng")  parsed = parseDNG();
        if (ext == "heic") parsed = parseHEIF();   // rgh remove heic ??
        if (ext == "hif")  parsed = parseHEIF();
        if (ext == "jpg")  parsed = parseJPG(0);
        if (ext == "jpeg") parsed = parseJPG(0);
        if (ext == "nef")  parsed = parseNikon();
        if (ext == "orf")  parsed = parseOlympus();
        if (ext == "raf")  parsed = parseFuji();
        if (ext == "rw2")  parsed = parsePanasonic();
        if (ext == "tif")  parsed = parseTIF();
        if (ext == "png")  parsed = parsePNG();
        if (ext == "jxl")  parsed = parseJXL();
        /*  THE COLOR SPACE. A parser that found an embedded profile (or a HEIC nclx
            box) has already set it; otherwise the EXIF ColorSpace tag, which IFD
            records whichever parser walked the EXIF directory -- 13 formats, one place.
            For a raw that is the camera's setting, i.e. what its embedded previews were
            encoded in. See Metadata/colorspaces.h. */
        /*  A DNG states its previews' space outright (PreviewColorSpace), and it can
            disagree with EXIF: a Lightroom panorama carries EXIF Uncalibrated from its
            source frames and an sRGB preview. */
        if (m.colorSpace == ColorSpaces::None)
            m.colorSpace = ColorSpaces::fromDngPreview(ifd->dngPreviewColorSpace);
        if (m.colorSpace == ColorSpaces::None)
            m.colorSpace = ColorSpaces::fromExif(ifd->exifColorSpace);
        /*  UNCALIBRATED IS ADOBE RGB, for a raw. EXIF has one real value, 1 = sRGB;
            0xFFFF only says "not sRGB", and a camera writes it when it is set to Adobe
            RGB -- the only other space a camera offers. Where the file states it
            outright (InteropIndex R03, the Canon / Nikon MakerNote) the parser has
            already said so; this covers the rest (Olympus OM-1 says nothing else).
            Not applied to JPEGs and TIFFs: an edited file can be Uncalibrated for
            other reasons, and stays so unless it carries R03. */
        if (m.colorSpace == ColorSpaces::Uncalibrated && hasJpg.contains(ext))
            m.colorSpace = ColorSpaces::AdobeRGB;
        p.file.close();
        //QFile(path).setPermissions(oldPermissions);
        if (p.file.isOpen()) {
            QString msg =  "Could not close file after format was read.";
            G::issueDedup("Warning", msg, "Metadata::readMetadata", m.row, path);
        }

        parseSidecar();
        resolveCreatedDate();

        // binary or runaway user text (see Metadata/metatext.h)
        const QStringList junk = MetaText::cleanFields(m);
        if (!junk.isEmpty()) {
            QString msg = "Unreadable " + junk.join(", ") + " discarded or truncated.";
            G::issueDedup("Warning", msg, "Metadata::readMetadata", m.row, path);
        }

        if (!parsed) {
            p.file.close();
            QString msg =  "Unable to parse metadata.";
            G::issueDedup("Warning", msg, "Metadata::readMetadata", m.row, path);
            m.err += msg;
            return false;
        }
    }
    else {  // not open file
        QString msg = "Unable to open file.";
        G::issueDedup("Error", msg, "Metadata::readMetadata", m.row, m.fPath);
        return false;
    }

    return true;

    /* not all files have thumb or small jpg embedded
    if (m.offsetFull == 0 && ext != "jpg" && parsed) {
        QString msg = "No embedded JPG found.";
        G::issue("Error", msg, "Metadata::readMetadata", m.row, m.fPath);
    }

    if (m.lengthFull == 0 && m.lengthThumb > 0) {
        m.offsetFull = m.offsetThumb;
        m.lengthFull = m.lengthThumb;
    }
    //*/
}

bool Metadata::loadImageMetadata(const QFileInfo &fileInfo, int row, int instance,
                                 bool essential, bool nonEssential,
                                 bool isReport, bool isLoadXmp, QString source,
                                 bool isRemote)
{
    QString fPath = fileInfo.filePath();
    m.row = row;
    m.instance = instance;

    if (G::isLogger)
        G::log("Metadata::loadImageMetadata", fPath + "  Source: " + source);

    // check abort
    if (G::stop) {
        QString msg = "Aborted.";
        G::issueDedup("Comment", msg, "Metadata::loadImageMetadata");
        // qDebug() << "Metadata::loadImageMetadata aborted (G::stop)" << fPath;
        return false;
    }
    // if (G::dmEmpty && !isRemote) return false;

    // check instance up-to-date
    if (instance != G::dmInstance && !isRemote) {
        QString msg = "Instance clash.";
        G::issueDedup("Comment", msg, "Metadata::loadImageMetadata", -1, fPath);
        // if (G::isFileLogger) Utilities::log("Metadata::loadImageMetadata Instance clash", msg);
        // qDebug() << "Metadata::loadImageMetadata instance clash" << fPath;
        return false;
    }

    // check if null file
    if (fPath == "") {
        QString msg = "Null file sent from " + source;
        G::issueDedup("Warning", msg, "Metadata::loadImageMetadata", m.row, fPath);
        // if (G::isFileLogger) Utilities::log("Metadata::loadImageMetadata File not exist", fPath);
        // qDebug() << "Metadata::loadImageMetadata null file" << fPath;
        return false;
    }

    if (FileOps::refuseVersionKey(fPath, "Metadata::loadImageMetadata")) return false;

    clearMetadata();
    p.instance = instance;
    m.fPath = fPath;
    m.size = fileInfo.size();

    // check if format with metadata
    QString ext = fileInfo.suffix().toLower();
    m.type = ext;
    m.ext = ext;

    m.video = videoFormats.contains(ext);

    /*  A CLOUD PLACEHOLDER (Utilities/cloudroots.h): listed, but its bytes are still in
        iCloud Drive / OneDrive / Dropbox, and opening it -- below, or in readMetadata --
        would download the whole file and block this thread until it arrived. Every
        metadata reader comes through here, so this one stat keeps them all from doing
        it. The download is the user's choice: opening the image (File/clouddownload.h). */
    if (CloudRoots::isDataless(fPath)) {
        G::issueDedup("Comment", "Not downloaded from the cloud.",
                      "Metadata::loadImageMetadata", m.row, fPath);
        return false;
    }

    if (!hasMetadataFormats.contains(ext)) {
        bool parsedSidecar = false;

        // get date created
        if (ext == "mov") m.createdDate = MOV::createDate(fPath);
        if (ext == "mp4") m.createdDate = MOV::createDate(fPath);
        if (ext == "m4v") m.createdDate = MOV::createDate(fPath);
        if (!m.createdDate.isValid()) {
            // QString createdDate = readExifToolTag(m.fPath, "createdate");
            // m.createdDate = QDateTime::fromString(createdDate, "yyyy:MM:dd hh:mm:ss");
        }
        m.metaStatus = G::MetaLoaded;
        p.file.setFileName(fPath);
        if (p.file.open(QIODevice::ReadOnly)) {
            if (parseSidecar()) {
                parsedSidecar = true;
            }
            p.file.close();
        }
        resolveCreatedDate();
        // qDebug() << "Metadata::loadImageMetadata non-meta file type" << fPath;
        return true;
    }

    // For JPG, readNonEssentialMetadata adds 10-15% time to load
    readEssentialMetadata = essential;
    readNonEssentialMetadata = nonEssential;
    okToReadXmp = isLoadXmp;
    okToReadXmp = true;

    // read metadata
    bool ok = readMetadata(isReport, fPath, source);
    m.metaStatus = ok ? G::MetaLoaded : G::MetaFailed;
    if (!ok) {
        QString msg = "Metadata not loaded.";
        G::issueDedup("Warning", msg, "Metadata::loadImageMetadata", m.row, fPath);
        // if (G::isFileLogger) Utilities::log("Metadata::loadImageMetadata  Metadata not loaded for ", fPath);
        //qDebug() << "Metadata::loadImageMetadata" << t.elapsed() << fPath;
        // qDebug() << "Metadata::loadImageMetadata could not read metadata" << fPath;
        return false;
    }

    QString s = m.model;
    s += "  " + m.focalLength;
    s += "  " + m.exposureTime;
    s += (m.aperture == "") ? "" : " at " + m.aperture;
    s += (m.ISO == "") ? "" : ", ISO " + m.ISO;
    m.shootingInfo = s;
    m.loadMsecPerMp = 0;

    //qDebug() << "Metadata::loadImageMetadata" << t.elapsed() << fPath;
    return m.metaStatus == G::MetaLoaded;
}

// End Metadata
