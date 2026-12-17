#ifndef IMAGEDECODER_H
#define IMAGEDECODER_H

#include <QtWidgets>
#include <QMutex>
#include <QThread>
#include <QWaitCondition>
#include <atomic>
#include <functional>
#include "Cache/cachedata.h"
#include "Metadata/metadata.h"
#include "Metadata/imagemetadata.h"
#include "Datamodel/datamodel.h"
#include "Utilities/icc.h"
#include "Develop/editparams.h"
#include "Develop/rawrender.h"
#include <optional>
#ifdef Q_OS_WIN
#include "ImageFormats/Heic/heic.h"
#endif

struct WorkingImage;

class ImageDecoder : public QObject
{
    Q_OBJECT
public:
    ImageDecoder(int id, DataModel *dm, Metadata *metadata);
    ~ImageDecoder() override;
    /* progress (when set) is forwarded to the RAW demosaic (in-house/Winnow engine) for
       per-tile status-bar feedback -- used by MW::ensureDevelopWork to show demosaic
       progress on develop-open. Inert for non-raw formats and the Apple engine.
       render: the raw renderer the image's recipe chose (Develop/rawrender.h); null =
       the app-wide default. */
    bool decodeIndependent(QImage &img, Metadata *metadata, ImageMetadata &m,
                           const std::function<void(int, int)> &progress = {},
                           const RawRender::Choice *render = nullptr);

    /* Decode the raw sensor file straight to a pre-develop WorkingImage, uncached (does NOT touch
       WorkingImageCache), for the "Denoise raw" base. m must carry fPath + rawInfo + ISONum.
       denoiseRaw runs the PMRID pre-demosaic denoiser (in-house/Winnow engine only). Returns
       nullptr if the format has no in-house decoder or the decode fails. Thread-safe: consults only
       the supplied m (no DataModel access), so callable from the develop render pool. progress (when
       set) is forwarded to the PMRID denoiser for per-tile status-bar feedback. outClean (when
       non-null AND denoiseRaw) also receives the CLEAN pre-develop base (pre-PMRID) from the same
       decode, so one UnpackCfa yields both bases MW::ensureRawDenoise needs. outDenoiseApplied
       (when non-null) reports whether PMRID actually ran -- false means the returned base equals
       the clean one (no ORT build / no pmrid.onnx / non-Bayer), which the caller must not present
       as a denoise. */
    std::shared_ptr<const WorkingImage> decodeRawWorking(const ImageMetadata &m, bool denoiseRaw,
                                                         const std::function<void(int, int)> &progress = {},
                                                         std::shared_ptr<const WorkingImage> *outClean = nullptr,
                                                         bool *outDenoiseApplied = nullptr);

    /* Serve the cached developed preview for fPath instead of decoding the image file.
       See the implementation for when this is allowed. Returns false on any miss, which
       simply falls through to the normal decode. */
    bool loadDevPreview();
    /* A devPreview smaller than the image it depicts: record the displayed size on it
       (DevPreviewCache::kDisplaySizeText). */
    void tagDevPreviewDisplaySize();
    int cacheSource() const;    // G::CacheSource of the decoded image (thumbnail badge)
    /* The DevPreviewCache key for a row: its recipe's base key (G::DevPreviewKeyColumn)
       with the decoder revision folded in, or, with no recipe, the DEFAULT RENDER key of
       a raw Winnow can demosaic. Empty when the row can have no devPreview. Shared by
       loadDevPreview and the Browse loupe compare (MW::toggleBrowseCompare). */
    static QString devPreviewKeyFor(const QString &baseKey, const QString &rowKey,
                                    const QString &fPath, const QString &ext);

    /*  HARVEST (autoDevPreviews). A cache decode of an unedited slow non-raw (a 16-bit
        TIFF) offers its pixels -- oriented, before colorManage, in the file's own space
        (icc, empty = sRGB) -- so MW can keep them as a devPreview and the next visit is
        a JPEG decode. ms is what the decode took. Called on a DECODER thread; set once
        by MW at startup, before any decoder runs, and never changed. See offerHarvest. */
    using HarvestHook = std::function<void(const QString &rowKey, const QImage &image,
                                           const QByteArray &icc, qint64 ms)>;
    static HarvestHook harvestHook;

    bool isRunning() const;
    void setIdle();
    void setBusy();
    bool isIdle();
    bool isBusy();

    int threadId;
    int sfRow;
    /*  The DATAMODEL row this decode is for, resolved from the proxy snapshot once at
        the top of decode(). Every column the decode reads goes through it (dmVal), never
        through dm->sf: see decode() for the 148k-row stall that access caused. */
    int dmRow = -1;
    QVariant dmVal(int col, int role = Qt::DisplayRole) const;
    std::atomic<int> instance{0};
    QImage image;
    QString fPath;                  // the file decoded (a version's SOURCE)
    QString rowKey;                 // the row key the result is cached under
    QString errMsg;
    qint64 nsToDecode;
    /* Progress sink for the RAW demosaic, set by decodeIndependent and forwarded to
       RawFormat::Decode by load(). Empty for all other decode paths. */
    std::function<void(int, int)> decodeProgress;
    /* Independent decodes only: decode a raw from the SENSOR even when G::useRaw is
       off. G::useRaw follows the operation mode (Preview turns it off), so without this
       an export, devPreview, Embellish export or focus stack run outside Develop got
       the embedded preview. Set by MW::developPixelSource. */
    bool forceSensorDecode = false;
    /* Independent decodes only: cache the display-referred WorkingImage (JPEG/TIFF/HEIC,
       or a raw's embedded preview) even when the recipe is identity. Develop needs it for
       an unedited image, and it must be built HERE, from the file's own pixels before
       colorManage() -- never from a color-managed image-cache copy (InputTransform).
       Set by MW::ensureDevelopWork, MW::ensureWorkingImageNow and developPixelSource. */
    bool buildWork = false;

    enum Status {
        Undefined,
        Success,
        Abort,
        Invalid,
        Failed,
        Video,
        InstanceClash,
        NoDir,
        NoFile,
        BlankFilePath,
        NoMetadata,
        FileOpen,
        NoGeometry,     // transient: no embedded-JPG offset yet; ImageCache defers it
        InCloud,        // a cloud placeholder (Utilities/cloudroots.h): not opened, because
                        // opening downloads it. Terminal until File/clouddownload.h has
                        // fetched it and ImageCache::invalidate clears the row.
        Cancelled       // the user stopped reading it from the network (File/netfetch.h).
                        // Terminal until selecting it again invalidates the row
                        // (MW::updateNetForeground).
    } status;

    QStringList statusText {
        "Undefined",
        "Success",
        "Abort",
        "Invalid",
        "Failed",
        "Video",
        "InstanceClash",
        "NoDir",
        "NoFile",
        "BlankFilePath",
        "NoMetadata",
        "FileOpen",
        "NoGeometry",
        "InCloud",
        "Cancelled"
    };

    enum decoders {
        QtImage,        // use QImage::load or QImage::loadFromData
        QtTiff,         // use QTTIFFHANDLER code with nonQt libtiff
        LibTiff,        // use libtiff and convert to QImage
        TurboJpg,       // use turbojpg to decode jpegs
        MacOS,          // use MacOS to decode heic
        LibHeif,        // use libheif to decode heic
        Rory,           // use my decoder
        Raw,            // full-sensor demosaic via the RawFormat pipeline
        DevPreview      // cached developed preview; no decode of the image file at all
    } decoderToUse;

    QStringList decodersText {
        "QtImage",
        "QtTiff",
        "LibTiff",
        "TurboJpg",
        "MacOS",
        "LibHeif",
        "Rory",
        "Raw",
        "DevPreview"
    };

public slots:
    /*  key: the image ImageCache chose (Documentation 4.4.18). The row is only a hint;
        the decoder never re-resolves it through a newer snapshot. */
    void decode(int sfRow, int instance, QString key = QString());
    void abortProcessing();
    void stop();

signals:
    /* By row key, never sfRow: see DataModel::setValKey. */
    void setValKey(QString key, int col, QVariant value, int instance,
                   QString src = "ImageDecoder", int role = Qt::EditRole);
    // doneStatus / doneSfRow / doneImage / doneFPath snapshot the decoder state at emit time.
    // Qt copies these into the queued event, so the consumer on imageCacheThread sees a
    // stable view even if the decoder has already started the next decode() on its thread.
    void done(int threadId, int doneStatus, int doneSfRow,
              QImage doneImage, QString doneFPath, qint64 doneMsToDecode,
              int doneCacheSource);
    /* Per-tile progress of the in-house RAW demosaic (cache-mode decode). ImageCache
       relays it to MW, which shows a "Demosaic" status-bar row for the current image
       while a Winnow raw decodes with Auto-run denoise off (MW::onDemosaicProgress). */
    void demosaicProgress(int sfRow, QString fPath, int done, int total);

private:
    QAtomicInt running {0}; // 0 = not running, 1 = running

    mutable QMutex mutex;
    void setIdle(bool v);

    bool load();
    /* Read the header for a row whose metadata came from the index. */
    bool ensureDecodeGeometry(int sfRow, ImageMetadata &geo);
    /* The same read for an INDEPENDENT decode, which has no row to read from
       or publish to; fills indMeta in place. */
    bool ensureIndependentGeometry();
    bool quit();
    void decodeUsingQt();
    void rotate();
    void applyDevelop();
    void colorManage();
    QByteArray sourceIcc() const;
    void offerHarvest(qint64 ms);   // see harvestHook
    bool idle = true;
    QAtomicInt abort {0};
    DataModel *dm;
    Metadata *metadata;

    /*
    Independent mode is set by decodeIndependent(). When true, load(), rotate()
    and colorManage() read per-file values (ext, offsets, orientation, icc)
    from indMeta instead of the live DataModel (dm->sf), so a decode can run
    even after the DataModel has moved to a different folder. The normal
    caching path (decode()) leaves this false and is unaffected.
    */
    bool isIndependent = false;
    ImageMetadata indMeta;

    /*  G::operationMode == Develop, G::useRaw and G::previewSource == Developed, read
        once at the start of each decode (captureModeSettings). */
    bool modeDevelop = false;
    bool useRawAtStart = false;
    bool previewDeveloped = false;
    void captureModeSettings();

    /*  Decode geometry read on demand for a row whose metadata came from the
        local index (see ensureDecodeGeometry). A MEMBER rather than a local
        because the decode reads it from two functions -- load() for the segment
        offsets, colorManage() for the ICC profile -- and because the queued
        model writes that publish it for next time have NOT landed by the time
        either of them runs. Reset at the top of every decode. */
    ImageMetadata geoMeta;
    bool haveGeoMeta = false;

    /*
    Per-image develop adjustments. Identity (no edits) by default, so applyDevelop() is a
    no-op until parametric edits are stored per image (datamodel/sidecar, deferred) and set
    here. developApplied guards against a second pass: the RAW path develops internally (in
    linear float, inside RawFormat::Decode), so applyDevelop() must skip those.
    */
    EditParams editParams;
    bool developApplied = false;
    /*  The raw renderer for this decode. Set only by decodeIndependent, whose callers
        know the image's recipe (the Develop image, the exporter, the devPreview
        builder); an ImageCache decode knows no recipe and uses the default -- its
        display image is replaced by the Develop render (or the recipe's devPreview)
        wherever the recipe matters. Resolved per decode: the default can change. */
    std::optional<RawRender::Choice> rawRender;
    RawRender::Choice renderChoice() const {
        return rawRender ? *rawRender : RawRender::defaultChoice();
    }
    /* This decode came out of the devPreview cache rather than out of the image file:
       loadDevPreview() found a cached JPEG of the developed image matching the recipe in
       force. Those pixels are already EXIF-rotated, cropped and developed, in sRGB, so
       decode() must skip rotate() and applyDevelop(), and colorManage() must treat the
       source as sRGB rather than as the raw file's embedded profile. */
    bool loadedFromDevPreview = false;
    // ImageCacheData::CacheItem n;
    unsigned char *buf;
    QString ext;
    QString errImage = ":/images/badImage1.png";
    bool isDebug = false;
    bool isLog   = false;
};

#endif // IMAGEDECODER_H
