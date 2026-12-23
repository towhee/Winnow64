#include "Develop/Layers/layerassets.h"
#include "Develop/inputtransform.h"
#include "Utilities/versionkey.h"
#include <QBuffer>
#include <QColorSpace>
#include <QCryptographicHash>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QHash>
#include <QImageReader>
#include <QImageWriter>
#include <QMutex>
#include <QSaveFile>
#include <QThreadPool>
#include <QtConcurrent>
#include <QtEndian>
#include <algorithm>
#include <functional>

namespace {

constexpr char kMagic[] = "WLAYERS\n";          // 8 bytes, without the terminator
constexpr quint32 kFormat = 1;
constexpr qint64 kFileHead = 12;
constexpr qint64 kRecordHead = 4 + 8 + 20;
constexpr char kPixels[] = "PNG ";
constexpr char kErase[] = "ERA ";

/* All reads and writes of .wlayers files. One lock for every file: they are few, small
   next to a raw, and a reader holding one open would make Windows refuse the rename that
   finishes a write. */
QRecursiveMutex &FileLock()
{
    static QRecursiveMutex m;
    return m;
}

struct Record {
    QByteArray type;            // 4 bytes
    QString id;
    qint64 offset = 0;          // of the bytes, past the record head
    qint64 length = 0;
};

struct Index {
    quint32 format = kFormat;
    QVector<Record> records;
    bool truncated = false;     // the file ends inside a record
    const Record *find(const QString &id) const
    {
        for (const Record &r : records)
            if (r.id == id) return &r;
        return nullptr;
    }
};

void Say(QString *err, const QString &what)
{
    if (err) *err = what;
}

/* Walks the record heads. False when there is no file (err left alone) or it is not one
   of ours. */
bool ReadIndex(QFile &f, Index &index, QString *err)
{
    if (!f.exists()) return false;
    if (!f.isOpen() && !f.open(QIODevice::ReadOnly)) {
        Say(err, QObject::tr("The layers file could not be opened (%1).")
                     .arg(f.errorString()));
        return false;
    }
    const QByteArray head = f.read(kFileHead);
    if (head.size() != kFileHead || !head.startsWith(QByteArray(kMagic, 8))) {
        Say(err, QObject::tr("The layers file is damaged."));
        return false;
    }
    index.format = qFromBigEndian<quint32>(head.constData() + 8);
    const qint64 size = f.size();
    qint64 pos = kFileHead;
    while (pos < size) {
        if (!f.seek(pos)) { index.truncated = true; break; }
        const QByteArray h = f.read(kRecordHead);
        if (h.size() != kRecordHead) { index.truncated = true; break; }
        const quint64 len = qFromBigEndian<quint64>(h.constData() + 4);
        if (len > quint64(size - pos - kRecordHead)) { index.truncated = true; break; }
        Record r;
        r.type = h.left(4);
        r.id = QString::fromLatin1(h.mid(12, 20).toHex());
        r.offset = pos + kRecordHead;
        r.length = qint64(len);
        index.records.append(r);
        pos = r.offset + r.length;
    }
    return true;
}

/* One asset's bytes, its hash checked. */
QByteArray ReadBytes(const QString &fPath, const QString &id, const char *type,
                     QString *err)
{
    QMutexLocker lk(&FileLock());
    QFile f(LayerAssets::PathFor(fPath));
    if (!f.exists()) {
        Say(err, QObject::tr("The layers file (%1) is missing.")
                     .arg(QFileInfo(f.fileName()).fileName()));
        return QByteArray();
    }
    Index index;
    if (!ReadIndex(f, index, err)) return QByteArray();
    const Record *r = index.find(id);
    if (!r || r->type != QByteArray(type, 4)) {
        Say(err, QObject::tr("The layer's pixels are not in the layers file."));
        return QByteArray();
    }
    QByteArray bytes;
    if (f.seek(r->offset)) bytes = f.read(r->length);
    if (bytes.size() != r->length ||
        QCryptographicHash::hash(bytes, QCryptographicHash::Sha1).toHex()
            != id.toLatin1()) {
        Say(err, QObject::tr("The layer's pixels are damaged."));
        return QByteArray();
    }
    return bytes;
}

bool WriteRecordHead(QIODevice &out, const QByteArray &type, const QString &id, qint64 len)
{
    QByteArray h(kRecordHead, Qt::Uninitialized);
    std::copy(type.constData(), type.constData() + 4, h.data());
    qToBigEndian<quint64>(quint64(len), h.data() + 4);
    const QByteArray sha = QByteArray::fromHex(id.toLatin1());
    std::copy(sha.constData(), sha.constData() + 20, h.data() + 12);
    return out.write(h) == h.size();
}

struct NewRecord {
    QByteArray type;
    QString id;
    QByteArray bytes;
};

/*
    Rewrites the file with the kept records and the new ones. Copied in blocks, so a file
    of large layers is not held in memory. A truncated tail is not carried (there is
    nothing whole in it to carry), nor an asset already in `add`.
*/
bool Rewrite(const QString &path, const std::function<bool(const Record &)> &keep,
             const QVector<NewRecord> &add, QString *err)
{
    QFile old(path);
    Index index;
    const bool have = old.exists();
    if (have) {
        QString why;
        if (!ReadIndex(old, index, &why)) {
            /* Never replace a file that could not be read: another build may read it. */
            Say(err, why);
            return false;
        }
        if (index.format > kFormat) {
            Say(err, QObject::tr("The layers file was written by a newer version of "
                                 "Winnow, so this one cannot change it."));
            return false;
        }
    }
    QSaveFile out(path);
    if (!out.open(QIODevice::WriteOnly)) {
        Say(err, QObject::tr("The folder cannot be written to (%1).")
                     .arg(out.errorString()));
        return false;
    }
    QByteArray head(kMagic, 8);
    head.resize(kFileHead);
    qToBigEndian<quint32>(kFormat, head.data() + 8);
    bool ok = out.write(head) == head.size();
    for (const Record &r : index.records) {
        if (!ok) break;
        if (!keep(r)) continue;
        ok = WriteRecordHead(out, r.type, r.id, r.length) && old.seek(r.offset);
        qint64 left = r.length;
        while (ok && left > 0) {
            const QByteArray block = old.read(qMin<qint64>(left, 4 << 20));
            ok = !block.isEmpty() && out.write(block) == block.size();
            left -= block.size();
        }
    }
    for (const NewRecord &n : add) {
        if (!ok) break;
        ok = WriteRecordHead(out, n.type, n.id, n.bytes.size()) &&
             out.write(n.bytes) == n.bytes.size();
    }
    old.close();                            // before the rename: Windows refuses it open
    if (!ok) {
        const QString why = out.errorString();
        out.cancelWriting();
        out.commit();
        Say(err, QObject::tr("The layers file could not be written (%1).").arg(why));
        return false;
    }
    if (!out.commit()) {
        Say(err, QObject::tr("The layers file could not be written (%1).")
                     .arg(out.errorString()));
        return false;
    }
    return true;
}

QString Add(const QString &fPath, const char *type, const QByteArray &bytes, QString *err)
{
    NewRecord n;
    n.type = QByteArray(type, 4);
    n.bytes = bytes;
    n.id = QString::fromLatin1(
        QCryptographicHash::hash(bytes, QCryptographicHash::Sha1).toHex());
    QMutexLocker lk(&FileLock());
    const QString path = LayerAssets::PathFor(fPath);
    {
        QFile f(path);
        Index index;
        if (ReadIndex(f, index, nullptr) && index.find(n.id)) {
            /* There already -- if it reads back whole. A damaged copy is replaced. */
            f.close();
            if (!ReadBytes(fPath, n.id, type, nullptr).isEmpty()) return n.id;
        }
    }
    const QString id = n.id;
    if (!Rewrite(path, [&id](const Record &r) { return r.id != id; }, {n}, err))
        return QString();
    return id;
}

/* PNG, lossless, at the fast end of zlib: an asset is written while the user waits. */
QByteArray ToPng(const QImage &image)
{
    QByteArray bytes;
    QBuffer buf(&bytes);
    buf.open(QIODevice::WriteOnly);
    QImageWriter w(&buf, "png");
    w.setQuality(85);
    if (!w.write(image)) return QByteArray();
    return bytes;
}

QImage FromPng(const QByteArray &bytes)
{
    QBuffer buf;
    buf.setData(bytes);
    buf.open(QIODevice::ReadOnly);
    QImageReader reader(&buf, "png");
    /* Qt refuses images over 256 MB by default; a 16-bit full frame of a 50 MP photo is
       400 MB, and it is one this program wrote. */
    reader.setAllocationLimit(0);
    return reader.read();
}

/* ---- The decoded cache ---- */

struct Cached {
    QString file;               // PathFor: what Forget drops by
    std::shared_ptr<const PixelLayer::Source> pixels;
    std::shared_ptr<const PixelLayer::EraseMap> erase;
    qint64 bytes = 0;
};

struct Cache {
    QMutex mutex;
    QHash<QString, Cached> items;       // by file + id
    QStringList lru;                    // most recent last
    qint64 total = 0;
    static constexpr qint64 kMaxBytes = 512LL * 1024 * 1024;

    static QString Key(const QString &file, const QString &id) { return file + '\n' + id; }

    Cached get(const QString &key)
    {
        QMutexLocker lk(&mutex);
        const auto it = items.constFind(key);
        if (it == items.constEnd()) return Cached();
        lru.removeOne(key);
        lru.append(key);
        return it.value();
    }
    void put(const QString &key, const Cached &c)
    {
        QMutexLocker lk(&mutex);
        drop(key);
        items.insert(key, c);
        lru.append(key);
        total += c.bytes;
        /* The one just loaded always stays, whatever its size: it is about to draw. */
        while (total > kMaxBytes && lru.size() > 1) drop(lru.first());
    }
    void drop(const QString &key)       // mutex held
    {
        const auto it = items.find(key);
        if (it == items.end()) return;
        total -= it->bytes;
        items.erase(it);
        lru.removeOne(key);
    }
};

Cache &Decoded()
{
    static Cache c;
    return c;
}

} // namespace

QString LayerAssets::PathFor(const QString &fPath)
{
    if (fPath.isEmpty()) return QString();
    return VersionKey::sourceOf(fPath) + QStringLiteral(".wlayers");
}

PixelLayer::Bitmap LayerAssets::ToBitmap(const QImage &image)
{
/*
    Color through InputTransform, the route every non-raw photo takes into Develop, so a
    layer cut from a file matches that file developed in Winnow. In strips: the transform
    works in float, and a full frame of it would be four times the layer.
*/
    PixelLayer::Bitmap out;
    if (image.isNull()) return out;
    const bool deep = image.depth() > 32 || image.format() == QImage::Format_Grayscale16;
    const bool alpha = image.hasAlphaChannel();
    const QImage src = image.convertToFormat(deep ? QImage::Format_RGBA64
                                                  : QImage::Format_RGBA8888);
    if (src.isNull()) return out;
    const QColorSpace cs = image.colorSpace();
    const QByteArray icc = cs.isValid() && cs != QColorSpace(QColorSpace::SRgb)
                               ? cs.iccProfile() : QByteArray();
    out.w = src.width();
    out.h = src.height();
    out.px.resize(size_t(out.w) * size_t(out.h) * 4);

    constexpr int kRows = 256;
    const int strips = (out.h + kRows - 1) / kRows;
    for (int i = 0; i < strips; ++i) {
        const int y0 = i * kRows;
        const int rows = qMin(kRows, out.h - y0);
        /* The same bytes read as opaque: the color under the alpha, not multiplied. */
        const QImage strip(src.constScanLine(y0), out.w, rows, src.bytesPerLine(),
                           deep ? QImage::Format_RGBX64 : QImage::Format_RGBX8888);
        WorkingImage lin;
        if (!InputTransform().FromImage(strip, lin, icc)) return PixelLayer::Bitmap();
        QVector<int> list(rows);
        for (int y = 0; y < rows; ++y) list[y] = y;
        auto convert = [&](const int &y) {
            const float *s = lin.rgb.data() + size_t(y) * out.w * 3;
            const uchar *a8 = src.constScanLine(y0 + y);
            const quint16 *a16 = reinterpret_cast<const quint16 *>(a8);
            quint16 *o = out.px.data() + size_t(y0 + y) * out.w * 4;
            for (int x = 0; x < out.w; ++x, s += 3, o += 4) {
                const quint32 a = !alpha ? 65535u
                                  : deep ? a16[x * 4 + 3] : a8[x * 4 + 3] * 257u;
                o[3] = quint16(a);
                for (int c = 0; c < 3; ++c) {
                    const float v = qMin(1.0f, PixelLayer::encode(s[c]));
                    o[c] = quint16(v * float(a) + 0.5f);
                }
            }
        };
        /* In line when the pool is capped at one, as every other layer loop is: the
           ThreadSanitizer run depends on it (tests/tsan/run_tsan_develop.sh). */
        if (QThreadPool::globalInstance()->maxThreadCount() > 1)
            QtConcurrent::blockingMap(list, convert);
        else
            for (const int &y : std::as_const(list)) convert(y);
    }
    return out;
}

QString LayerAssets::AddPixels(const QString &fPath, const QImage &image, QString *err)
{
    if (fPath.isEmpty() || image.isNull()) {
        Say(err, QObject::tr("There are no pixels to store."));
        return QString();
    }
    const bool deep = image.depth() > 32 || image.format() == QImage::Format_Grayscale16;
    QImage img = image.convertToFormat(deep ? QImage::Format_RGBA64
                                            : QImage::Format_RGBA8888);
    /* An untagged image is sRGB everywhere else in Winnow; say so in the file. */
    if (!image.colorSpace().isValid() ||
        image.colorSpace().colorModel() != QColorSpace::ColorModel::Rgb)
        img.setColorSpace(QColorSpace(QColorSpace::SRgb));
    const QByteArray bytes = ToPng(img);
    if (bytes.isEmpty()) {
        Say(err, QObject::tr("The layer's pixels could not be encoded."));
        return QString();
    }
    return Add(fPath, kPixels, bytes, err);
}

QString LayerAssets::AddErase(const QString &fPath, const PixelLayer::EraseMap &map,
                              QString *err)
{
    if (fPath.isEmpty() || !map.isValid()) {
        Say(err, QObject::tr("There is nothing erased to store."));
        return QString();
    }
    const QImage img(map.a.data(), map.w, map.h, map.w, QImage::Format_Grayscale8);
    const QByteArray bytes = ToPng(img);
    if (bytes.isEmpty()) {
        Say(err, QObject::tr("The eraser could not be encoded."));
        return QString();
    }
    return Add(fPath, kErase, bytes, err);
}

QImage LayerAssets::Image(const QString &fPath, const QString &id, QString *err)
{
    const QByteArray bytes = ReadBytes(fPath, id, kPixels, err);
    if (bytes.isEmpty()) return QImage();
    const QImage img = FromPng(bytes);
    if (img.isNull()) Say(err, QObject::tr("The layer's pixels could not be decoded."));
    return img;
}

std::shared_ptr<const PixelLayer::Source>
LayerAssets::Pixels(const QString &fPath, const QString &id, QString *err)
{
    if (id.isEmpty()) return nullptr;
    const QString file = PathFor(fPath);
    const QString key = Cache::Key(file, id);
    if (auto hit = Decoded().get(key).pixels) return hit;
    const QImage img = Image(fPath, id, err);
    if (img.isNull()) return nullptr;
    PixelLayer::Bitmap bmp = ToBitmap(img);
    if (!bmp.isValid()) {
        Say(err, QObject::tr("The layer's pixels could not be decoded."));
        return nullptr;
    }
    Cached c;
    c.file = file;
    c.pixels = std::make_shared<const PixelLayer::Source>(std::move(bmp));
    c.bytes = c.pixels->bytes();
    Decoded().put(key, c);
    return c.pixels;
}

std::shared_ptr<const PixelLayer::EraseMap>
LayerAssets::Erase(const QString &fPath, const QString &id, QString *err)
{
    if (id.isEmpty()) return nullptr;
    const QString file = PathFor(fPath);
    const QString key = Cache::Key(file, id);
    if (auto hit = Decoded().get(key).erase) return hit;
    const QByteArray bytes = ReadBytes(fPath, id, kErase, err);
    if (bytes.isEmpty()) return nullptr;
    const QImage img = FromPng(bytes).convertToFormat(QImage::Format_Grayscale8);
    if (img.isNull()) {
        Say(err, QObject::tr("The layer's erased area could not be decoded."));
        return nullptr;
    }
    auto map = std::make_shared<PixelLayer::EraseMap>();
    map->w = img.width();
    map->h = img.height();
    map->a.resize(size_t(map->w) * size_t(map->h));
    for (int y = 0; y < map->h; ++y)
        std::copy(img.constScanLine(y), img.constScanLine(y) + map->w,
                  map->a.data() + size_t(y) * map->w);
    Cached c;
    c.file = file;
    c.erase = map;
    c.bytes = qint64(map->a.size());
    Decoded().put(key, c);
    return map;
}

bool LayerAssets::IsLoaded(const QString &fPath, const QString &id)
{
    const Cached c = Decoded().get(Cache::Key(PathFor(fPath), id));
    return c.pixels || c.erase;
}

QSet<QString> LayerAssets::Ids(const QString &fPath, int *damaged)
{
    QMutexLocker lk(&FileLock());
    if (damaged) *damaged = 0;
    QSet<QString> ids;
    QFile f(PathFor(fPath));
    Index index;
    if (!ReadIndex(f, index, nullptr)) {
        if (damaged && f.exists()) *damaged = 1;
        return ids;
    }
    for (const Record &r : index.records) ids.insert(r.id);
    if (damaged && index.truncated) *damaged = 1;
    return ids;
}

bool LayerAssets::CopyTo(const QString &fromPath, const QString &toPath,
                         const QSet<QString> &ids, QString *err)
{
    if (PathFor(fromPath) == PathFor(toPath)) return true;
    QMutexLocker lk(&FileLock());
    QFile f(PathFor(fromPath));
    Index index;
    if (!ReadIndex(f, index, err)) return ids.isEmpty();
    f.close();
    for (const QString &id : ids) {
        const Record *r = index.find(id);
        const QByteArray type = r ? r->type : QByteArray(kPixels, 4);
        const QByteArray bytes = ReadBytes(fromPath, id, type.constData(), err);
        if (bytes.isEmpty() || Add(toPath, type.constData(), bytes, err).isEmpty())
            return false;
    }
    return true;
}

int LayerAssets::Prune(const QString &fPath, const QSet<QString> &keep, QString *err)
{
    QMutexLocker lk(&FileLock());
    const QString path = PathFor(fPath);
    QFile f(path);
    if (!f.exists()) return 0;
    Index index;
    if (!ReadIndex(f, index, err)) return -1;
    f.close();
    /* A type this build does not know is not this build's to judge. */
    auto stays = [&keep](const Record &r) {
        const bool known = r.type == QByteArray(kPixels, 4) ||
                           r.type == QByteArray(kErase, 4);
        return !known || keep.contains(r.id);
    };
    int drop = 0, left = 0;
    for (const Record &r : index.records) stays(r) ? ++left : ++drop;
    if (drop == 0) return 0;
    if (index.format > kFormat) return 0;
    if (left == 0) {
        if (!QFile::remove(path)) {
            Say(err, QObject::tr("The layers file could not be deleted."));
            return -1;
        }
        Forget(fPath);
        return drop;
    }
    if (!Rewrite(path, stays, {}, err)) return -1;
    return drop;
}

void LayerAssets::Forget(const QString &fPath)
{
    const QString file = PathFor(fPath);
    Cache &c = Decoded();
    QMutexLocker lk(&c.mutex);
    const QStringList keys = c.lru;
    for (const QString &k : keys)
        if (c.items.value(k).file == file) c.drop(k);
}

void LayerAssets::ClearCache()
{
    Cache &c = Decoded();
    QMutexLocker lk(&c.mutex);
    c.items.clear();
    c.lru.clear();
    c.total = 0;
}
