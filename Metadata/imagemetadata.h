#ifndef IMAGEMETADATA_H
#define IMAGEMETADATA_H

#include <QtCore>
#include "Main/global.h"
#include "Metadata/rawsensorinfo.h"
#include "Metadata/versions.h"

class ImageMetadata
{
/*
    This structure, of all the fields in metadata, is used to insert a new item
    into the datamodel dm->addMetadataForItem(ImageMetadata m) and to pass metadata
    to other classes such as the image parsing routines.

    The order = order set in datamodel
*/
public:
    int row = 0;                            // datamodel row
    int instance = 0;                       // incremented each time datamodel reloaded for new folder
    QString fPath = "";
    // roles for G::PathColumn in datamodel
    QString toolTipRole = "";
    bool cacheRole = false;
    bool dupHideRawRole = false;

    QString fName = "";
    QDateTime createdDate;
    /*  The capture date as the IMAGE records it (EXIF, MakerNote, QuickTime), before an
        XMP exif:DateTimeOriginal that differs replaces createdDate -- an edit made in the
        Metadata panel (Created*) or in Lightroom. Invalid when the image records none.
        See Metadata/createddate.h and Metadata::resolveCreatedDate. */
    QDateTime _createdDate;
    /*  exif:DateTimeOriginal as the image's own XMP packet or its sidecar has it (the
        sidecar wins). Read-time only: Metadata::resolveCreatedDate folds it in. */
    QDateTime xmpCreatedDate;
    /*  Set by the caller of Metadata::writeXMP when the capture date itself was just
        edited, so it is written even when it now equals _createdDate (the edit put the
        image's own date back, over an earlier edit). Transient. */
    bool createdDateWrite = false;
    QDateTime modifiedDate;
    QString year = "";
    QString day = "";
    bool pick = false;
    bool ingested = false;
    bool video = false;
    bool sidecar = false;
    /* The sidecar holds a non-identity Develop recipe. Set by Metadata::parseSidecar,
       which is already parsing that file, and copied to G::DevelopColumn to drive the
       develop badge in the icon grid. */
    bool developEdited = false;
    /* Hash of the develop recipe the sidecar holds (Metadata::devPreviewKey), or empty
       when there is none. Read in the same sidecar pass as developEdited and copied to
       G::DevPreviewKeyColumn, so a decoder thread can ask the devPreview cache for this
       image's preview without touching DevelopProperties on the GUI thread. */
    QString devPreviewKey = "";
    /*  WHAT THE DEVELOP GEOMETRY DOES TO THE SIZE: output width / oriented source width,
        and the same for height (Metadata::developCropFactors). 1,1 when there is no crop,
        straighten or warp. Held as factors rather than pixels so a later correction of
        the dimensions (the thumb path writes Width/Height too) still gives the right
        cropped size. A row served from the catalog index (fromIndex) carries the
        factors the index stored (schema 30); -1 there means NOT KNOWN (indexed before
        schema 30), and the cropped columns stay blank rather than claim the file's size.
        Read in the same sidecar pass as developEdited; see
        DataModel::setCroppedGeometry. */
    float cropFx = 1.0f, cropFy = 1.0f;
    /* The image's versions (virtual copies) from winnow:Versions, read in the same
       sidecar pass as developEdited: enough to make each version's row, none of the
       recipe or preview bytes. Empty for an image without versions. */
    QList<VersionSummary> versions;
    /* The image's stack from winnow:Stack (Metadata/stacks.h), read in the same sidecar
       pass: the shared id ("" = none) and the position, 0 = the stack's top. Copied to
       G::StackColumn / G::StackPosColumn. */
    QString stackId;
    int stackPos = 0;
    bool metadataReading = false;           // all metadata except thumb
    // Read outcome (all metadata except thumb). See G::MetaStatus.
    int metaStatus = G::MetaNotAttempted;
    bool isEmbeddedThumbMissing = true;
    bool isThumbLoaded = false;             // refers to thumb only

    QStringList err;

    /*  This row's metadata came from the local index rather than from the file,
        so the DECODE GEOMETRY -- segment offsets, lengths, samplesPerPixel, the
        ICC buffer -- is NOT in it. The catalog stores what is displayed and
        searched, not what is needed to decode.

        DataModel::addMetadataForItem leaves the scratch columns unwritten for
        such a row, so they read back as INVALID rather than as zero, and
        ImageDecoder reads the file for them at the point it actually decodes.
        That is the whole trade: the header walk moves from every row at load
        time to only the rows the user opens. */
    bool fromIndex = false;

    bool isSearch = false;
    QString type = "";
    QString ext = "";
    // end of file system info, rest requires pulling metadata from image file
    int size = 0;
    uint permissions = 0;                   // file permissions (QFileDevice::Permissions)
    bool isReadWrite = true;                // Read/Write permission
    int width = 0;                          // width of raw image
    int height = 0;                         // height of raw image
    QString dimensions = "";
    int widthOrigPreview = 0;               // width of the embedded camera preview
    int heightOrigPreview = 0;              // height of the embedded camera preview
    float megapixels = 0;
    int loadMsecPerMp;
    float aspectRatio = 1;
    int orientation = 0;
    quint32 orientationOffset = 0;
    int rotationDegrees = 0;                // additional rotation from edit
    /* Degrees the embedded previews are ALREADY turned (Nikon Capture's Rotation),
       included in orientation; see Metadata/previewturn.h */
    int previewTurn = 0;

    int _orientation = 0;                   // original value
    int _rotationDegrees = 0;               // original value

    QString aperture = "";
    double apertureNum = 0.0;
    QString exposureTime = "";
    double exposureTimeNum = 0.0;
    QString ISO = "";
    int ISONum = 0;
    double exposureCompensationNum = 0.0;
    QString exposureCompensation = "";
    QString make = "";
    QString model = "";
    QString lens = "";
    QString focalLength = "";
    int focalLengthNum = 0;
    /* EXIF FocalLengthIn35mmFilm (0xA405), 0 when absent: the field of view of a body
       LensDb does not know (a phone). Read by JPEG, TIFF, PNG and JXL; not persisted. */
    int focalLength35 = 0;
    QString duration = "";
    QString cameraSN = "";
    QString lensSN = "";
    float focusX = -1;
    float focusY = -1;
    int shutterCount = 0;
    /* The camera's picture style ("Standard", "Vivid", Sony's Creative Look "ST"...) and
       its adaptive tone setting (Sony DRO "Off", "Auto", "Lv3"...), from the MakerNote;
       empty when the parser does not read them. For Camera Match, which fits one look
       per body x style from frames with the adaptive setting off. Not persisted. */
    QString pictureStyle;
    QString adaptiveTone;
    QString gpsCoord;
    QString shootingInfo = "";
    QStringList keywords;
    /* Hierarchical keyword paths from lr:hierarchicalSubject ie "Wildlife|Birds|Heron".
       Parallel to keywords, not a replacement: a file can carry either or both. */
    QStringList keywordPaths;
    /*  THE ORIGINALS, as the file had them, so Metadata::writeXMP can tell an edit from a
        re-read. Every other edited field has a shadow COLUMN in the datamodel beside it;
        keywords deliberately do not -- two more QStringList columns at 250k rows is real
        memory spent to re-derive something the model already holds. DataModel::imMetadata
        sets these from the model's own values instead, and the caller mutates keywords
        AFTERWARDS, which is why the keyword edit path writes the file before the model.
        See Metadata::setKeywords. */
    QStringList _keywords;
    QStringList _keywordPaths;

    QString title = "";
    QString creator = "";
    QString copyright = "";
    QString email = "";
    QString url = "";
    QString rating = "";
    QString label = "";

    QString _title = "";                    // original value
    QString _creator = "";                  // original value
    QString _copyright = "";                // original value
    QString _email = "";                    // original value
    QString _url = "";                      // original value
    QString _rating = "";                   // original value
    QString _label = "";                    // original value

    QByteArray nikonLensCode = nullptr;

    quint32 offsetFull = 0;
    quint32 lengthFull = 0;
    quint32 offsetThumb = 0;
    quint32 lengthThumb = 0;
    // reqd for TIFF
    int thumbFormat = G::ImageFormat::Tif;  // G::ImageFormat::Jpg if in IRB
    int widthThumb = 0;                     // width of thumbnail
    int heightThumb = 0;                    // height of thumbnail
    int samplesPerPixel = 0;

    /* RAW sensor unpack info (CFA strip offset/length, geometry, bit depth, CFA pattern,
       levels). Filled by the vendor parser for raw files so the RAW decode path does not
       have to re-walk the file. Default isRaw == false for non-raw images. */
    RawSensorInfo rawInfo;

    bool isBigEnd = false;
    QList<QVariant> ifdOffsets;             // type must be QVariant to add to datamodel
    quint32 ifd0Offset = 0;
    quint32 xmpSegmentOffset = 0;
    quint32 xmpSegmentLength = 0;
    bool isXmp = false;
    quint32 iccSegmentOffset = 0;
    quint32 iccSegmentLength = 0;
    QByteArray iccBuf;
    int colorSpace = 0;                     // ColorSpaces::Id (Metadata/colorspaces.h)
    QString parseSource;
    QString parseFailure;
    enum Parse {
        Success,
        BadStartToFile,
        MissingEXIF,
        EndianOrderNotFound
    } parseStatus;
    QString searchStr = "";
    bool compare = false;
};
Q_DECLARE_METATYPE(ImageMetadata)

class MetadataParameters
{
/*
    This structure holds the parameters that are passed from Metadata to each of the
    image file parsing classes ie parseSony.
*/
public:
    QString fPath;
    QFile file;
    // int row;
    int instance;
    QBuffer buf;
    quint32 offset;
    QHash<quint32, QString> *hash;
    bool report;
    QTextStream rpt;
    QString hdr;
    QString xmpString;
    QDateTime xmpModifyDate;                // xmp:ModifyDate from embedded XMP (if any)
    bool inclNonEssential;
    QElapsedTimer t;
};
//Q_DECLARE_METATYPE(MetadataParameters)

#endif // IMAGEMETADATA_H
