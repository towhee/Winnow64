#include <QtTest>
#include <QDir>
#include <QFile>
#include <QStandardPaths>
#include <QTemporaryDir>

#include "Utilities/fileops.h"
#include "Cache/cachedb.h"
#include "Cache/devpreviewcache.h"
#include "Metadata/versions.h"
#include "Utilities/versionkey.h"

/*
    FileOps -- the single choke point every image file operation goes through.

    An image in Winnow is the image PLUS its sidecars, and the sidecar holds the entire
    Develop recipe. Before FileOps that pairing was reimplemented four different ways and
    they disagreed; these tests pin the one definition.

    The trash tests point FileOps::setTrashHook at a temp folder; nothing here may reach
    the user's real Trash.
*/
class tst_fileops : public QObject
{
    Q_OBJECT

private slots:
    void initTestCase();
    void cleanupTestCase();
    void init();
    void companionsFindsXmpAndTxt();
    void companionsIsCaseInsensitive();
    void companionsExcludesPairedImages();
    void copyCarriesCompanions();
    void copyRenamesCompanionsToDestinationBase();
    void moveCarriesCompanionsAndPreview();
    void moveReplacesOnlyOnceTheMoveWorks();
    void refusesToWriteInThePreviewCacheFolder();
    void trashFilesCarriesSidecarsNotPairs();
    void trashFilesSortsMissingAndProtected();
    void trashFilesCancelsBetweenChunks();
    void trashedFilesComeBackFromTheTrash();
    void sidecarPathByFormat();
    void legacySidecarReadWhenAlone();
    void legacySidecarBelongsToTheRaw();
    void prepareMovesLegacyWhenAlone();
    void prepareCopiesLegacySharedByFullNameImages();
    void prepareLeavesTheRawsSidecarAlone();
    void companionsSplitARawJpegPair();
    void renameOneOfAGroupTakesOnlyItsOwnSidecar();
    void trashingTheJpegKeepsTheRawsSidecar();
    void moveRenamesFullNameSidecar();
    void versionsTravelWithTheImage();
    void layersFileTravelsWithTheImage();
    void versionKeysAreRefused();
    void folderDeleteClearsPreviewsUnderItOnly();
    void folderMoveCarriesPreviewsUnderItOnly();

private:
    QString p(const QString &name) const;
    void touch(const QString &name, const QByteArray &data = "x") const;

    QTemporaryDir tmp;
    QTemporaryDir cacheTmp;
    QTemporaryDir trashTmp;         // the fake Trash the trash hook moves into
    void useFakeTrash();
};

QString tst_fileops::p(const QString &name) const
{
    return QDir(tmp.path()).absoluteFilePath(name);
}

void tst_fileops::touch(const QString &name, const QByteArray &data) const
{
    QFile f(p(name));
    QVERIFY(f.open(QIODevice::WriteOnly));
    f.write(data);
    f.close();
}

void tst_fileops::initTestCase()
{
    /* init() clears the preview cache before pointing it anywhere; without this that
       resolves to the real AppDataLocation. See tst_devpreview. */
    QStandardPaths::setTestModeEnabled(true);
}

void tst_fileops::useFakeTrash()
{
    QVERIFY(trashTmp.isValid());
    QDir t(trashTmp.path());
    for (const QString &f : t.entryList(QDir::Files | QDir::Hidden)) t.remove(f);
    const QString dir = trashTmp.path();
    FileOps::setTrashHook([dir](const QString &path, QString *inTrash) {
        const QString to = QDir(dir).absoluteFilePath(QFileInfo(path).fileName());
        if (inTrash) *inTrash = to;
        return QFile::rename(path, to);
    });
}

void tst_fileops::cleanupTestCase()
{
    FileOps::setTrashHook({});
    /* Release the index database before QTemporaryDir removes the directory under it. */
    CacheDb::instance().closeThisThread();
}

void tst_fileops::init()
{
    QVERIFY(tmp.isValid());
    QVERIFY(cacheTmp.isValid());

    // start each test from an empty folder
    QDir d(tmp.path());
    for (const QString &f : d.entryList(QDir::Files | QDir::Hidden)) d.remove(f);

    DevPreviewCache &c = DevPreviewCache::instance();
    c.clear();
    c.setCacheDir(cacheTmp.path());
    c.clear();
}

void tst_fileops::companionsFindsXmpAndTxt()
{
/*
    The .txt sidecar is the one the old code kept losing: only two of the four sidecar
    implementations handled it, so a drag-and-drop or an ingest silently left it behind.
*/
    touch("DSC_001.NEF");
    touch("DSC_001.xmp");
    touch("DSC_001.txt");
    touch("DSC_002.xmp");        // belongs to a different image

    QStringList c = FileOps::companions(p("DSC_001.NEF"));
    c.sort();
    QCOMPARE(c.size(), 2);
    QCOMPARE(QFileInfo(c.at(0)).fileName(), QString("DSC_001.txt"));
    QCOMPARE(QFileInfo(c.at(1)).fileName(), QString("DSC_001.xmp"));
}

void tst_fileops::companionsIsCaseInsensitive()
{
/*
    Other applications write .XMP. The old hardcoded "<base>.xmp" probe missed those
    entirely, so the image moved and its ratings and develop recipe did not.
*/
    touch("DSC_010.NEF");
    touch("DSC_010.XMP");

    const QStringList c = FileOps::companions(p("DSC_010.NEF"));
    QCOMPARE(c.size(), 1);
    QCOMPARE(QFileInfo(c.at(0)).fileName(), QString("DSC_010.XMP"));
}

void tst_fileops::companionsExcludesPairedImages()
{
/*
    companions() is deliberately narrower than the rename dialog's basename scan. Rename
    DOES want to take the paired JPG of a raw+jpg pair along; trashing a NEF must NOT
    trash its JPG.
*/
    touch("DSC_020.NEF");
    touch("DSC_020.JPG");
    touch("DSC_020.xmp");

    const QStringList c = FileOps::companions(p("DSC_020.NEF"));
    QCOMPARE(c.size(), 1);
    QCOMPARE(QFileInfo(c.at(0)).fileName(), QString("DSC_020.xmp"));
}

void tst_fileops::copyCarriesCompanions()
{
    QDir(tmp.path()).mkdir("dest");
    touch("DSC_030.NEF", "image");
    touch("DSC_030.xmp", "recipe");

    const QString dst = QDir(tmp.path()).absoluteFilePath("dest/DSC_030.NEF");
    QVERIFY(FileOps::copyFile(p("DSC_030.NEF"), dst));

    QVERIFY(QFile::exists(dst));
    QVERIFY(QFile::exists(QDir(tmp.path()).absoluteFilePath("dest/DSC_030.xmp")));
    QVERIFY(QFile::exists(p("DSC_030.NEF")));       // a copy leaves the source alone
    QVERIFY(QFile::exists(p("DSC_030.xmp")));
}

void tst_fileops::copyRenamesCompanionsToDestinationBase()
{
/*
    Ingest renames images to a token template as it copies; the sidecar has to follow the
    NEW base name or it is orphaned at the destination.
*/
    QDir(tmp.path()).mkdir("dest");
    touch("DSC_040.NEF", "image");
    touch("DSC_040.xmp", "recipe");

    const QString dst = QDir(tmp.path()).absoluteFilePath("dest/2026-08-24_0001.NEF");
    QVERIFY(FileOps::copyFile(p("DSC_040.NEF"), dst));

    QVERIFY(QFile::exists(dst));
    const QString movedSidecar =
        QDir(tmp.path()).absoluteFilePath("dest/2026-08-24_0001.xmp");
    QVERIFY(QFile::exists(movedSidecar));

    QFile f(movedSidecar);
    QVERIFY(f.open(QIODevice::ReadOnly));
    QCOMPARE(f.readAll(), QByteArray("recipe"));
}

void tst_fileops::moveCarriesCompanionsAndPreview()
{
/*
    The end-to-end promise: move an edited image and it keeps its edits (sidecar) AND its
    cached develop preview (index entry), with nothing left behind.
*/
    QDir(tmp.path()).mkdir("dest");
    touch("DSC_050.NEF", "image");
    touch("DSC_050.xmp", "recipe");

    DevPreviewCache &c = DevPreviewCache::instance();
    const QByteArray payload(1024, 'p');
    c.put(p("DSC_050.NEF"), "recipe1", payload);

    const QString dst = QDir(tmp.path()).absoluteFilePath("dest/DSC_050.NEF");
    QVERIFY(FileOps::moveFile(p("DSC_050.NEF"), dst));

    QVERIFY(QFile::exists(dst));
    QVERIFY(QFile::exists(QDir(tmp.path()).absoluteFilePath("dest/DSC_050.xmp")));
    QVERIFY(!QFile::exists(p("DSC_050.NEF")));      // a move leaves nothing behind
    QVERIFY(!QFile::exists(p("DSC_050.xmp")));

    QCOMPARE(c.get(dst, "recipe1"), payload);
    QVERIFY(c.get(p("DSC_050.NEF"), "recipe1").isEmpty());
}

void tst_fileops::moveReplacesOnlyOnceTheMoveWorks()
{
/*
    A file already at the destination is replaced, and its sidecar with it, with nothing
    left beside them. A move that cannot happen (the source is gone) leaves the file it
    would have replaced exactly as it was -- it used to be deleted first.
*/
    QDir(tmp.path()).mkdir("dest");
    const QDir dest(QDir(tmp.path()).absoluteFilePath("dest"));
    const QString dst = dest.absoluteFilePath("DSC_070.NEF");
    const auto contents = [](const QString &path) {
        QFile f(path);
        return f.open(QIODevice::ReadOnly) ? f.readAll() : QByteArray();
    };

    touch("DSC_070.NEF", "new");
    touch("DSC_070.xmp", "new recipe");
    {
        QFile f(dst);
        QVERIFY(f.open(QIODevice::WriteOnly));
        f.write("old");
    }
    {
        QFile f(dest.absoluteFilePath("DSC_070.xmp"));
        QVERIFY(f.open(QIODevice::WriteOnly));
        f.write("old recipe");
    }
    QVERIFY(FileOps::moveFile(p("DSC_070.NEF"), dst));
    QCOMPARE(contents(dst), QByteArray("new"));
    QCOMPARE(contents(dest.absoluteFilePath("DSC_070.xmp")), QByteArray("new recipe"));
    QVERIFY(!QFile::exists(p("DSC_070.NEF")));
    QCOMPARE(dest.entryList({"*.winnow-replaced*"}, QDir::Files).size(), 0);

    // the source is gone now: this move fails, and the file at dst survives it
    QVERIFY(!FileOps::moveFile(p("DSC_070.NEF"), dst));
    QCOMPARE(contents(dst), QByteArray("new"));
    QCOMPARE(dest.entryList({"*.winnow-replaced*"}, QDir::Files).size(), 0);
}

void tst_fileops::refusesToWriteInThePreviewCacheFolder()
{
/*
    The preview cache folder is browsable, so the user can select it and reach every file
    operation from there. Its files are named by an id only the cache index can attribute
    to an image, and the cache DELETES any file its index does not name -- so a move out
    of it detaches a preview from its image, and a copy into it is dropped at the next
    launch along with any sidecar written beside it. Every operation refuses on either
    side of the path, and refusing means changing nothing on disk.
*/
    const QDir cache(cacheTmp.path());
    const QString cached = cache.absoluteFilePath("0000001.jpg");
    QFile f(cached);
    QVERIFY(f.open(QIODevice::WriteOnly));
    f.write("preview");
    f.close();

    touch("DSC_060.NEF");

    // out of the cache
    QVERIFY(!FileOps::moveFile(cached, p("stolen.jpg")));
    QVERIFY(QFile::exists(cached));
    QVERIFY(!QFile::exists(p("stolen.jpg")));

    // into the cache
    const QString intruder = cache.absoluteFilePath("DSC_060.NEF");
    QVERIFY(!FileOps::copyFile(p("DSC_060.NEF"), intruder));
    QVERIFY(!QFile::exists(intruder));
    QVERIFY(!FileOps::moveFile(p("DSC_060.NEF"), intruder));
    QVERIFY(!QFile::exists(intruder));
    QVERIFY(QFile::exists(p("DSC_060.NEF")));

    // and the cache file is not trashed (the one trashFile case safe to run: it refuses)
    QVERIFY(!FileOps::trashFile(cached));
    QVERIFY(QFile::exists(cached));
}

void tst_fileops::trashFilesCarriesSidecarsNotPairs()
{
/*
    The batch path indexes each folder's sidecars once instead of listing the folder per
    image. It must still find mixed-case sidecars, and it must still leave a raw+jpg
    pair's JPG alone. 250 images spans three chunks.
*/
    useFakeTrash();
    QStringList paths;
    for (int i = 0; i < 250; ++i) {
        const QString base = QString("IMG_%1").arg(i, 4, 10, QChar('0'));
        touch(base + ".NEF");
        touch(base + (i % 2 ? ".XMP" : ".xmp"));
        if (i % 10 == 0) touch(base + ".txt");
        paths << p(base + ".NEF");
    }
    touch("IMG_0000.JPG");      // the pair of IMG_0000.NEF: must survive

    int calls = 0;
    const FileOps::TrashResult r = FileOps::trashFiles(paths, [&](int) { ++calls; return true; });

    QCOMPARE(r.trashed.size(), 250);
    QVERIFY(r.failed.isEmpty());
    QVERIFY(r.missing.isEmpty());
    QVERIFY(!r.cancelled);
    QCOMPARE(calls, 3);
    const QStringList left = QDir(tmp.path()).entryList(QDir::Files | QDir::Hidden);
    QCOMPARE(left, QStringList{"IMG_0000.JPG"});
    QCOMPARE(QDir(trashTmp.path()).entryList(QDir::Files).size(), 250 + 250 + 25);
}

void tst_fileops::trashFilesSortsMissingAndProtected()
{
    useFakeTrash();
    touch("DSC_070.NEF");
    const QString cached = QDir(cacheTmp.path()).absoluteFilePath("0000002.jpg");
    QFile f(cached);
    QVERIFY(f.open(QIODevice::WriteOnly));
    f.write("preview");
    f.close();

    const FileOps::TrashResult r =
        FileOps::trashFiles({p("DSC_070.NEF"), p("gone.NEF"), cached});

    QCOMPARE(r.trashed, QStringList{p("DSC_070.NEF")});
    QCOMPARE(r.missing, QStringList{p("gone.NEF")});
    QCOMPARE(r.failed, QStringList{cached});
    QVERIFY(QFile::exists(cached));
}

void tst_fileops::trashFilesCancelsBetweenChunks()
{
/*
    Cancel stops between chunks, and the result names exactly what went -- MW removes
    those rows, so the model must match the disk.
*/
    useFakeTrash();
    QStringList paths;
    for (int i = 0; i < 350; ++i) {
        const QString name = QString("C_%1.JPG").arg(i, 4, 10, QChar('0'));
        touch(name);
        paths << p(name);
    }

    const FileOps::TrashResult r =
        FileOps::trashFiles(paths, [](int done) { return done < 200; });

    QVERIFY(r.cancelled);
    QCOMPARE(r.trashed.size(), 200);
    QCOMPARE(r.trashed, paths.mid(0, 200));
    for (const QString &t : r.trashed) QVERIFY(!QFile::exists(t));
    for (const QString &k : paths.mid(200)) QVERIFY(QFile::exists(k));
}

/* ---------------------------------------------------------------------------------
   Sidecar naming. Each test works in its own subfolder: FileOps caches a folder's
   listing keyed on the folder's mtime, and a fresh folder cannot be served a listing
   from the test before.
   --------------------------------------------------------------------------------- */

namespace {
QString sub(const QTemporaryDir &tmp, const QString &name)
{
    QDir(tmp.path()).mkpath(name);
    return QDir(tmp.path()).absoluteFilePath(name);
}
void put(const QString &dir, const QString &name, const QByteArray &data = "x")
{
    QFile f(QDir(dir).absoluteFilePath(name));
    QVERIFY(f.open(QIODevice::WriteOnly));
    f.write(data);
}
QByteArray read(const QString &path)
{
    QFile f(path);
    return f.open(QIODevice::ReadOnly) ? f.readAll() : QByteArray();
}
QStringList names(const QStringList &paths)
{
    QStringList n;
    for (const QString &p : paths) n << QFileInfo(p).fileName();
    n.sort();
    return n;
}
}  // namespace

void tst_fileops::sidecarPathByFormat()
{
/*
    Lightroom writes XMP INTO JPEG/TIFF/PNG/DNG and ignores a sidecar beside them, so
    those get Winnow's own full-name sidecar; raw and HEIC keep Lightroom's name.
*/
    const QString d = sub(tmp, "naming");
    auto sc = [&](const QString &n) {
        return QFileInfo(FileOps::sidecarPath(QDir(d).absoluteFilePath(n))).fileName();
    };
    QCOMPARE(sc("IMG_1.NEF"), QString("IMG_1.xmp"));
    QCOMPARE(sc("IMG_1.HEIC"), QString("IMG_1.xmp"));
    QCOMPARE(sc("IMG_1.JPG"), QString("IMG_1.JPG.xmp"));
    QCOMPARE(sc("IMG_1.tif"), QString("IMG_1.tif.xmp"));
    QCOMPARE(sc("IMG_1.png"), QString("IMG_1.png.xmp"));
    QCOMPARE(sc("IMG_1.dng"), QString("IMG_1.dng.xmp"));
    QCOMPARE(sc("a.b.NEF"), QString("a.b.xmp"));        // Lightroom's rule: last dot
}

void tst_fileops::legacySidecarReadWhenAlone()
{
/*
    Winnow used to write IMG_1.xmp for a JPEG. With no other file claiming the name that
    is still the JPEG's, so the edits it holds keep showing.
*/
    const QString d = sub(tmp, "legacyAlone");
    put(d, "IMG_1.JPG");
    put(d, "IMG_1.xmp", "old");
    const QString jpg = QDir(d).absoluteFilePath("IMG_1.JPG");
    QCOMPARE(QFileInfo(FileOps::existingSidecar(jpg)).fileName(), QString("IMG_1.xmp"));

    // once the full-name one exists it wins
    put(d, "IMG_1.JPG.xmp", "new");
    QCOMPARE(QFileInfo(FileOps::existingSidecar(jpg)).fileName(), QString("IMG_1.JPG.xmp"));
}

void tst_fileops::legacySidecarBelongsToTheRaw()
{
/*
    In a raw+JPEG pair IMG_1.xmp is the raw's Lightroom sidecar. The JPEG must not read
    it -- that was the defect: the raw's keywords and rating showing on the JPEG.
*/
    const QString d = sub(tmp, "legacyRaw");
    put(d, "IMG_1.NEF");
    put(d, "IMG_1.JPG");
    put(d, "IMG_1.xmp");
    QVERIFY(FileOps::existingSidecar(QDir(d).absoluteFilePath("IMG_1.JPG")).isEmpty());
    QCOMPARE(QFileInfo(FileOps::existingSidecar(QDir(d).absoluteFilePath("IMG_1.NEF")))
                 .fileName(), QString("IMG_1.xmp"));
}

void tst_fileops::prepareMovesLegacyWhenAlone()
{
    const QString d = sub(tmp, "prepareAlone");
    put(d, "IMG_1.JPG");
    put(d, "IMG_1.xmp", "recipe");
    const QString path = FileOps::prepareSidecarForWrite(QDir(d).absoluteFilePath("IMG_1.JPG"));
    QCOMPARE(QFileInfo(path).fileName(), QString("IMG_1.JPG.xmp"));
    QCOMPARE(read(path), QByteArray("recipe"));
    QVERIFY(!QFile::exists(QDir(d).absoluteFilePath("IMG_1.xmp")));
}

void tst_fileops::prepareCopiesLegacySharedByFullNameImages()
{
/*
    A DNG+JPG pair both read the old IMG_1.xmp (neither is a raw owner). Moving it to
    the JPEG's name would strip the DNG's edits, so the first writer copies.
*/
    const QString d = sub(tmp, "prepareShared");
    put(d, "IMG_1.DNG");
    put(d, "IMG_1.JPG");
    put(d, "IMG_1.xmp", "recipe");
    const QString path = FileOps::prepareSidecarForWrite(QDir(d).absoluteFilePath("IMG_1.JPG"));
    QCOMPARE(read(path), QByteArray("recipe"));
    QCOMPARE(read(QDir(d).absoluteFilePath("IMG_1.xmp")), QByteArray("recipe"));
}

void tst_fileops::prepareLeavesTheRawsSidecarAlone()
{
    const QString d = sub(tmp, "prepareRaw");
    put(d, "IMG_1.NEF");
    put(d, "IMG_1.JPG");
    put(d, "IMG_1.xmp", "lightroom");
    const QString path = FileOps::prepareSidecarForWrite(QDir(d).absoluteFilePath("IMG_1.JPG"));
    QCOMPARE(QFileInfo(path).fileName(), QString("IMG_1.JPG.xmp"));
    QVERIFY(!QFile::exists(path));              // nothing carried: a fresh document
    QCOMPARE(read(QDir(d).absoluteFilePath("IMG_1.xmp")), QByteArray("lightroom"));
}

void tst_fileops::companionsSplitARawJpegPair()
{
    const QString d = sub(tmp, "pairCompanions");
    put(d, "IMG_1.NEF");
    put(d, "IMG_1.JPG");
    put(d, "IMG_1.xmp");
    put(d, "IMG_1.JPG.xmp");
    QCOMPARE(names(FileOps::companions(QDir(d).absoluteFilePath("IMG_1.NEF"))),
             QStringList{"IMG_1.xmp"});
    QCOMPARE(names(FileOps::companions(QDir(d).absoluteFilePath("IMG_1.JPG"))),
             QStringList{"IMG_1.JPG.xmp"});
}

void tst_fileops::renameOneOfAGroupTakesOnlyItsOwnSidecar()
{
/*
    The rename dialog's "Only rename the selected file" renames an image with
    companions() and companionDest(). In a raw+JPEG+TIFF group the TIFF takes its
    full-name sidecar and nothing else: x.xmp is the raw's. This is the example in
    Docs/renamehelp.html.
*/
    const QString d = sub(tmp, "renameOne");
    for (const char *n : {"x.arw", "x.jpg", "x.tif", "x.xmp", "x.tif.xmp"}) put(d, n);
    const QString tif = QDir(d).absoluteFilePath("x.tif");
    const QStringList comps = FileOps::companions(tif);
    QCOMPARE(names(comps), QStringList{"x.tif.xmp"});
    QCOMPARE(QFileInfo(FileOps::companionDest(comps.first(), tif,
                                              QDir(d).absoluteFilePath("y.tif")))
                 .fileName(), QString("y.tif.xmp"));
    QCOMPARE(names(FileOps::companions(QDir(d).absoluteFilePath("x.arw"))),
             QStringList{"x.xmp"});
}

void tst_fileops::trashingTheJpegKeepsTheRawsSidecar()
{
/*
    Before full-name sidecars, trashing the JPEG of a pair trashed IMG_1.xmp with it --
    the NEF's Lightroom edits.
*/
    useFakeTrash();
    const QString d = sub(tmp, "pairTrash");
    put(d, "IMG_1.NEF");
    put(d, "IMG_1.JPG");
    put(d, "IMG_1.xmp");
    put(d, "IMG_1.JPG.xmp");
    const auto r = FileOps::trashFiles({QDir(d).absoluteFilePath("IMG_1.JPG")});
    QCOMPARE(r.trashed.size(), 1);
    QCOMPARE(QDir(d).entryList(QDir::Files, QDir::Name),
             (QStringList{"IMG_1.NEF", "IMG_1.xmp"}));
}

void tst_fileops::moveRenamesFullNameSidecar()
{
/*
    A renaming move must keep a full-name sidecar full-name; DSC_1.xmp would be the name
    of a raw beside it.
*/
    const QString d = sub(tmp, "moveFull");
    QDir(d).mkdir("dest");
    put(d, "DSC_1.JPG", "image");
    put(d, "DSC_1.JPG.xmp", "recipe");
    const QString dst = QDir(d).absoluteFilePath("dest/Sunset.JPG");
    QVERIFY(FileOps::moveFile(QDir(d).absoluteFilePath("DSC_1.JPG"), dst));
    QCOMPARE(read(QDir(d).absoluteFilePath("dest/Sunset.JPG.xmp")), QByteArray("recipe"));
    QVERIFY(!QFile::exists(QDir(d).absoluteFilePath("dest/Sunset.xmp")));
}

/* An image's pixel layers (IMG_1.NEF.wlayers) exist nowhere else. Named for the whole
   file name even for a raw, unlike its .xmp, so a raw and its JPEG each keep their own. */
void tst_fileops::layersFileTravelsWithTheImage()
{
    QDir(tmp.path()).mkdir("dest");
    touch("DSC_050.NEF", "image");
    touch("DSC_050.JPG", "image");
    touch("DSC_050.xmp", "recipe");
    touch("DSC_050.NEF.wlayers", "raw layers");
    touch("DSC_050.JPG.wlayers", "jpeg layers");
    QCOMPARE(FileOps::companions(p("DSC_050.JPG")), QStringList{p("DSC_050.JPG.wlayers")});

    const QString copied = QDir(tmp.path()).absoluteFilePath("dest/Dawn.NEF");
    QVERIFY(FileOps::copyFile(p("DSC_050.NEF"), copied));
    QVERIFY(QFile::exists(copied + ".wlayers"));
    QVERIFY(QFile::exists(QDir(tmp.path()).absoluteFilePath("dest/Dawn.xmp")));
    QVERIFY(!QFile::exists(QDir(tmp.path()).absoluteFilePath("dest/Dawn.JPG.wlayers")));

    const QString moved = QDir(tmp.path()).absoluteFilePath("dest/Dusk.JPG");
    QVERIFY(FileOps::moveFile(p("DSC_050.JPG"), moved));
    QVERIFY(QFile::exists(moved + ".wlayers"));
    QVERIFY(!QFile::exists(p("DSC_050.JPG.wlayers")));
    QVERIFY(QFile::exists(p("DSC_050.NEF.wlayers")));       // the raw's, left alone
}

void tst_fileops::versionsTravelWithTheImage()
{
/*
    Versions live in the sidecar (winnow:Versions, Metadata/versions.h), so every
    operation that carries the sidecar carries them -- including a rename to a new
    base name, and a full-name sidecar (JPEG) as well as a base-name one (raw).
*/
    QDir(tmp.path()).mkdir("dest");
    touch("DSC_040.NEF", "image");
    touch("DSC_041.JPG", "image");
    for (const QString &img : {p("DSC_040.NEF"), p("DSC_041.JPG")}) {
        QVERIFY(Versions::update(img, [](VersionSet &set) {
            ImageVersion v;
            v.name = "B&W";
            v.develop = "RECIPE";
            set.add(v);
        }));
    }
    QVERIFY(QFile::exists(p("DSC_040.xmp")));
    QVERIFY(QFile::exists(p("DSC_041.JPG.xmp")));

    // copy
    const QString copied = QDir(tmp.path()).absoluteFilePath("dest/DSC_040.NEF");
    QVERIFY(FileOps::copyFile(p("DSC_040.NEF"), copied));
    QCOMPARE(Versions::readRecipe(copied, 1), QString("RECIPE"));
    QCOMPARE(Versions::readRecipe(p("DSC_040.NEF"), 1), QString("RECIPE"));

    // move to a new base name
    const QString moved = QDir(tmp.path()).absoluteFilePath("dest/Sunset.JPG");
    QVERIFY(FileOps::moveFile(p("DSC_041.JPG"), moved));
    QVERIFY(QFile::exists(moved + ".xmp"));
    QCOMPARE(Versions::read(moved).versions.first().name, QString("B&W"));

    // trash takes the sidecar, and the versions with it
    useFakeTrash();
    const FileOps::TrashResult r = FileOps::trashFiles({p("DSC_040.NEF")});
    QCOMPARE(r.trashed.size(), 1);
    QVERIFY(!QFile::exists(p("DSC_040.xmp")));
    QVERIFY(QFile::exists(QDir(trashTmp.path()).absoluteFilePath("DSC_040.xmp")));
}

void tst_fileops::versionKeysAreRefused()
{
/*
    A version row's key (path + "/#v" + id) is not a file. Every entry point refuses it
    rather than acting on the master -- trashing a VERSION must never trash the image.
*/
    touch("DSC_050.NEF", "image");
    touch("DSC_050.xmp", "recipe");
    const QString key = VersionKey::make(p("DSC_050.NEF"), 1);

    QVERIFY(FileOps::sidecarPath(key).isEmpty());
    QVERIFY(FileOps::existingSidecar(key).isEmpty());
    QVERIFY(FileOps::companions(key).isEmpty());
    QVERIFY(!FileOps::copyFile(key, p("copy.NEF")));
    QVERIFY(!FileOps::moveFile(key, p("moved.NEF")));
    useFakeTrash();
    const FileOps::TrashResult r = FileOps::trashFiles({key});
    QCOMPARE(r.failed, QStringList{key});
    QVERIFY(r.trashed.isEmpty());
    QVERIFY(QFile::exists(p("DSC_050.NEF")));
    QVERIFY(QFile::exists(p("DSC_050.xmp")));
}

void tst_fileops::folderDeleteClearsPreviewsUnderItOnly()
{
/*
    FileOps::onFolderDeleted forgets by PATH-KEY PREFIX, and the trailing separator is
    the whole point: deleting "a" must take "a/sub" with it and leave "a raw" alone --
    a plain startsWith would wipe the sibling's previews too.
*/
    QDir d(tmp.path());
    QVERIFY(d.mkpath("a/sub"));
    QVERIFY(d.mkpath("a raw"));
    const QString inA   = d.absoluteFilePath("a/IMG_1.NEF");
    const QString inSub = d.absoluteFilePath("a/sub/IMG_2.NEF");
    const QString other = d.absoluteFilePath("a raw/IMG_3.NEF");

    DevPreviewCache &c = DevPreviewCache::instance();
    const QByteArray payload(1024, 'p');
    c.put(inA, "r", payload);
    c.put(inSub, "r", payload);
    c.put(other, "r", payload);

    FileOps::onFolderDeleted(d.absoluteFilePath("a"));

    QVERIFY(c.get(inA, "r").isEmpty());
    QVERIFY(c.get(inSub, "r").isEmpty());
    QCOMPARE(c.get(other, "r"), payload);

    // init() clears files only, so take the folders away here
    QDir(d.absoluteFilePath("a")).removeRecursively();
    QDir(d.absoluteFilePath("a raw")).removeRecursively();
}

void tst_fileops::folderMoveCarriesPreviewsUnderItOnly()
{
/*
    FileOps::onFolderMoved re-keys by PATH-KEY PREFIX, carrying the tail of each key:
    an image in the folder, one in a subfolder and a VERSION of the first all answer
    at the new path and not at the old one, and the sibling "b raw" -- which a plain
    startsWith would have caught -- is left where it was.
*/
    QDir d(tmp.path());
    QVERIFY(d.mkpath("b/sub"));
    QVERIFY(d.mkpath("b raw"));
    const QString from  = d.absoluteFilePath("b");
    const QString to    = d.absoluteFilePath("renamed");
    const QString inB   = d.absoluteFilePath("b/IMG_1.NEF");
    const QString inSub = d.absoluteFilePath("b/sub/IMG_2.NEF");
    const QString other = d.absoluteFilePath("b raw/IMG_3.NEF");
    const QString ver   = VersionKey::make(inB, 1);

    DevPreviewCache &c = DevPreviewCache::instance();
    const QByteArray payload(1024, 'm');
    c.put(inB, "r", payload);
    c.put(inSub, "r", payload);
    c.put(other, "r", payload);
    c.put(ver, "r", payload);

    FileOps::onFolderMoved(from, to);

    QVERIFY(c.get(inB, "r").isEmpty());
    QVERIFY(c.get(inSub, "r").isEmpty());
    QVERIFY(c.get(ver, "r").isEmpty());
    QCOMPARE(c.get(to + "/IMG_1.NEF", "r"), payload);
    QCOMPARE(c.get(to + "/sub/IMG_2.NEF", "r"), payload);
    QCOMPARE(c.get(VersionKey::make(to + "/IMG_1.NEF", 1), "r"), payload);
    QCOMPARE(c.get(other, "r"), payload);

    QDir(from).removeRecursively();
    QDir(d.absoluteFilePath("b raw")).removeRecursively();
}

void tst_fileops::trashedFilesComeBackFromTheTrash()
{
/*
    EDIT > UNDO OF A DELETE (MW::restoreTrashed): trashFiles reports where the image
    and each sidecar went, and restoreFromTrash puts each back -- and refuses, without
    touching anything, when the name has been taken since or the trash no longer holds
    the file.
*/
    useFakeTrash();
    touch("UNDO_1.NEF", "raw");
    touch("UNDO_1.xmp", "side");
    const FileOps::TrashResult r = FileOps::trashFiles({p("UNDO_1.NEF")});
    QCOMPARE(r.trashed, QStringList{p("UNDO_1.NEF")});
    const auto where = r.inTrash.value(p("UNDO_1.NEF"));
    QCOMPARE(where.size(), 2);
    QCOMPARE(where.at(0).first, p("UNDO_1.NEF"));       // the image first
    QVERIFY(!QFileInfo::exists(p("UNDO_1.NEF")));

    // a name taken since: refused, both files left where they are
    touch("UNDO_1.NEF", "new");
    QString why;
    QVERIFY(!FileOps::restoreFromTrash(where.at(0).second, where.at(0).first, &why));
    QVERIFY(!why.isEmpty());
    QVERIFY(QFileInfo::exists(where.at(0).second));
    QVERIFY(QFile::remove(p("UNDO_1.NEF")));

    for (const auto &f : where) QVERIFY(FileOps::restoreFromTrash(f.second, f.first));
    QFile back(p("UNDO_1.NEF"));
    QVERIFY(back.open(QIODevice::ReadOnly));
    QCOMPARE(back.readAll(), QByteArray("raw"));
    QVERIFY(QFileInfo::exists(p("UNDO_1.xmp")));

    // gone from the trash: refused
    QVERIFY(!FileOps::restoreFromTrash(where.at(0).second, p("UNDO_2.NEF"), &why));
}

QTEST_MAIN(tst_fileops)
#include "tst_fileops.moc"
