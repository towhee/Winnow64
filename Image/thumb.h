#ifndef THUMB_H
#define THUMB_H

#include <QObject>
#include <QtWidgets>
#include "Metadata/metadata.h"
#include "Metadata/imagemetadata.h"
#include "Datamodel/datamodel.h"
#include "Cache/framedecoder.h"
#include "ImageFormats/Tiff/tiff.h"

class Thumb : public QObject
{
    Q_OBJECT
public:
    explicit Thumb(DataModel *dm, FrameDecoder *frameDecoder);
    ~Thumb() override;
    void abortProcessing();
    bool loadThumb(QString &fPath, int dmRow, QImage &image,
                   int instance, const ImageMetadata &m, QString src);
    void presetOffset(uint offset, uint length);
    /*  True when the last loadThumb answered with the DEVELOPED thumbnail from the
        sidecar (loadDevThumb), or an unedited raw's default render, rather than the camera's picture. Reader::readIcon must
        never put such an image into ThumbCache, which holds camera thumbnails only. */
    bool lastWasDevThumb = false;
    /*  The last loadThumb needed the whole file from a network share and the user
        stopped the read (File/netfetch.h): Reader paints "Not read" instead of the
        error icon, which would say the file is broken. */
    bool lastNetStopped = false;
    /*  Do thumbnails show the developed picture now? Develop mode always does; Browse
        follows Show Edits. */
    static bool showsDeveloped();
    /*  Can this row's thumbnail be its DEFAULT RENDER? An unedited raw Winnow can
        decode, while thumbnails show the developed picture. rowKey may be a version. */
    static bool canShowDefaultRender(const QString &rowKey, bool hasRecipe);
    /*  The key that render is cached under (DevPreviewCache::KeyOf). */
    static QByteArray defaultRenderKeyOf(const QString &rowKey);
    /*  The icon of that render, upright and ready for the model, or null when there is
        none and the camera's thumbnail is right. It is the picture the loupe shows
        (ImageDecoder::loadDevPreview), so the two agree. Never store it in ThumbCache.
        Off the GUI thread: it may have to decode the preview. */
    static QImage defaultRenderIcon(const QString &rowKey, bool hasRecipe,
                                    qint64 srcSize = -1, qint64 srcMtime = -1);
    /*  The icon for a VERSION row (key = path + "/#v" + id, Utilities/versionkey.h):
        the version's own developed preview when current, else the source file's
        original camera thumbnail. metadata is the caller's (reader-local) Metadata,
        used only to walk the source's header on a thumbnail-cache miss. */
    bool loadVersionThumb(const QString &key, int dmRow, QImage &image, int instance,
                          Metadata *metadata, QString src);

    enum Status {
        None,
        Success,
        Fail,
        Open
    };

signals:
    void videoFrameDecode(QString fPath, int longSide, QString source,
                          int dmRow, int dmInstance);
    /*  By key: a removal can move the row while the thumb decodes (4.4.15). */
    void setValKey(QString key, int col, QVariant value, int instance, QString src,
                   int role = Qt::EditRole);
    void setValSf(int sfRow, int sfCol, QVariant value, int instance, QString src,
                  int role = Qt::EditRole); // not used
    void getFrame(QString fPath);
    /*  The embedded JPEG thumbnail disagreed with the image's shape and was not used
        (Image/stalethumb.h). Emitted on the Reader's thread; MW collects these and
        offers to repair the files (MW::noteStaleEmbeddedThumb). */
    void staleEmbeddedThumb(QString fPath);

private:
    /*  Before a read that needs the WHOLE file: on a network share, read it once under
        File/netfetch.h (progress, at most two at a time, stoppable). False when it was
        stopped, aborted or failed -- the thumbnail cannot be made now. */
    bool netReady(const QString &fPath);
    mutable QMutex mutex;
    QWaitCondition idleCondition;
    void setIdle();
    void setBusy();
    bool abort = false;
    bool idle = true;

    DataModel *dm;
    Metadata *metadata;
    FrameDecoder *frameDecoder;     // shared, owned by MetaRead
    int dmRow;
    QString err;
    QSize thumbMax;
    int instance;
    QFileDevice::Permissions oldPermissions;

    /* fullSize = the IMAGE's dimensions (invalid when only the embedded
       preview was decoded); previewSize = the preview's own. See the .cpp. */
    void setImageDimensions(QString &fPath, QSize fullSize, QSize previewSize, int row);
    /* Cached developed thumbnail from the XMP sidecar. Tried before every other source
       in loadThumb; see Cache/devpreviewcache.h for the system it belongs to. */
    bool loadDevThumb(QString &fPath, QImage &image);
    Status loadFromJpgData(QString &fPath, QImage &image);
    Status loadFromTiff(QString &fPath, QImage &image, int row, const ImageMetadata &m);
    Status loadFromHeic(QString &fPath, QImage &image);
    /* .jxl: preview frame, Exif thumbnail, 1:8 DC or full decode (see the .cpp) */
    Status loadFromJxl(QString &fPath, QImage &image, const ImageMetadata &m);
    Status loadFromImageIO(QString &fPath, QImage &image);
    /* knownFull: the metadata read's dimensions, which win over anything
       QImageReader reports. See the .cpp. */
    Status loadFromEntireFile(QString &fPath, QImage &image, int row,
                              QSize knownFull = QSize());
    void loadFromVideo(QString &fPath, int dmRow);
    void checkOrientation(QImage &image, int orientation, int rotationDegrees);
    /* The color space a thumbnail's decoded pixels are in, or an invalid one when they
       are sRGB already or were converted by the decoder. See the .cpp. */
    QColorSpace sourceColorSpace(const QImage &image, const QString &fPath,
                                 const QString &ext, const ImageMetadata &m) const;
    /* Set by a loader whose platform framework already color-converted the pixels
       (macOS ImageIO draws into a device-RGB context). Reset per loadThumb. */
    bool decodeConverted = false;
    /* Set when a TIFF's icon came from its EMBEDDED thumbnail (IRB JPEG, IFD or SubIFD),
       which writers store in sRGB; the file's profile describes only the main image.
       Reset per loadThumb. */
    bool embeddedThumbSrgb = false;

    // status flags
    bool isPresetOffset = false;
    bool isThumbOffset;
    bool isThumbLength;
    bool isDimensions;
    bool isAspectRatio;
    bool isEmbeddedThumb;

    uint offsetThumb = 0;
    uint lengthThumb = 0;

    bool isDebug;
    int col0Width = 40;
};

#endif // THUMB_H
