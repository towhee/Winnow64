#ifndef METADATA_H
#define METADATA_H

#include <QtWidgets>
#include <QtCore>
//#if QT_VERSION < QT_VERSION_CHECK(6, 0, 0)
//#include <QtXmlPatterns>
//#endif
//#include <iostream>
//#include <iomanip>
//#include "Cache/tshash.h"
#include "Metadata/exif.h"
#include "Metadata/ifd.h"
#include "Metadata/irb.h"
#include "Metadata/iptc.h"
#include "Metadata/gps.h"
#include "Utilities/utilities.h"
#include "Metadata/imagemetadata.h"
#include "Metadata/ExifTool.h"
#include "xmp.h"

// #include "ui_metadatareport.h"

//#ifdef Q_OS_WIN
// rgh remove heic
#include "ImageFormats/Heic/heic.h"
//#endif

#include "ImageFormats/Jpeg/jpeg.h"
#ifdef Q_OS_MAC
#include "ImageFormats/Jpeg/jpeg2.h"
#include "ImageFormats/Jpeg/jpgdecoder.h"
#include "ImageFormats/Jpeg/jpegturbo.h"
#endif
#include "ImageFormats/Canon/canon.h"
#include "ImageFormats/Canon/canoncr3.h"
#include "ImageFormats/Dng/dng.h"
#include "ImageFormats/Fuji/fuji.h"
#include "ImageFormats/Nikon/nikon.h"
#include "ImageFormats/Olympus/olympus.h"
#include "ImageFormats/Panasonic/panasonic.h"
#include "ImageFormats/Sony/sony.h"
#include "ImageFormats/Tiff/tiff.h"
#include "ImageFormats/Png/png.h"

class Metadata : public QObject
{
    Q_OBJECT
public:
    Metadata(QObject *parent = nullptr);
    bool readMetadata(bool report, const QString &path, QString source);
    QString readExifToolTag(QString fPath, QString tag);
//    bool writeXMP(QStringList &paths, const QString tag, const QString tagValue);
    QString diagnostics(QString fPath);
    void reportMetadata();
    void testNewFileFormat(const QString &path);
    bool parseSidecar();
    /* Folds an edited (XMP) capture date into m -- see the definition. */
    void resolveCreatedDate();
    inline QString b(bool x)
    {
        if (x == true)  return "true";
        else return "false";
    }
    inline QString d(QDateTime x){return x.toString("yyyy-MM-dd hh:mm:ss");}

    /* The ImageMetadata class struct has all the fields that are stored in the
       datamodel.  The various file parse routines populate ImageMetadata.
       ie: m.aperture = (a value from the raw file).  The DataModel class adds this
       information from each file to the model.  The ImageMetadata struct is defined
       in imagemetadata.h.
    */
    ImageMetadata m;

    /* The MetadataParameters class struct has the information that is passed from this
       function to the parsing class for the file type: file, buffer, offset, lookup hash,
       report, hdr, xmpString, inclNonEssential.  This condenses all this info so the
       funcion pass param is neater.  The MetadataParameters class struct is defined
       in imagemetadata.h.
    */
    MetadataParameters p;

//    bool thumbUnavailable;                  // no embedded thumb
//    bool imageUnavailable;                  // no embedded preview

    QStringList hasJpg;
    QStringList hasHeic;
    QStringList sidecarFormats;
    QStringList canEmbedThumb;
    QStringList hasMetadataFormats;
    QStringList rotateFormats;
    QStringList embeddedICCFormats;
    QStringList internalXmpFormats;
    QStringList xmpWriteFormats;
    QStringList iccFormats;
    QStringList noMetadataFormats;
    QStringList supportedFormats;
    QStringList videoFormats;
    QStringList earlyNikons;

    QStringList ratings;
    QStringList labels;

/*
    enum tagDataType {
        "uchar",
        "string",
        "ushort",
        "quint32",
        "urational",
        "char",
        "bytes",
        "short",
        "quint32",
        "rational",
        "float4",
        "float8"
    }  */

    // load failure status
    enum LoadStatus {
        Success,
        InstanceClash,
        NullPath,
        DoesNotExist,
        AlreadyOpen,
        ParseFailed
    };
    QStringList loadStatusText {
        "Success",
        "Instance clash",
        "Null file path",
        "File does not exist",
        "File is already open",
        "Metadata parsing failure"
    };

    void clearMetadata();
    bool writeXMP(const QString &imageFileName, QString src = "Undefined");
    /*  Set the keywords writeXMP will emit, on the metadata struct it holds. A setter
        rather than the caller reaching into m, because the ORDER matters and this is
        where it is written down: imMetadata() first (which fills the values AND their
        shadows from the model), this second, writeXMP third, and only then the model. */
    void setKeywords(const QStringList &subject, const QStringList &hierarchical);
    /*  Write ONLY the two keyword properties to fPath's sidecar, leaving every other
        property exactly as the file has it. For images that are NOT loaded -- a retag
        after a rename reaches folders the datamodel has never seen -- where writeXMP
        cannot be used because it works from the single shared ImageMetadata m. Safe off
        the GUI thread for the same reason writeDevelopSidecar is: it touches no shared
        state. */
    bool writeKeywordsToSidecar(const QString &fPath, const QStringList &subject,
                                const QStringList &hierarchical);
    /*  The image's location -- exif:GPSLatitude / exif:GPSLongitude -- into fPath's
        SIDECAR, every other property left as it is (as writeKeywordsToSidecar). Never
        into the image file, whatever "Permit image file modification" says: the Map
        module's drag-to-geotag (MW::geotagRows) writes the library and the sidecar
        only, so the camera's own GPS block is never overwritten. parseSidecar reads it
        back over the file's. */
    bool writeGpsToSidecar(const QString &fPath, double lat, double lon);
    /*  UNDO'S WRITER FOR IMAGES THE DATAMODEL DOES NOT HOLD. Set the given XMP items
        (name -> value; an empty value removes the item) and nothing else, in place, as
        writeKeywordsToSidecar does. With allowEmbed and "Permit image file modification"
        on, an embeddable image takes them into the file (as writeXMP would have);
        otherwise the sidecar, created if need be. Used by Edit > Undo, which may restore
        a rating or a title on an image whose folder is no longer loaded. */
    bool writeItemsToSidecar(const QString &fPath, const QList<QPair<QByteArray,
                             QByteArray>> &items, bool allowEmbed, const QString &src);
    /*  The raw values of the given items in fPath's sidecar; "" for an item it lacks,
        or for every item when there is no sidecar. */
    static QHash<QByteArray, QString> readSidecarItems(const QString &fPath,
                                                       const QList<QByteArray> &items);
    static void writeOrientation(QString fPath, QString orientationNumber);
    /*  The XMP packet INSIDE an image (JPEG/TIFF/PNG/DNG), used by writeXMP and
        writeKeywordsToSidecar when "Permit image file modification" is on. See
        Metadata/xmpembed.h. */
    static bool embedXmp(const QString &fPath, const std::function<void(Xmp &)> &edit,
                         const QString &src, QString *why = nullptr);
    /*  Tell the user that fPath could not take its metadata (why, from embedXmp) and the
        sidecar has it instead. Call once the sidecar IS written. Any thread. */
    static void reportSidecarFallback(const QString &fPath, const QString &why);
    static void markSidecarEmbedded(const QString &fPath);
    static QByteArray xmpNow();         // xmp:ModifyDate for "now"

    /* Per-image Develop edit state (base64 of the EditStack JSON) <-> the XMP sidecar's
       winnow:Develop attribute. Static and self-contained (open the sidecar, one Xmp item), so
       writeDevelopSidecar can run off the GUI thread via QtConcurrent like writeOrientation.
       An empty blob removes nothing here; the dock only writes when the stack is non-identity.
       fPath may be a VERSION key (Utilities/versionkey.h): all three then read or write
       that version's record in winnow:Versions instead (Metadata/versions.h). */
    static void writeDevelopSidecar(QString fPath, QString blob,
                                    QString previewB64 = QString());
    static QString readDevelopSidecar(QString fPath);

    /* The cached 256px develop preview (base64 JPEG) from winnow:DevelopPreview, or ""
       when there is none or its winnow:DevelopPreviewKey does not match the recipe now
       in the sidecar. A mismatch means something outside Winnow rewrote the file, so the
       pixels can no longer be trusted to show the current edit. */
    static QByteArray readDevThumb(QString fPath);

    /* 12-char hash identifying a develop blob, stamped beside the preview so staleness is
       detectable. One definition, used by both the writer and every reader. This is the
       BASE key, the one persisted in G::DevPreviewKeyColumn and the catalog; anything
       that reads or writes a cached preview uses the path overload below. */
    static QString devPreviewKey(const QString &blob);
    /* The key a cached preview of fPath is actually stored under: devPreviewKey(blob)
       through renderKey. fPath may be a version key. */
    static QString devPreviewKey(const QString &blob, const QString &fPath);
    /* A base key (devPreviewKey(blob) or the default-render key) with fPath's sensor-
       decoder revision folded in (ImageFormats/Raw/decoderrevision.h). Revision 0
       returns baseKey unchanged; an 'R' default-render key stays 'R'-prefixed. */
    static QString renderKey(const QString &baseKey, const QString &fPath);
    /*  The develop geometry's effect on the image size, as output/source per axis, for a
        recipe blob and the file's dimensions and EXIF orientation. 1,1 for an empty blob,
        an identity geometry, or one with Transform Preview off (the render bypasses it).
        See ImageMetadata::cropFx. */
    static void developCropFactors(const QString &blob, int width, int height,
                                   int orientation, float &fx, float &fy);
    /* devPreview key for a raw with no recipe (the default render); hashes the renderer,
       not the recipe, plus fPath's decoder revision. See the .cpp. */
    static QString defaultRenderKey(const QString &fPath);
    /* devPreview key for an unedited NON-raw whose preview was harvested from a slow
       loupe decode (DevPreviewPolicy::sourceRenderFormat): 'S'-prefixed, so disjoint
       from the recipe and default-render key spaces. See the .cpp. */
    static QString sourceRenderKey(const QString &fPath);


    QFile file;
    bool okToReadXmp;
    bool readEssentialMetadata;
    bool readNonEssentialMetadata;
    bool foundTifThumb;

    QString nikonLensCode;

    void missingThumbnailWarning();
    QString fileCategory(QString &path, QStringList &paths);

private:
    // Magic-byte sniffing — route by content, not just by extension.
    enum class FileFamily { Unknown, JPEG, TIFF, PNG, ISOBMFF, RAF, GIF, BMP, WEBP, JXL };
    struct SniffResult {
        FileFamily family = FileFamily::Unknown;
        QByteArray isobmffBrand;   // 4 bytes when family == ISOBMFF
    };
    static SniffResult sniffFamily(QFile &file);
    FileFamily extensionFamily(const QString &ext) const;
    QString reconcileExt(const QString &ext, const SniffResult &sniff) const;

    QMutex mutex;
    // Exif
    Exif *exif = nullptr;
    GPS *gps = nullptr;
    IFD *ifd = nullptr;
    IRB *irb = nullptr;
    IPTC *iptc = nullptr;

    // formats
    Jpeg *jpeg = nullptr;
    Canon *canon = nullptr;
    CanonCR3 *canonCR3 = nullptr;
    DNG *dng = nullptr;
    Fuji *fuji = nullptr;
    Nikon *nikon = nullptr;
    Olympus *olympus = nullptr;
    Panasonic *panasonic = nullptr;
    Sony *sony = nullptr;
    Tiff *tiff = nullptr;
    PNG *png = nullptr;
//#ifdef Q_OS_WIN
    // rgh remove heic
    Heic *heic = nullptr;
//#endif

    // hash
    QHash<uint, IFDData> ifdDataHash;
    QHash<uint, IFDData>::iterator ifdIter;
    QHash<quint32, QString> exifHash, ifdHash, gpsHash, segCodeHash,
        nikonMakerHash, sonyMakerHash, fujiMakerHash, canonMakerHash,
        panasonicMakerHash, canonFileInfoHash;
    QHash<QString, quint32> segmentHash;
    QHash<QString, QString> nikonLensHash;
    QHash<int, QString> sonyAFAreaModeHash;
    QHash<int, QString> orientationDescription;
    QHash<int,int> orientationToDegrees;
    QHash<int,int> orientationFromDegrees;

    QString exifToolPath;
    QString reportString;
    quint32 order;

    void initSupportedLabelsRatings();
    void initSupportedFiles();
    void initSegCodeHash();
    void initExifHash();
    void initIfdHash();
    void initOrientationHash();
    void initNikonMakerHash();
    void initCanonMakerHash();
    void initSonyMakerHash();
    void initFujiMakerHash();
    void initPanasonicMakerHash();
    void initNikonLensHash();
    void initSonyAFAreaModeHash();

    quint32 findInFile(QString s, quint32 offset, quint32 range);
    void verifyEmbeddedJpg(quint32 &offset, quint32 &length);
    int getNewOrientation(int orientation, int rotation);

    // a parser's false, kept as true when the image can still be shown (see .cpp)
    bool parseOutcome(const char *format, bool ok);
    bool parseCanon();
    bool parseCanonCR3();
    bool parseDNG();
    bool parseFuji();
    bool parseHEIF();
    bool parseJPG(quint32 startOffset);
    bool parseNikon();
    bool parseOlympus();
    bool parsePanasonic();
    bool parseSony();
    bool parseTIF();
    bool parsePNG();
    bool parseJXL();
//    bool parseSidecar();

signals:
    void updateSidecarStatus(QString fPath);

public slots:
    bool loadImageMetadata(const QFileInfo &fileInfo,
                           int row,
                           int instance,
                           bool essential = true,
                           bool nonEssential = true,
                           bool isReport = false,
                           bool isLoadXmp = false,
                           QString source = "",
                           bool isRemote = false
            );

};

#endif // METADATA_H
