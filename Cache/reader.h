#ifndef READER_H
#define READER_H

#include <QtWidgets>
#include <QMutex>
#include <QThread>
#include <QWaitCondition>
#include <atomic>
#include "Metadata/metadata.h"
#include "Metadata/imagemetadata.h"
#include "Datamodel/datamodel.h"
#include "Image/thumb.h"
#include "Cache/imagecache.h"

// #define TIMER    // uncomment for time execution

class Reader : public QObject
{
    Q_OBJECT
public:
    Reader(int id, DataModel *dm, ImageCache *imageCache, FrameDecoder *frameDecoder);
    ~Reader() override;

    QThread *readerThread;  // use if currentThread() not working in stop()
    int threadId = -1;
    std::atomic<int> instance{0};
    qint64 msToRead;
    QString fPath = "";        // races with cross-thread reads from MetaRead;
                                // see notes — not safely atomicizable
    QString errMsg = "";
    std::atomic<int> dmRow{-1};
    Metadata *metadata;
    QPixmap pm;
    bool pending = false;       // protected by mutex
    std::atomic<bool> loadedIcon{false};

    enum Status {
        Ready,
        Success,
        Aborted,
        MetaFailed,
        IconFailed,
        MetaIconFailed
    };
    std::atomic<Status> status{Ready};
    QStringList statusText {
        "Ready",
        "Success",
        "Aborted",
        "MetaFailed",
        "IconFailed",
        "MetaIconFailed"
    };

signals:
    void videoFrameDecode(QString fPath, int longSide, QString source,
                          int dmRow, int dmInstance);
    void tiffMissingThumbDecode(QString fPath, int dmRow, int instance, int offset);
    /*  Row AND key: DataModel trusts the row only while it holds the key (4.4.15). */
    void addToDatamodel(ImageMetadata m, QString key, QString src);
    void setIcon(int dmRow, const QImage &im, int fromInstance, QString src, QString key);
    void setValKey(QString key, int col, QVariant value, int instance, QString src,
                   int role = Qt::EditRole);
    // void setIcon(QModelIndex dmIdx, const QPixmap pm, int fromInstance, QString src);
    void addToImageCache(int row, QString fPath, int instance);
    void done(int threadId, bool isReturning);
    void staleEmbeddedThumb(QString fPath);     // relayed from Thumb

public slots:
    void read(int dmRow, QString filePath, int instance,
              bool needMeta, bool needIcon);
    void signalAbort();   // non-blocking: sets abort flag without waiting
    bool isPending();     // returns whether a read is currently in progress

    // Thread-safe snapshot of fPath. Reader::read() updates fPath under the
    // same mutex; MetaRead reads via this accessor to avoid a cross-thread
    // QString race (QString implicit-shared d-pointer).
    QString fPathSnapshot() const;

private:
    mutable QMutex mutex;
    QWaitCondition pendingCondition;
    void setPending(bool v);
    bool abort = false;
    bool readMetadata();
    /* Fill metadata->m from the local index; false when it cannot. */
    bool readMetadataFromIndex(const QFileInfo &fileInfo);
    void readIcon();
    bool readVersionIcon(QImage &image);
    /*  Why a row has no picture, painted as its icon. InCloud: the file is a cloud
        placeholder (Utilities/cloudroots.h), not downloaded. */
    enum class Placeholder { Offline, Missing, InCloud, Stopped };
    static QImage unreachablePlaceholder(Placeholder kind);
    inline bool instanceOk();
    DataModel *dm;
    ImageMetadata *m;
    ImageCache *imageCache;
    FrameDecoder *frameDecoder;     // shared, owned by MetaRead
    Thumb *thumb;

    /*  Did THIS task read the metadata? It decides whether `m` describes this row or the
        previous one, which readIcon has to know before it can trust anything in it. */
    bool metaReadThisTask = false;

    uint offsetThumb;
    uint lengthThumb;

    /*  THIS TASK'S STAT, OR -1. readMetadata's QFileInfo has been stat'd by the time the
        metadata is read, so readIcon can hand the two values ThumbCache::getImage would
        otherwise have to ask the filesystem for a second time. Reset per task in read():
        an icon-only read has no stat of its own and must leave them at -1, or a row would
        be checked for freshness against the PREVIOUS row's file. */
    qint64 srcSize = -1;
    qint64 srcMtime = -1;

    /*  THE MODEL'S STAMPS for this row (ByteSize, Modified): for a catalog row, the
        CatalogRow's srcSize and srcMtime -- exactly what its thumb row in the index was
        stamped with. Used only when the file is not reachable (an unplugged drive),
        where there is no stat to give ThumbCache and the index is the only source. */
    qint64 rowSrcSize = -1;
    qint64 rowSrcMtime = -1;
    /*  Set per task in read(): the file is not on disk (its drive is unplugged, or it
        was deleted). readIcon then serves the index's thumbnail or a placeholder and
        NEVER opens the file. */
    bool unreachable = false;
    /*  Set per task in read(): the file is a cloud placeholder -- listed, with its size
        and dates, but its bytes are still in iCloud Drive / OneDrive / Dropbox, and
        opening it would download it (Utilities/cloudroots.h). Neither the metadata nor
        the icon is read from the file: the index answers if it can, and otherwise the
        row gets the "In cloud" placeholder. File/clouddownload.h fetches it when the user
        opens it. */
    bool inCloud = false;

    int metaReadCount;
    bool isVideo;
    bool isDebug;
    bool debugLog;
    int col0Width = 40;
    QElapsedTimer t;
    int t1, t2, t3, t4, t5, t6, t7;
};

#endif // READER_H
