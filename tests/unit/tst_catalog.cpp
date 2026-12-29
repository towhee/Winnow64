#include <limits>
#include <QtTest>
#include <QDir>
#include <QElapsedTimer>
#include <QFile>
#include <QStandardPaths>
#include <QTemporaryDir>
#include <QSemaphore>
#include <QThreadPool>
#include <QSqlDatabase>
#include <QSqlError>
#include <QSqlQuery>

#include "Cache/cachedb.h"
#include "Cache/catalog.h"
#include "Cache/pathkey.h"
#include "Cache/mountsnapshot.h"
#include "Cache/devpreviewcache.h"
#include "Metadata/keywordpaths.h"
#include "Main/global.h"
#include "Main/catalogenumerate.h"

/*
    The catalog -- the local index behind cross-folder keyword and metadata search.

    The database is shared with the develop-preview index, so several of these test the
    BOUNDARY between the two tenants as much as the catalog itself: the schema migration
    must not disturb devpreview rows, and clearing one tenant must not clear the other.

    DevPreviewCache::setCacheDir is what points CacheDb at the sandbox; Catalog has no
    setter of its own precisely because it must never override a location someone else
    chose. That arrangement is itself pinned below.
*/
class tst_catalog : public QObject
{
    Q_OBJECT

private slots:
    void initTestCase();
    void cleanupTestCase();
    void init();

    void schemaIsCurrentAndBothTenantsCoexist();
    void commitThenSearchByKeyword();
    void waitQueuedCommitsSeesPooledCommit();
    void hierarchyReachesAncestors();
    void freeTextFindsTitleAndGear();
    void unchangedRowsAreSkipped();
    void sidecarEditForcesReindex();
    void pathSpellingDoesNotSplitTheRow();
    void doubledSlashIsStoredClean();
    void keywordCategoryCountsImages();
    void staleOfReportsOnlyWhatChanged();
    void outOfDateIgnoresWhatWasNeverIndexed();
    void availabilityLabelAndCodeAreOneSpelling();
    void fetchFreshReturnsWhatNeedNotBeRead();
    void stackRoundTrips();
    void searchRowsReturnsWhatFetchFreshWouldHave();
    void searchRowsMatchesSearchExactly();
    void fetchFreshAndStaleOfAgreeExactly();
    void displayFieldsSurviveTheRoundTrip();
    void nonFiniteNumbersStillCommit();
    void sweepDemotesMissingSource();
    void availabilityDistinguishesOfflineFromMissing();
    void anEditedRowIsRewrittenNotJustMarkedStale();
    void onMovedFollowsTheImage();
    void onDeletedRemovesTheRow();
    void searchTextIsNotInjectable();
    void clearingPreviewsLeavesTheCatalog();
    void staleOfSkipsUnchangedOnRescan();
    void removedKeywordDisappearsFromCategory();
    void lightroomDoubleCollapsesToOneKeyword();
    void flatKeywordsAreTheROOTSAnImageCarries();
    void flatKeywordRowsMatchTheCounts();
    void tidyKeywordsAddUnfiledBranches();
    void pruneUnusedKeywordsKeepsWhatIsStillLinked();
    void sameLeafUnderTwoParentsIsTwoKeywords();
    void subtreeCountRespectsTheSeparator();
    void versionNineFileRebuildsPathKeyedKeywords();
    void migrationStoresCaptureAsTheWallClock();
    void schema28RereadsOnlyBlankAndUncalibrated();
    void schema29DropsWideGamutThumbs();
    void schema31RepairsBinaryTitles();
    void schema36RereadsMisshapenNefs();
    void versionTwelveRepairsDriftedLinksAndLeavesTheVocabularyAlone();
    void linksFollowTheTextEvenWhenTheExpansionDisagrees();
    void existingKeywordLinksToItsOwnRow();
    void versionsRoundTripThroughTheIndex();
    void keywordAuditReportsDriftWhenTheLinksAreWrong();
    void excludeKeywordSeparatesTwoPlaces();
    void textSearchHonoursOrAndNot();
    /* Declared ahead of the migration cases deliberately: those reopen the
       database from a fixture and a failure there leaves it shut for everything
       that follows, so a test placed after them cannot report its own result. */
    void folderCountsReportEveryFolderAndItsSize();
    void forgetFoldersDeletesExactlyThoseFolders();
    void forgettingEveryFolderKeepsTheKeywordVocabulary();
    void forgetFoldersHandlesMoreFoldersThanOneBind();
    void migrationFromVersionThreeMergesKeywords();
    void migrationCollapsesDoubledPathSeparators();
    void unreadableFileIsCataloguedAsAStubAndClearsWhenItParses();
    void changeTrackingRecordsOnlyRealWrites();
    void changeSequenceStampsWrittenRows();
    void categoryItemsMatchWhatTheDatamodelWrites();
    void cameraTextIsStoredTrimmed();
    void categoryItemsAreEmptyForColumnsTheIndexCannotAnswer();
    void genericIncludeAndExcludeNarrowTheSearch();
    void blankCategoryItemAccountsForEveryImage();
    void folderQueryTakesTheSubtreeAndNothingBeside();
    void liveFolderCountsSkipDemotedRows();
    void demotedRowIsPromotedByTheNextScan();
    void reconcileNeverDemotesAnUnmountedVolume();
    void anEjectedDriveIsNotAMountedPath();
    void keywordsMatchAllNeedsEveryOne();
    void noKeywordsItemCountsAndFilters();
    void scopeFoldersHonourExcludesAndPhotosLibrary();
    void scopeFileCountUsesTheScannersNameRule();
    void gapAnalysisNamesEveryFileWithItsReason();
    void allPathsReturnsEveryRowWithItsStamps();
    void etaWording();
    void reconcileQueryUsesTheFolderIndex();
    void storageUsageMeasuresTheIndex();
    void aLockedIndexIsLeftInPlace();
    void anUnreadableIndexIsStillMovedAside();
    void aNewerIndexIsLeftInPlace();

private:
    QString imagePath(const QString &name) const;
    /* The same row, in a SUBFOLDER of the sandbox -- what the scope reconcile is about is
       which folder a row is in, so these tests need more than one. */
    CatalogRow rowIn(const QString &subFolder, const QString &name,
                     const QStringList &keywords = {});
    /* A catalog row for a real file in the sandbox, with the freshness stamp filled in
       from disk the way DataModel::catalogRows does. */
    CatalogRow rowFor(const QString &name, const QStringList &keywords = {},
                      const QStringList &paths = {});

    QTemporaryDir tmp;          // stands in for the image folder
    QTemporaryDir cacheTmp;     // stands in for AppDataLocation/PreviewCache
};

QString tst_catalog::imagePath(const QString &name) const
{
    return QDir(tmp.path()).absoluteFilePath(name);
}

CatalogRow tst_catalog::rowFor(const QString &name, const QStringList &keywords,
                               const QStringList &paths)
{
    const QString p = imagePath(name);
    if (!QFile::exists(p)) {
        QFile f(p);
        f.open(QIODevice::WriteOnly);
        f.write("not really an image");
        f.close();
    }
    const QFileInfo fi(p);

    CatalogRow r;
    r.path = p;
    r.folder = fi.absoluteDir().path();
    r.filename = fi.fileName();
    r.ext = fi.suffix().toLower();
    r.srcSize = fi.size();
    r.srcMtime = fi.lastModified().toSecsSinceEpoch();
    r.captured = QDateTime::fromSecsSinceEpoch(1600000000);
    /* EXPANDED HERE because that is where the real callers do it -- both
       DataModel::catalogRows and CatalogScanner hand Catalog the output of
       keywordPrefixExpand(keywordEffectivePaths(...)), never the two raw lists. A test
       that skipped this would be exercising a shape the app never produces.

       All three lists are set, and they are three different facts: r.keywords is the
       INDEXED form (paths, prefix-expanded), r.keywordsLiteral is dc:subject as the file
       spelled it, and r.keywordPaths is lr:hierarchicalSubject as the file spelled it.
       The last two are what schema 10's migration rebuilds from, so a fixture that left
       them empty would exercise the carry-forward branch instead of the ordinary one. */
    r.keywords = keywordPrefixExpand(keywordEffectivePaths(keywords, paths));
    r.keywordsLiteral = keywords;
    r.keywordPaths = paths;
    return r;
}

CatalogRow tst_catalog::rowIn(const QString &subFolder, const QString &name,
                              const QStringList &keywords)
{
    QDir(tmp.path()).mkpath(subFolder);
    return rowFor(subFolder + "/" + name, keywords);
}

void tst_catalog::initTestCase()
{
    /* Keep every path this test touches inside the sandbox -- see tst_devpreview. */
    QStandardPaths::setTestModeEnabled(true);
    QVERIFY(tmp.isValid());
    QVERIFY(cacheTmp.isValid());
}

void tst_catalog::cleanupTestCase()
{
    /* Release the handle before QTemporaryDir removes the directory under it. */
    CacheDb::instance().closeThisThread();
}

void tst_catalog::init()
{
    DevPreviewCache &c = DevPreviewCache::instance();
    c.setCacheDir(cacheTmp.path());
    c.clear();
    Catalog::instance().clear();
}

void tst_catalog::schemaIsCurrentAndBothTenantsCoexist()
{
    /*  A TRIPWIRE, deliberately spelled as a literal. Bumping kSchemaVersion
        fails this case, which is the point: whoever bumps it has to come here
        and confirm that every tenant of the shared file still coexists at the
        new version, and add the new tenant's tables below. Version 5 added
        thumb (Cache/thumbcache.h); version 6 widened the image table with the
        fields a datamodel ROW displays; version 7 added the hierarchical
        keyword paths, which the flattening had made unrecoverable; version 8
        added no table at all -- it is a DATA REPAIR, collapsing the doubled
        path separator a trailing-slash catalog root wrote into image.path and
        devpreview.path; version 9 added image.unreadable, the flag that lets a
        file Winnow cannot parse be catalogued as a stub and reported as an
        Availability rather than vanishing; version 10 moved keyword identity
        back to the full PATH (reversing version 4's flattening), rebuilding
        keyword/image_keyword from image.keywordpaths without re-reading a file,
        retiring keyword_context and adding the AUTHORED vocabulary table vocab
        that the Keywords dock curates; version 11 added NO table either -- it is
        the second data repair, re-deriving keyword/image_keyword from the same
        two verbatim columns after keywordEffectivePaths began consuming EVERY
        node of a path from dc:subject rather than only its leaf, which is what
        had been manufacturing a phantom top-level keyword out of every ancestor
        name Lightroom writes with "export containing keywords" on; version 12 added
        no table either -- it is the THIRD data repair, rebuilding the same two tables
        from the same two verbatim columns after the links were found to have drifted
        from the text they are derived from (179 of a 300-image sample disagreed: 1,285
        links missing, 689 belonging to other images). It differs from 11 in ONE respect
        that matters more than the repair: it passes seedVocab = false, because seeding
        the AUTHORED vocabulary is additive and a repeat would push every observed path
        back into the list the user curates; version 13 added NO table either -- it is a
        column on the PREVIEW tenant (devpreview.demoted), which is why it is guarded on
        that table existing: a step that assumed it would move a catalog-only file aside
        and rebuild it; version 14 added NO table either -- it is the fourth data
        repair, and the first whose cause was a WRITER rather than the schema. Schema 6
        added the row-display columns (orientation among them) and cleared every
        freshness stamp so they would be filled on the next read, but only
        DataModel::catalogRows was taught to fill them -- CatalogScanner::parseInto,
        which is what indexes a library in bulk, wrote the defaults back over the
        cleared rows. So 14 clears the stamps again, now that both writers agree, and
        drops the thumbnail index with them: a thumbnail cached against orientation 0
        is unrotated, and ThumbCache validates against the source file, which did not
        change; version 15 added NO table either -- the fifth data repair, schema 12's
        rebuild again, now that its cause is found and fixed: Catalog::keywordIdLocked
        trusted lastInsertId() after ON CONFLICT DO NOTHING, so every keyword that
        already existed was linked to the previous insert's rowid; version 16 added NO
        table either -- a data conversion: image.captured became the camera's wall clock
        encoded as UTC (Catalog::wallClockSecs), so the Library's Year/Month/Day match a
        folder's on any Mac in any timezone; version 17 added image_version, the
        versions (virtual copies) an image's sidecar lists, because a row served from
        the index never parses the sidecar that holds them; version 18 added
        develop_history, the History dock's steps; version 19 added NO table -- the
        sixth data repair: JPEG/PNG GPS was decoded from a fixed base of 12 instead of
        the Exif start, so it clears the freshness stamp of every JPEG/PNG row holding
        a coordinate and the next scan re-reads it; version 20 added image.change_seq and
        catalog_meta, the change sequence the library snapshot is checked against;
        version 21 added NO table -- the seventh data repair: picks became session-only,
        so it clears image.pick, which an unpick never reached; version 22 added
        image_embedding, the SigLIP image vectors Audit Keywords compares; version 23
        added NO table -- the eighth data repair: it drops the thumb rows of every
        image with develop_history, because Reader::readIcon could cache an image's
        DEVELOPED thumbnail as its camera thumb and nothing invalidated it once the
        recipe was reset; version 24 added NO table -- the ninth data repair: Jpeg::parse
        took dimensions from the Exif PixelX/YDimension tags, which old lossless-rotate
        tools left landscape on portrait pixels, so it clears the freshness stamp of
        every JPEG row and the next scan re-reads it from the frame header; version 25
        added stale_thumb (Cache/thumbcache.h), the JPEGs whose embedded thumbnail is
        stale, remembered until repaired because a cache hit never looks again; version
        26 added NO table -- the tenth data repair: IFD::readIFD read a little-endian
        SHORT with its padding, so rows with an impossible orientation or JPEG/TIFF ISO
        have their stamp and thumb row cleared to be re-read. Version 29 adds no table
        either: it drops the cached thumbnails of wide-gamut images, which are now
        converted to sRGB (schema29DropsWideGamutThumbs). Version 30 adds no table
        either: image.cropfx/cropfy and the same on image_version, the develop crop a
        developed row served from the index needs for its cropped size, with the stamps
        of developed images cleared to be re-read. Version 31 adds no table either: it
        blanks titles that are a file's own bytes and re-reads pre-3fdfeb30 DNGs with an
        impossible size (schema31RepairsBinaryTitles). Version 32 adds no table either:
        image.pixelhash and image.duration_ms, the Library duplicates fingerprint
        (Cache/duplicates.h), filled lazily, plus the image_dupkey and
        image_fingerprinted indexes (tst_duplicates::schema32IsRerunnable). Version 33
        adds image_version.number. Version 34 adds no table either: it drops every TIFF
        thumbnail, whose embedded sRGB thumbnail was converted from the main image's
        profile (Thumb::embeddedThumbSrgb). Version 35 adds no table either: thumb.turn,
        the rotation a cached thumbnail was made with (ThumbCache::iconTurn), so one
        cached before a sidecar-only rotation is turned rather than served on its side
        (tst_thumbcache::turnFollowsRotation). Version 36 adds no table either:
        image.previewturn, the turn Nikon Capture already gave a NEF's previews, with
        the NEFs whose cached thumbnail is the wrong shape re-read
        (schema36RereadsMisshapenNefs). Version 37 adds no table either: it drops
        the misshapen NEF thumbnails again, after Reader::readIcon had stored some
        under the wrong turn. Version 38 adds no table either: it trims image.make,
        model and lens, which cameras pad ("NIKON D100 ") and the Filters panel matches
        trimmed (cameraTextIsStoredTrimmed). Version 39 adds no table either:
        image.orig_captured, the capture date as the image records it, beside an edited
        captured (Metadata/createddate.h). Version 40 adds no table either: image.stack
        and image.stack_pos, the sidecar's winnow:Stack (stackRoundTrips). */
    QCOMPARE(CacheDb::schemaVersion(), 41);
    QVERIFY(Catalog::instance().isAvailable());

    /* The catalog's tables were ADDED to the preview index's database, so both tenants
       must be usable in the same file at the same version. */
    QSqlDatabase db = CacheDb::instance().db();
    QVERIFY(db.isOpen());
    const auto tables = db.tables();
    for (const char *t : {"devpreview", "image", "keyword", "image_keyword",
                          "keyword_context", "image_fts", "thumb", "image_version",
                          "image_embedding"})
        QVERIFY2(tables.contains(t), t);
}

void tst_catalog::commitThenSearchByKeyword()
{
    Catalog &cat = Catalog::instance();
    QCOMPARE(cat.commit({rowFor("a.nef", {"Heron", "BC"})}), 1);
    QCOMPARE(cat.count(), 1);

    CatalogQuery q;
    q.keywords = {"Heron"};
    QCOMPARE(cat.search(q), QStringList{imagePath("a.nef")});

    /* Case must not matter: the user picks "heron" out of a category list that may have
       been written by an application that capitalised it differently. */
    q.keywords = {"hErOn"};
    QCOMPARE(cat.search(q).size(), 1);

    q.keywords = {"Eagle"};
    QVERIFY(cat.search(q).isEmpty());
}

void tst_catalog::hierarchyReachesAncestors()
{
/*
    Why an ancestor query needs no tree walk. The image is tagged with the leaf "Heron" in
    dc:subject and the path "Fauna|Bird|Heron" in lr:hierarchicalSubject. Every ANCESTOR
    PREFIX of that path is linked to the image in its own right, so querying a parent is
    plain equality -- no LIKE, no recursive CTE, no subtree walk in the predicate.

    THE SEARCH TERM IS A PATH, not a name. "Bird" on its own matches nothing here, and
    that is correct rather than a regression: a keyword's identity is its whole path, and
    a bare leaf is not one. The Filters tree shows the leaf and binds the path, so what
    the user clicks and what is queried differ by design.
*/
    Catalog &cat = Catalog::instance();
    cat.commit({rowFor("b.nef", {"Heron"}, {"Fauna|Bird|Heron"})});

    CatalogQuery q;
    for (const QString &k : {"Fauna", "Fauna|Bird", "Fauna|Bird|Heron"}) {
        q.keywords = {k};
        QVERIFY2(cat.search(q).size() == 1,
                 qPrintable("ancestor search failed for " + k));
    }

    /* A bare leaf is not a keyword. */
    q.keywords = {"Bird"};
    QCOMPARE(cat.search(q).size(), 0);

    /* Free text must agree with the category item, or the two halves of the UI would
       disagree about the same picture. */
    CatalogQuery t;
    t.text = "fauna";
    QCOMPARE(cat.search(t).size(), 1);
}

void tst_catalog::freeTextFindsTitleAndGear()
{
    Catalog &cat = Catalog::instance();
    CatalogRow r = rowFor("c.nef");
    r.title = "Low tide at dawn";
    r.creator = "R Hill";
    r.model = "NIKON Z 9";
    r.lens = "NIKKOR Z 100-400mm";
    cat.commit({r});

    CatalogQuery q;
    for (const QString &text : {"dawn", "tide", "nikon", "100-400", "Hill", "daw"}) {
        q.text = text;
        QVERIFY2(cat.search(q).size() == 1, qPrintable("free text failed for " + text));
    }

    q.text = "sunset";
    QVERIFY(cat.search(q).isEmpty());
}

void tst_catalog::unchangedRowsAreSkipped()
{
/*
    The opportunistic capture runs on EVERY folder change, so a user pacing between two
    folders would rewrite both indefinitely if this did not hold.
*/
    Catalog &cat = Catalog::instance();
    const CatalogRow r = rowFor("d.nef", {"Heron"});
    QCOMPARE(cat.commit({r}), 1);
    QCOMPARE(cat.commit({r}), 0);      // nothing changed -> nothing written
    QCOMPARE(cat.commit({r}), 0);
    QCOMPARE(cat.count(), 1);
}

void tst_catalog::sidecarEditForcesReindex()
{
/*
    The load-bearing case for a raw library: Lightroom edits keywords by rewriting the
    .xmp and NEVER touches the NEF, so a freshness check that looked only at the image
    would never notice the change.
*/
    Catalog &cat = Catalog::instance();
    CatalogRow r = rowFor("e.nef", {"Heron"});
    r.sidecarMtime = 1000;
    QCOMPARE(cat.commit({r}), 1);
    QCOMPARE(cat.commit({r}), 0);

    /*  The sidecar was rewritten and the keyword changed with it -- in ALL THREE lists,
        because that is what a real writer does. DataModel::catalogRowFor reads the three
        from three model columns written together, and CatalogScanner derives r.keywords
        from the very lists it puts in the other two. Moving only r.keywords here would
        describe a row the application never produces, and since the links are now derived
        from the TEXT (see Catalog::writeKeywordsLocked) it would also describe an image
        whose keywords did not actually change. */
    r.sidecarMtime = 2000;
    r.keywordsLiteral = QStringList{"Eagle"};
    r.keywordPaths = QStringList();
    r.keywords = keywordPrefixExpand(
        keywordEffectivePaths(r.keywordsLiteral, r.keywordPaths));
    QCOMPARE(cat.commit({r}), 1);

    CatalogQuery q;
    q.keywords = {"Eagle"};
    QCOMPARE(cat.search(q).size(), 1);
    /* The OLD keyword must be gone, not merely outranked -- writeKeywords replaces the
       links rather than adding to them, which is how a keyword deleted in Lightroom
       disappears here too. */
    q.keywords = {"Heron"};
    QVERIFY(cat.search(q).isEmpty());
}

void tst_catalog::pathSpellingDoesNotSplitTheRow()
{
/*
    The devPreview index's invariant, now for the catalog: the same file reaches Winnow
    spelled several ways, and a byte-exact index would catalogue it once per spelling.
*/
    Catalog &cat = Catalog::instance();
    CatalogRow a = rowFor("f.nef", {"Heron"});

    CatalogRow b = a;
    b.path = QDir(tmp.path()).absolutePath() + "//" + "f.nef";   // doubled separator
    CatalogRow c = a;
    c.path = a.path.toUpper();                                   // different case

    cat.commit({a});
    cat.commit({b});
    cat.commit({c});
    QCOMPARE(cat.count(), 1);
}

void tst_catalog::doubledSlashIsStoredClean()
{
/*
    An export folder saved with a trailing slash committed "folder//name". The path is
    stored clean, and a row an older Winnow stored that way is stale until rewritten.
*/
    Catalog &cat = Catalog::instance();
    const CatalogRow clean = rowFor("ds.nef", {"Heron"});
    CatalogRow doubled = clean;
    doubled.path = QFileInfo(clean.path).absolutePath() + "//ds.nef";
    cat.commit({doubled});
    int total = 0;
    QVector<CatalogRow> rows = cat.searchRows(CatalogQuery(), 0, &total);
    QCOMPARE(rows.size(), 1);
    QCOMPARE(rows.first().path, clean.path);
    QVERIFY(cat.staleOf({clean}).isEmpty());
}

void tst_catalog::keywordCategoryCountsImages()
{
    Catalog &cat = Catalog::instance();
    cat.commit({rowFor("g1.nef", {"Heron"}),
                rowFor("g2.nef", {"Heron"}),
                rowFor("g3.nef", {"Eagle"})});

    int heron = -1, eagle = -1;
    for (const CatalogKeyword &k : cat.keywords()) {
        if (k.name == "Heron") heron = k.count;
        if (k.name == "Eagle") eagle = k.count;
    }
    QCOMPARE(heron, 2);
    QCOMPARE(eagle, 1);
}

void tst_catalog::staleOfReportsOnlyWhatChanged()
{
    Catalog &cat = Catalog::instance();
    const CatalogRow a = rowFor("h1.nef");
    CatalogRow b = rowFor("h2.nef");
    cat.commit({a, b});

    QVERIFY(cat.staleOf({a, b}).isEmpty());

    b.srcMtime += 60;               // the file changed on disk
    const auto stale = cat.staleOf({a, b});
    QCOMPARE(stale.size(), 1);
    QVERIFY(stale.contains(b.path));

    // never seen before
    const CatalogRow fresh = rowFor("h3.nef");
    QVERIFY(cat.staleOf({fresh}).contains(fresh.path));
}

void tst_catalog::outOfDateIgnoresWhatWasNeverIndexed()
{
    /*  THE ONE DIFFERENCE FROM staleOf, AND IT IS THE WHOLE REASON THE SECOND
        FUNCTION EXISTS.

        staleOf's caller is an INDEXER: it is about to read every file it is told
        about, and an image the catalog has never seen is exactly one of the files
        that must be read, so "unknown" is correctly reported as stale.

        outOfDate's caller is the scroll-in verification pass, which holds rows that
        were FILLED FROM the index and is asking which of them the index can no
        longer vouch for. A path the catalog does not know was never filled from it,
        so there is nothing to be stale against -- and reporting it would make the
        pass clear and re-read every uncatalogued row in the visible window, on every
        scroll, forever. */
    Catalog &cat = Catalog::instance();
    const CatalogRow a = rowFor("ood1.nef");
    CatalogRow b = rowFor("ood2.nef");
    cat.commit({a, b});

    QVERIFY(cat.outOfDate({a, b}).isEmpty());

    /*  A SIDECAR REWRITTEN BY SOMETHING ELSE is the case this exists for -- editing
        keywords in Lightroom moves the .xmp and never touches the raw -- so the
        stamp that must catch it is the sidecar's, not the image's. */
    b.sidecarMtime += 60;
    const auto stale = cat.outOfDate({a, b});
    QCOMPARE(stale.size(), 1);
    QVERIFY(stale.contains(b.path));

    /*  NEVER INDEXED: staleOf says stale, outOfDate says nothing. Both are right for
        their own caller, and the pair is asserted together so neither can quietly
        adopt the other's answer. */
    const CatalogRow unknown = rowFor("ood3.nef");
    QVERIFY(cat.staleOf({unknown}).contains(unknown.path));
    QVERIFY2(cat.outOfDate({unknown}).isEmpty(),
             "an unindexed path was never served from the index and cannot be out of date");
}

void tst_catalog::availabilityLabelAndCodeAreOneSpelling()
{
    /*  THE FILTER MAKES THIS LOAD-BEARING. A checked Filters item is compared
        against what the MODEL holds at Qt::EditRole, which for the Availability
        column is the int; the item shows the word. So the category item carries
        availabilityCode(label) and nothing matches unless the two are exact
        inverses. */
    for (int code : {int(Catalog::Availability::Present),
                     int(Catalog::Availability::Offline),
                     int(Catalog::Availability::Missing),
                     int(Catalog::Availability::Unreadable),
                     int(Catalog::Availability::InCloud)}) {
        QCOMPARE(Catalog::availabilityCode(Catalog::availabilityLabel(code)), code);
    }
    QCOMPARE(Catalog::availabilityLabel(int(Catalog::Availability::InCloud)),
             QString("In cloud"));

    /*  ANYTHING UNRECOGNISED IS PRESENT, which is the same answer an unset cell
        gives -- "a row nobody has asked about is openable until something says
        otherwise". */
    QCOMPARE(Catalog::availabilityCode("Whatever"), int(Catalog::Availability::Present));
    QCOMPARE(Catalog::availabilityCode(QString()), int(Catalog::Availability::Present));
}

void tst_catalog::stackRoundTrips()
{
    /*  Schema 40: a Library row served from the index sorts and draws with its stack
        (Metadata/stacks.h), so the stack must come back as committed -- and a row in no
        stack must come back in none, not as an empty-id stack at position 0. */
    Catalog &cat = Catalog::instance();
    CatalogRow top = rowFor("stack0.arw", {});
    top.stackId = "00c0ffee12345678";
    top.stackPos = 0;
    CatalogRow member = rowFor("stack1.arw", {});
    member.stackId = top.stackId;
    member.stackPos = 3;
    CatalogRow loose = rowFor("stack2.arw", {});
    QCOMPARE(cat.commit({top, member, loose}), 3);

    const QHash<QString, CatalogRow> got = cat.fetchFresh({top, member, loose});
    QCOMPARE(got.size(), 3);
    QCOMPARE(got.value(top.path).stackId, top.stackId);
    QCOMPARE(got.value(top.path).stackPos, 0);
    QCOMPARE(got.value(member.path).stackId, top.stackId);
    QCOMPARE(got.value(member.path).stackPos, 3);
    QVERIFY(got.value(loose.path).stackId.isEmpty());
    QCOMPARE(got.value(loose.path).stackPos, 0);

    /*  Leaving the stack (a sidecar rewrite moves the stamp) clears it. */
    member.stackId.clear();
    member.stackPos = 0;
    member.sidecarMtime += 1;
    QCOMPARE(cat.commit({member}), 1);
    QVERIFY(cat.fetchFresh({member}).value(member.path).stackId.isEmpty());
}

void tst_catalog::fetchFreshReturnsWhatNeedNotBeRead()
{
    /*  THE INDEX AS A METADATA SOURCE. A row the catalog already holds, whose
        file has not changed, can be handed to the loader instead of being read
        off disk -- which is the whole point: a metadata read opens the file,
        walks its header and, for keywords, parses a sidecar XML document. */
    Catalog &cat = Catalog::instance();

    CatalogRow a = rowFor("fetch1.jpg", {"Heron"}, {"Wildlife|Birds|Heron"});
    a.title = "Great Blue";
    a.creator = "R Hill";
    a.make = "NIKON CORPORATION";
    a.model = "NIKON Z 9";
    a.lens = "NIKKOR Z 400mm f/4.5";
    a.iso = 800;
    a.aperture = 5.6;
    a.shutter = 0.0008;
    a.focalLength = 400;
    a.width = 8256;
    a.height = 5504;
    a.rating = 4;
    a.label = "Red";
    a.gpsCoord = "49.28,-123.12";
    QCOMPARE(cat.commit({a}), 1);

    const QHash<QString, CatalogRow> got = cat.fetchFresh({a});
    QCOMPARE(got.size(), 1);
    QVERIFY2(got.contains(a.path), "keyed by the path AS SUPPLIED");

    const CatalogRow &r = got.value(a.path);
    QCOMPARE(r.title, QString("Great Blue"));
    QCOMPARE(r.creator, QString("R Hill"));
    QCOMPARE(r.model, QString("NIKON Z 9"));
    QCOMPARE(r.lens, QString("NIKKOR Z 400mm f/4.5"));
    QCOMPARE(r.iso, 800);
    QCOMPARE(r.aperture, 5.6);
    QCOMPARE(r.focalLength, 400.0);
    QCOMPARE(r.width, 8256);
    QCOMPARE(r.height, 5504);
    QCOMPARE(r.rating, 4);
    QCOMPARE(r.label, QString("Red"));
    QCOMPARE(r.gpsCoord, QString("49.28,-123.12"));

    /*  The keywords are the expensive half of a metadata read -- they live in
        the sidecar, not the file header -- so getting them back is most of the
        saving. Flat, as everything downstream of schema 4 expects. */
    QSet<QString> kws(r.keywords.begin(), r.keywords.end());
    QVERIFY2(kws.contains("Wildlife|Birds|Heron"),
             "the keyword PATH did not come back -- a leaf here would make a row served "
             "from the index filter differently from the same row read from its file");
    /*  The ANCESTOR PREFIXES, which are what make a parent query plain equality. Each is
        a path in its own right -- "Wildlife|Birds", not a bare "Birds". */
    QVERIFY2(kws.contains("Wildlife"), "an ancestor did not come back");
    QVERIFY2(kws.contains("Wildlife|Birds"), "an ancestor did not come back");
    QVERIFY2(!kws.contains("Birds"), "a bare leaf is not a keyword under path identity");

    /*  A file that changed is ABSENT rather than stale: it is the gap the
        reader still has to fill. */
    CatalogRow changed = a;
    changed.srcMtime += 1;
    QVERIFY2(cat.fetchFresh({changed}).isEmpty(),
             "a changed file must not be answered from the index");

    // and one that was never catalogued at all
    QVERIFY(cat.fetchFresh({rowFor("never-catalogued.jpg")}).isEmpty());
}

void tst_catalog::searchRowsReturnsWhatFetchFreshWouldHave()
{
    /*  THE SAME ROW, FOUND THE OTHER WAY. searchRows exists so a catalog result can be
        loaded without a lookup per path -- but only if the row it returns is the row
        fetchFresh would have returned. A faster path that quietly drops a field would
        show the user a picture with no title, no rating or the wrong orientation, and
        nothing downstream could tell which query had filled it. */
    Catalog &cat = Catalog::instance();

    CatalogRow a = rowFor("rows1.jpg", {"Heron"}, {"Wildlife|Birds|Heron"});
    a.title = "Great Blue";
    a.creator = "R Hill";
    a.copyright = "(c) 2026";
    a.make = "NIKON CORPORATION";
    a.model = "NIKON Z 9";
    a.lens = "NIKKOR Z 400mm f/4.5";
    a.iso = 800;
    a.aperture = 5.6;
    a.shutter = 0.0008;
    a.focalLength = 400;
    a.width = 8256;
    a.height = 5504;
    a.rating = 4;
    a.label = "Red";
    a.pick = true;
    a.gpsCoord = "49.28,-123.12";
    a.orientation = 6;
    a.exposureComp = "-0.3";
    a.developed = true;
    a.devPreviewKey = "abc123";
    a.shootingInfo = "1/1250 sec at f/5.6, ISO 800";
    a.colorSpace = 2;                       // Adobe RGB, schema 27
    a.captured = QDateTime::fromSecsSinceEpoch(1600000000);
    QCOMPARE(cat.commit({a}), 1);

    const QHash<QString, CatalogRow> viaFetch = cat.fetchFresh({a});
    QCOMPARE(viaFetch.size(), 1);

    CatalogQuery q;
    const QVector<CatalogRow> viaRows = cat.searchRows(q);
    QCOMPARE(viaRows.size(), 1);

    const CatalogRow &f = viaFetch.value(a.path);
    const CatalogRow &r = viaRows.first();

    QCOMPARE(r.path, f.path);
    QCOMPARE(r.folder, f.folder);
    QCOMPARE(r.filename, f.filename);
    QCOMPARE(r.ext, f.ext);
    QCOMPARE(r.captured, f.captured);
    QCOMPARE(r.rating, f.rating);
    QCOMPARE(r.label, f.label);
    QCOMPARE(r.pick, f.pick);
    QCOMPARE(r.title, f.title);
    QCOMPARE(r.creator, f.creator);
    QCOMPARE(r.copyright, f.copyright);
    QCOMPARE(r.make, f.make);
    QCOMPARE(r.model, f.model);
    QCOMPARE(r.lens, f.lens);
    QCOMPARE(r.iso, f.iso);
    QCOMPARE(r.aperture, f.aperture);
    QCOMPARE(r.shutter, f.shutter);
    QCOMPARE(r.focalLength, f.focalLength);
    QCOMPARE(r.width, f.width);
    QCOMPARE(r.height, f.height);
    QCOMPARE(r.gpsCoord, f.gpsCoord);
    QCOMPARE(r.orientation, f.orientation);
    QCOMPARE(r.colorSpace, f.colorSpace);
    QCOMPARE(r.colorSpace, 2);
    QCOMPARE(r.exposureComp, f.exposureComp);
    QCOMPARE(r.developed, f.developed);
    QCOMPARE(r.devPreviewKey, f.devPreviewKey);
    QCOMPARE(r.shootingInfo, f.shootingInfo);
    QCOMPARE(r.keywordPaths, f.keywordPaths);

    /*  Keyword ORDER is not the contract -- fetchFresh reads one image's keywords at a
        time and searchRows reads them all in one join -- but the SET is. */
    QList<QString> rk = r.keywords, fk = f.keywords;
    rk.sort(); fk.sort();
    QCOMPARE(rk, fk);
    QVERIFY2(rk.contains("Wildlife"), "an ancestor did not come back");

    /*  IT DOES NOT ASK WHETHER THE FILE IS FRESH, which is the deliberate difference.
        A row whose file has changed is absent from fetchFresh and still present here:
        browsing shows it, and the stamp is checked when it is actually looked at. */
    CatalogRow changed = a;
    changed.srcMtime += 1;
    QVERIFY(cat.fetchFresh({changed}).isEmpty());
    QCOMPARE(cat.searchRows(q).size(), 1);
}

void tst_catalog::searchRowsMatchesSearchExactly()
{
    /*  ONE PREDICATE, TWO SHAPES. search() answers the count beside the results and
        searchRows() produces the rows themselves, so if they compiled the query
        differently the panel would say one number and show another set. They share
        buildQueryLocked precisely so that cannot drift, and this is what holds it. */
    Catalog &cat = Catalog::instance();

    CatalogRow heron = rowFor("sr-heron.jpg", {"Heron"});
    heron.model = "NIKON Z 9";
    heron.rating = 5;
    heron.captured = QDateTime::fromSecsSinceEpoch(1600000000);

    CatalogRow eagle = rowFor("sr-eagle.jpg", {"Eagle"});
    eagle.model = "SONY ILCE-9M2";
    eagle.rating = 2;
    eagle.captured = QDateTime::fromSecsSinceEpoch(1700000000);

    CatalogRow gull = rowFor("sr-gull.jpg", {"Gull"});
    gull.model = "NIKON Z 9";
    gull.rating = 1;
    gull.captured = QDateTime::fromSecsSinceEpoch(1500000000);

    QCOMPARE(cat.commit({heron, eagle, gull}), 3);

    const auto pathsOf = [](const QVector<CatalogRow> &rows) {
        QStringList out;
        for (const CatalogRow &r : rows) out << r.path;
        return out;
    };

    /*  Every query shape the two must agree on: everything, a keyword, a column
        restriction, free text, and a rating floor. */
    QVector<CatalogQuery> queries;
    CatalogQuery all;                       queries << all;
    CatalogQuery byKeyword;                 byKeyword.keywords << "Heron";
    queries << byKeyword;
    CatalogQuery byModel;                   byModel.model = "NIKON Z 9";
    queries << byModel;
    CatalogQuery byText;                    byText.text = "Eagle";
    queries << byText;
    CatalogQuery byRating;                  byRating.minRating = 3;
    queries << byRating;

    for (const CatalogQuery &q : queries) {
        int searchTotal = 0;
        int rowsTotal = 0;
        const QStringList paths = cat.search(q, 0, &searchTotal);
        const QVector<CatalogRow> rows = cat.searchRows(q, 0, &rowsTotal);
        QCOMPARE(rowsTotal, searchTotal);
        /*  ORDER INCLUDED, not just membership: both order by captured DESC with id as
            the tie-break, and a grid that reshuffled when the rows arrived by the other
            path would be the visible symptom. */
        QCOMPARE(pathsOf(rows), paths);
    }

    /*  The limit applies the same way, and cuts the same end of the ordering. */
    int total = 0;
    const QVector<CatalogRow> capped = cat.searchRows(CatalogQuery(), 2, &total);
    QCOMPARE(capped.size(), 2);
    QCOMPARE(total, 3);
    QCOMPARE(pathsOf(capped), cat.search(CatalogQuery(), 2));
}

void tst_catalog::fetchFreshAndStaleOfAgreeExactly()
{
    /*  THE INVARIANT THAT MATTERS MOST HERE. staleOf tells the scanner what to
        INDEX; fetchFresh tells the loader what it need not READ. They apply the
        same freshness stamp from opposite sides, and if they ever disagree an
        image could be both skipped by the loader and ignored by the scanner --
        invisible, and permanently so, because nothing would revisit it until
        its file changed on disk. */
    Catalog &cat = Catalog::instance();

    const CatalogRow a = rowFor("agree1.jpg", {"A"});
    const CatalogRow b = rowFor("agree2.jpg", {"B"});
    const CatalogRow c = rowFor("agree3.jpg", {"C"});
    /*  d differs ONLY in its sidecar stamp -- a keyword edited in Lightroom,
        which rewrites the .xmp and never touches the raw. It is here because
        the first version of this case varied only srcSize, and an injected
        fetchFresh that ignored sidecarMtime entirely still passed: the two
        sides can disagree on a field the test never varies. */
    CatalogRow d = rowFor("agree4.jpg", {"D"});
    d.sidecarMtime = 1600000000;
    const CatalogRow c2 = c;

    QCOMPARE(cat.commit({a, b, d}), 3);    // c is never catalogued

    CatalogRow bChanged = b;
    bChanged.srcSize += 10;                // b has been edited since
    CatalogRow dResaved = d;
    dResaved.sidecarMtime += 1;            // only the sidecar moved

    const QList<CatalogRow> candidates { a, bChanged, c2, dResaved };
    const QSet<QString> stale = cat.staleOf(candidates);
    const QHash<QString, CatalogRow> fresh = cat.fetchFresh(candidates);

    for (const CatalogRow &r : candidates) {
        const bool isStale = stale.contains(r.path);
        const bool isFresh = fresh.contains(r.path);
        QVERIFY2(isStale != isFresh,
                 qPrintable(QString("%1: stale=%2 fresh=%3 -- the two must partition")
                                .arg(r.filename).arg(isStale).arg(isFresh)));
    }
    QVERIFY(fresh.contains(a.path));
    QVERIFY(stale.contains(bChanged.path));
    QVERIFY(stale.contains(c.path));
    QVERIFY2(stale.contains(dResaved.path),
             "a re-saved sidecar must make the row stale on both sides");
    QVERIFY2(!fresh.contains(dResaved.path),
             "a re-saved sidecar must not be answered from the index");
}

void tst_catalog::nonFiniteNumbersStillCommit()
{
    /*  SQLite stores a bound NaN as NULL, and every REAL column is NOT NULL, so one NaN
        failed the whole row ("NOT NULL constraint failed: image.focusx"). It came from a
        Sony RX100 IV shot in manual focus: FocusLocation 0 0 0 0, focusX = 0/0. The row
        must commit, each non-finite value stored as its column's default. */
    Catalog &cat = Catalog::instance();

    const double nan = std::numeric_limits<double>::quiet_NaN();
    const double inf = std::numeric_limits<double>::infinity();
    CatalogRow a = rowFor("nanfocus.arw", {"X"});
    a.focusX = nan;
    a.focusY = nan;
    a.aperture = inf;
    a.shutter = nan;
    a.focalLength = -inf;
    a.cropFx = std::numeric_limits<float>::quiet_NaN();
    QCOMPARE(cat.commit({a}), 1);

    const QHash<QString, CatalogRow> got = cat.fetchFresh({a});
    QCOMPARE(got.size(), 1);
    const CatalogRow &r = got.value(a.path);
    QCOMPARE(r.focusX, -1.0);
    QCOMPARE(r.focusY, -1.0);
    QCOMPARE(r.aperture, 0.0);
    QCOMPARE(r.shutter, 0.0);
    QCOMPARE(r.focalLength, 0.0);
}

void tst_catalog::displayFieldsSurviveTheRoundTrip()
{
    /*  SCHEMA 6: the catalog became the persistent form of a ROW, not just a
        search index. These are the fields a row DISPLAYS that a search never
        needed, and they exist because serving a row's metadata from the catalog
        was fingerprinted against reading it from the file and these are exactly
        what diverged.

        orientation is the one that mattered: it drives rotation, so a row
        served without it shows the picture on its side. The _original values
        matter differently -- they are how an edit is reverted and how a sidecar
        write decides whether anything actually changed, so a row that came back
        without them would make Winnow think every image had been edited. */
    Catalog &cat = Catalog::instance();

    CatalogRow a = rowFor("display1.jpg", {"X"});
    a.orientation = 6;
    a.exposureComp = "-0.7";
    a.focusX = 0.25;
    a.focusY = 0.75;
    a.email = "someone@example.com";
    a.url = "https://example.com";
    a._rating = "3";
    a._label = "Blue";
    a._creator = "Original Creator";
    a._title = "Original Title";
    a._copyright = "(c) 2026";
    a._email = "orig@example.com";
    a._url = "https://orig.example.com";
    a.captured = QDateTime(QDate(1997, 10, 1), QTime(0, 0));    // edited (schema 39)
    a._captured = QDateTime(QDate(2019, 9, 9), QTime(9, 8, 7));
    a.developed = true;
    a.devPreviewKey = "abc123";
    QCOMPARE(cat.commit({a}), 1);

    const QHash<QString, CatalogRow> got = cat.fetchFresh({a});
    QCOMPARE(got.size(), 1);
    const CatalogRow &r = got.value(a.path);

    QCOMPARE(r.orientation, 6);
    QCOMPARE(r.exposureComp, QString("-0.7"));
    QCOMPARE(r.focusX, 0.25);
    QCOMPARE(r.focusY, 0.75);
    QCOMPARE(r.email, QString("someone@example.com"));
    QCOMPARE(r.url, QString("https://example.com"));
    QCOMPARE(r._rating, QString("3"));
    QCOMPARE(r._label, QString("Blue"));
    QCOMPARE(r._creator, QString("Original Creator"));
    QCOMPARE(r._title, QString("Original Title"));
    QCOMPARE(r._copyright, QString("(c) 2026"));
    QCOMPARE(r._email, QString("orig@example.com"));
    QCOMPARE(r._url, QString("https://orig.example.com"));
    QCOMPARE(r.captured, a.captured);
    QCOMPARE(r._captured, a._captured);
    QCOMPARE(r.developed, true);
    QCOMPARE(r.devPreviewKey, QString("abc123"));

    /*  An UPDATE has to carry them too, not just an insert -- the two statements
        bind the same sequence and it would be easy to extend one and not the
        other. */
    CatalogRow b = a;
    b.srcMtime += 1;                    // force the update path
    b.orientation = 8;
    b._title = "Changed";
    b._captured = QDateTime();          // not known: NULL, read back invalid
    QCOMPARE(cat.commit({b}), 1);
    const CatalogRow r2 = cat.fetchFresh({b}).value(b.path);
    QCOMPARE(r2.orientation, 8);
    QCOMPARE(r2._title, QString("Changed"));
    QVERIFY(!r2._captured.isValid());

    /*  THE HIERARCHICAL PATHS COME BACK VERBATIM (schema 7). Schema 4 flattened
        the hierarchy to node names on purpose -- the flat vocabulary is what is
        searched and filtered -- but the original "A|B|C" spelling is a separate
        fact that cannot be rebuilt from the flat form, and a row's SEARCHABLE
        TEXT is built from it. Without this a row served from the catalog
        searched differently from the same row read from its file. */
    CatalogRow k = rowFor("paths1.jpg", {"Heron"},
                          {"Wildlife|Birds|Heron", "Places|Canada|BC"});
    QCOMPARE(cat.commit({k}), 1);
    const CatalogRow kb = cat.fetchFresh({k}).value(k.path);
    QCOMPARE(kb.keywordPaths.size(), 2);
    QVERIFY(kb.keywordPaths.contains("Wildlife|Birds|Heron"));
    QVERIFY(kb.keywordPaths.contains("Places|Canada|BC"));
    /*  And the flat vocabulary is still the flat one -- the two representations
        coexist without either becoming the other. */
    QVERIFY(kb.keywords.contains("Wildlife|Birds|Heron"));
    QVERIFY(kb.keywords.contains("Wildlife"));      // the ancestor, in its own right
}

void tst_catalog::sweepDemotesMissingSource()
{
    Catalog &cat = Catalog::instance();
    const CatalogRow r = rowFor("i.nef", {"Heron"});
    cat.commit({r});

    CatalogQuery q;
    q.keywords = {"Heron"};
    QCOMPARE(cat.search(q).size(), 1);

    QVERIFY(QFile::remove(r.path));
    QCOMPARE(cat.sweep(), 1);

    /* Demoted, not deleted: the row survives so the image can be promoted again if the
       file comes back, but a search stops offering something that cannot be loaded. */
    QVERIFY(cat.search(q).isEmpty());
    QCOMPARE(cat.count(), 1);
    q.includeMissing = true;
    QCOMPARE(cat.search(q).size(), 1);
}

void tst_catalog::availabilityDistinguishesOfflineFromMissing()
{
    /*  OFFLINE IS NOT MISSING, and conflating them is what made the catalog hide
        rows instead of explaining them. An ejected card and a deleted file look
        identical from inside -- the file is not there either way -- and the only
        thing that tells them apart is whether the VOLUME is mounted.

        The sweep already depends on that distinction: it demotes a row only when
        the volume is mounted and the file is still gone, so that unplugging a
        drive is not read as a mass deletion. Nothing could ASK for it, though,
        so the catalog's only answer to "can I open this" was to drop the row
        from the results -- which for browsing is the wrong answer. */
    Catalog &cat = Catalog::instance();

    const CatalogRow here = rowFor("avail-present.jpg");
    const CatalogRow gone = rowFor("avail-gone.jpg");
    QCOMPARE(cat.commit({here, gone}), 2);

    /*  Delete one and sweep: the temp dir is on the boot volume, which is always
        mounted, so this is the MISSING case by construction. */
    QVERIFY(QFile::remove(gone.path));
    QCOMPARE(cat.sweep(), 1);

    const auto avail = cat.availabilityOf({here.path, gone.path,
                                           imagePath("never-indexed.jpg")});
    QCOMPARE(avail.value(here.path), Catalog::Availability::Present);
    QCOMPARE(avail.value(gone.path), Catalog::Availability::Missing);

    /*  A path the catalog does not know is ABSENT from the result, not reported
        Missing: "not indexed" is a different statement from "indexed and gone",
        and a caller that cannot tell them apart would badge every uncatalogued
        image as deleted. */
    QVERIFY2(!avail.contains(imagePath("never-indexed.jpg")),
             "an unindexed path must not be reported as Missing");

    /*  The OFFLINE case is asserted through the vol column directly, because a
        test cannot unmount a volume. A row whose recorded volume is not in the
        mount table must read Offline EVEN THOUGH it is also marked not live --
        the volume question is asked first, deliberately: while the disk is away
        there is no way to know whether the file is still gone, and "that disk
        isn't plugged in" is the thing the user can act on. */
    QSqlQuery u(CacheDb::instance().db());
    u.prepare("UPDATE image SET vol = ? WHERE pathkey = ?");
    u.addBindValue("/Volumes/NotMountedAnywhere");
    u.addBindValue(cachePathKey(gone.path));
    QVERIFY(u.exec());

    const auto avail2 = cat.availabilityOf({gone.path});
    QCOMPARE(avail2.value(gone.path), Catalog::Availability::Offline);
}

void tst_catalog::anEditedRowIsRewrittenNotJustMarkedStale()
{
    /*  A rating or color edit writes the sidecar, which moves its mtime and so
        makes the catalog row STALE -- and in folder scope that is enough, because
        the next visit re-indexes it. In CATALOG scope the user may never open the
        containing folder again, so "stale" would mean "wrong, indefinitely": rate
        an image, search for that rating, and not find it.

        MW::updateCatalogForRow pushes the whole row back through the same builder
        the bulk capture uses. This pins the catalog half -- that a re-commit of an
        edited row REPLACES the stored values and restores freshness, rather than
        being skipped as unchanged. */
    Catalog &cat = Catalog::instance();

    CatalogRow r = rowFor("edited.jpg", {"Heron"});
    r.rating = 0;
    r.label = "";
    QCOMPARE(cat.commit({r}), 1);

    const auto before = cat.fetchFresh({r}).value(r.path);
    QCOMPARE(before.rating, 0);

    /*  The edit: the sidecar has been rewritten, so its stamp moves, and the row
        carries the new values. */
    CatalogRow edited = r;
    edited.rating = 4;
    edited.label = "Red";
    edited.sidecarMtime = r.sidecarMtime + 10;

    QCOMPARE(cat.commit({edited}), 1);

    /*  Fresh against the NEW stamp, and holding the new values -- so a search on
        rating finds it and nothing will re-read the file to discover that. */
    const auto after = cat.fetchFresh({edited});
    QVERIFY2(after.contains(edited.path), "the re-committed row is not fresh");
    QCOMPARE(after.value(edited.path).rating, 4);
    QCOMPARE(after.value(edited.path).label, QString("Red"));

    /*  And the OLD stamp no longer matches, which is what stops a stale reader
        from serving the pre-edit values. */
    QVERIFY2(!cat.fetchFresh({r}).contains(r.path),
             "the pre-edit stamp must no longer read as fresh");

    /*  Committing the same row again is skipped, so the write-back costs nothing
        when the catalog is already right -- it is called on every edit. */
    QCOMPARE(cat.commit({edited}), 0);
}

void tst_catalog::onMovedFollowsTheImage()
{
    Catalog &cat = Catalog::instance();
    const CatalogRow r = rowFor("j.nef", {"Heron"});
    cat.commit({r});

    const QString dst = imagePath("j-renamed.nef");
    QVERIFY(QFile::rename(r.path, dst));
    cat.onMoved(r.path, dst);

    CatalogQuery q;
    q.keywords = {"Heron"};
    QCOMPARE(cat.search(q), QStringList{dst});
    QCOMPARE(cat.count(), 1);
}

void tst_catalog::onDeletedRemovesTheRow()
{
    Catalog &cat = Catalog::instance();
    const CatalogRow r = rowFor("k.nef", {"Heron"});
    cat.commit({r});
    QCOMPARE(cat.count(), 1);

    cat.onDeleted(r.path);
    QCOMPARE(cat.count(), 0);

    /* A delete Winnow performed itself is certain, so the row goes rather than being
       demoted -- and the full-text row must go with it, or the search would still match
       on text belonging to an image that no longer exists. */
    CatalogQuery q;
    q.text = "heron";
    q.includeMissing = true;
    QVERIFY(cat.search(q).isEmpty());
}

void tst_catalog::searchTextIsNotInjectable()
{
/*
    The search box is user text and the catalog shares its file with the preview index, so
    a query that pasted text into SQL would put the previews one apostrophe away from
    damage. Every value is bound; these must all return quietly rather than throw, break
    the connection, or destroy anything.
*/
    Catalog &cat = Catalog::instance();
    cat.commit({rowFor("l.nef", {"Heron"})});

    const QStringList nasties = {
        "'; DROP TABLE image; --",
        "\" OR 1=1 --",
        "O'Brien",
        "100-400mm f/4.5",
        "*",
        "((("
    };
    for (const QString &nasty : nasties) {
        CatalogQuery q;
        q.text = nasty;
        cat.search(q);                 // must not crash or corrupt
    }

    QCOMPARE(cat.count(), 1);          // the table is still there
    CatalogQuery ok;
    ok.keywords = {"Heron"};
    QCOMPARE(cat.search(ok).size(), 1);
}

void tst_catalog::clearingPreviewsLeavesTheCatalog()
{
/*
    The two tenants share one file. "Clear preview cache" in preferences must not silently
    throw away the catalog with it -- rebuilding that means rescanning the library.
*/
    Catalog &cat = Catalog::instance();
    cat.commit({rowFor("m.nef", {"Heron"})});
    QCOMPARE(cat.count(), 1);

    DevPreviewCache &c = DevPreviewCache::instance();
    c.put(imagePath("m.nef"), "recipe1", QByteArray(1024, 'x'));
    QCOMPARE(c.count(), 1);

    c.clear();
    QCOMPARE(c.count(), 0);
    QCOMPARE(cat.count(), 1);          // the catalog is untouched

    /* And the reverse: clearing the catalog leaves the previews alone. */
    c.put(imagePath("m.nef"), "recipe1", QByteArray(1024, 'x'));
    cat.clear();
    QCOMPARE(cat.count(), 0);
    QCOMPARE(c.count(), 1);
}

void tst_catalog::staleOfSkipsUnchangedOnRescan()
{
/*
    What makes "Scan Now" cheap enough to offer as a button: a rescan of an unchanged
    root must cost one stat per file and NO parsing. The scanner asks staleOf before it
    opens anything, so an empty answer here is the difference between a rescan taking
    seconds and taking hours.
*/
    Catalog &cat = Catalog::instance();
    QList<CatalogRow> folder;
    for (int i = 0; i < 20; ++i)
        folder << rowFor(QString("scan%1.nef").arg(i), {"Heron"});

    QCOMPARE(cat.commit(QVector<CatalogRow>(folder.begin(), folder.end())), 20);
    /* The second pass over the same folder finds nothing to do. */
    QVERIFY(cat.staleOf(folder).isEmpty());

    /* Touch one sidecar and only that one comes back. */
    folder[7].sidecarMtime += 1;
    const auto stale = cat.staleOf(folder);
    QCOMPARE(stale.size(), 1);
    QVERIFY(stale.contains(folder[7].path));
}

void tst_catalog::removedKeywordDisappearsFromCategory()
{
/*
    A keyword deleted in Lightroom must stop being offered here. The keyword VOCABULARY
    row survives (another image may still use it), but this image's link is replaced, so
    the category item count drops and a search stops returning it.
*/
    Catalog &cat = Catalog::instance();
    CatalogRow a = rowFor("fa.nef", {"Heron", "BC"});
    CatalogRow b = rowFor("fb.nef", {"Heron"});
    cat.commit({a, b});

    auto countOf = [&cat](const QString &name) {
        for (const CatalogKeyword &k : cat.keywords())
            if (k.name == name) return k.count;
        return -1;
    };
    QCOMPARE(countOf("Heron"), 2);
    QCOMPARE(countOf("BC"), 1);

    /*  The user removed "BC" from fa.nef and Lightroom rewrote the sidecar. All three
        lists move together -- see the note in sidecarEditForcesReindex. */
    a.keywordsLiteral = QStringList{"Heron"};
    a.keywordPaths = QStringList();
    a.keywords = keywordPrefixExpand(
        keywordEffectivePaths(a.keywordsLiteral, a.keywordPaths));
    a.sidecarMtime += 1;
    QCOMPARE(cat.commit({a}), 1);

    QCOMPARE(countOf("Heron"), 2);
    QCOMPARE(countOf("BC"), 0);

    CatalogQuery q;
    q.keywords = {"BC"};
    QVERIFY(cat.search(q).isEmpty());
}


void tst_catalog::lightroomDoubleCollapsesToOneKeyword()
{
/*
    THE DEFECT THIS WHOLE CHANGE EXISTS FOR. Lightroom writes the same tag twice: the
    leaf
    into dc:subject and the full path into lr:hierarchicalSubject. Schema 3 keyed a
    keyword on (path, name) and so stored both forms, which put "Heron" in the category
    list TWICE with its image count split between the two entries.
*/
    Catalog &cat = Catalog::instance();
    cat.commit({rowFor("lr1.nef", {"Heron"}, {"Fauna|Bird|Heron"}),
                rowFor("lr2.nef", {"Heron"}, {"Fauna|Bird|Heron"})});

    int seen = 0, count = -1;
    for (const CatalogKeyword &k : cat.keywords()) {
        if (keywordFold(k.name) == "heron") { ++seen; count = k.count; }
    }
    QCOMPARE(seen, 1);          // one entry, not two
    QCOMPARE(count, 2);         // holding BOTH images, not one each

    /* And the ancestors are ordinary keywords beside it. */
    CatalogQuery q;
    q.keywords = {"Fauna"};
    QCOMPARE(cat.search(q).size(), 2);
}

void tst_catalog::sameLeafUnderTwoParentsIsTwoKeywords()
{
/*
    THE CASE THE SCHEMA 10 REVERSAL IS FOR, and the exact inverse of what stood here
    before it. Under flat identity these two Vancouvers were ONE keyword: the vocabulary
    listed it once with a merged count, and telling them apart needed keyword_context, an
    amber color, a tooltip naming the parents and an exclusion filter. Under path
    identity they are simply two rows.

    A real user vocabulary of 3,975 keywords had 59 names appearing in more than one
    place, so this is the ordinary case rather than a corner of one.
*/
    Catalog &cat = Catalog::instance();
    cat.commit({rowFor("bc.nef", {}, {"Location|Canada|BC|Vancouver"}),
                rowFor("wa.nef", {}, {"Location|USA|Washington|Vancouver"}),
                rowFor("hn.nef", {}, {"Fauna|Bird|Heron"})});

    int vancouvers = 0;
    /*  A LIST, not a set: "the shared ancestor appears once" is the assertion, and a set
        would satisfy it by construction rather than by test. */
    QStringList paths;
    for (const CatalogKeyword &k : cat.keywords()) {
        paths << k.path;
        if (keywordFold(k.name) == "vancouver") {
            ++vancouvers;
            /* One image each, NOT two merged into one entry. */
            QCOMPARE(k.count, 1);
        }
    }
    QCOMPARE(vancouvers, 2);
    QVERIFY(paths.contains("Location|Canada|BC|Vancouver"));
    QVERIFY(paths.contains("Location|USA|Washington|Vancouver"));

    /* The LEAF is kept beside the path for display; the path is the identity. */
    QVERIFY(paths.contains("Location"));            // the shared ancestor, once
    QCOMPARE(paths.count("Location"), 1);

    /* Filtering on one path reaches only its own image. This is what flat identity could
       not do at all. */
    CatalogQuery q;
    q.keywords = {"Location|Canada|BC|Vancouver"};
    QCOMPARE(cat.search(q), QStringList{imagePath("bc.nef")});

    /* And an ANCESTOR still reaches everything beneath it, by plain equality, because
       every image is linked to every prefix. */
    q.keywords = {"Location"};
    QCOMPARE(cat.search(q).size(), 2);
    q.keywords = {"Fauna|Bird"};
    QCOMPARE(cat.search(q), QStringList{imagePath("hn.nef")});
}

void tst_catalog::keywordAuditReportsDriftWhenTheLinksAreWrong()
{
/*
    THE AUDIT BEHIND Help > Diagnostics > Keywords diagnostics, and what it has to be able
    to see: the drift schema 11 and schema 12 both repaired, which nothing detected at the
    time and which surfaced months later as two panels quoting different counts.

    THE LINKS ARE BROKEN BY SQL RATHER THAN BY A COMMIT, deliberately. Catalog::commit now
    derives them from the text and cannot produce a mismatch (see the test above), so the
    only honest way to build the state the audit exists to find is to corrupt the table
    directly -- which is also exactly what the reported libraries held: correct text,
    correct stamps, wrong links, and a rescan that changes nothing because the stamps
    match.
*/
    Catalog &cat = Catalog::instance();
    QVERIFY(cat.isAvailable());

    CatalogRow a = rowFor("audit_a.jpg", {"Heron"}, {"Fauna|Bird|Heron"});
    CatalogRow b = rowFor("audit_b.jpg", {"Vole"}, {"Fauna|Mammal|Vole"});
    cat.commit({a, b});

    KeywordAudit clean = cat.keywordAudit();
    QVERIFY(clean.available);
    QCOMPARE(clean.imagesWithText, 2);
    QCOMPARE(clean.sampled, 2);
    QCOMPARE(clean.drifted, 0);
    QCOMPARE(clean.missingLinks, 0);
    QCOMPARE(clean.extraLinks, 0);
    QVERIFY(clean.examples.isEmpty());

    /*  Take one image's deepest link away. Its text still says Fauna|Bird|Heron, so the
        expansion the audit recomputes carries a path the links do not. */
    QSqlQuery q(CacheDb::instance().db());
    QVERIFY(q.exec("DELETE FROM image_keyword WHERE keyword_id ="
                   " (SELECT id FROM keyword WHERE pathfold = 'fauna|bird|heron')"));

    KeywordAudit drifted = cat.keywordAudit();
    QCOMPARE(drifted.drifted, 1);
    QCOMPARE(drifted.missingLinks, 1);
    QCOMPARE(drifted.extraLinks, 0);
    QCOMPARE(drifted.examples.size(), 1);
    QVERIFY(drifted.examples.first().contains("audit_a.jpg"));
    QVERIFY(drifted.examples.first().contains("fauna|bird|heron"));

    /*  And the other direction: a link to a keyword the image's text does not carry, which
        is the half that made one library's image claim a keyword belonging to another
        picture entirely. */
    QVERIFY(q.exec("INSERT INTO image_keyword (image_id, keyword_id)"
                   " SELECT i.id, k.id FROM image i, keyword k"
                   " WHERE i.path LIKE '%audit_b.jpg' AND k.pathfold = 'fauna|bird'"));

    KeywordAudit both = cat.keywordAudit();
    QCOMPARE(both.drifted, 2);
    QCOMPARE(both.missingLinks, 1);
    QCOMPARE(both.extraLinks, 1);

    /*  sampleLimit caps the DRIFT check only -- the whole-table counts above it are not
        sampled and must still be right. */
    KeywordAudit capped = cat.keywordAudit(1);
    QCOMPARE(capped.sampled, 1);
    QCOMPARE(capped.imagesWithText, 2);
}

void tst_catalog::excludeKeywordSeparatesTwoPlaces()
{
/*
    EXCLUSION OUTLIVED THE AMBIGUITY IT WAS BUILT FOR. Under flat identity this was the
    only way to tell two Vancouvers apart; path identity does that on its own now. But
    excluding a BRANCH is still the only way to say "everything under Location except the
    American one", which is a question a tree raises rather than answers -- so the
    mechanism stays and this case now pins it on paths.
*/
    Catalog &cat = Catalog::instance();
    cat.commit({rowFor("x-bc.nef", {}, {"Location|Canada|BC|Vancouver"}),
                rowFor("x-wa.nef", {}, {"Location|USA|Washington|Vancouver"})});

    CatalogQuery q;
    q.keywords = {"Location"};                      // the shared ancestor
    QCOMPARE(cat.search(q).size(), 2);

    q.excludeKeywords = {"Location|USA"};
    QCOMPARE(cat.search(q), QStringList{imagePath("x-bc.nef")});

    q.excludeKeywords = {"Location|Canada"};
    QCOMPARE(cat.search(q), QStringList{imagePath("x-wa.nef")});

    /* Excluding something no image carries changes nothing -- an exclusion subtracts,
       so an empty subtraction is not an empty result. */
    q.excludeKeywords = {"Location|Mexico"};
    QCOMPARE(cat.search(q).size(), 2);
}

void tst_catalog::textSearchHonoursOrAndNot()
{
/*
    The shared grammar (Utilities/searchterms.h). These are the queries that used to mean
    different things in the two search boxes -- to the datamodel's contains(), "heron OR
    eagle" was one literal string.
*/
    Catalog &cat = Catalog::instance();
    CatalogRow a = rowFor("t-heron.nef", {"Heron"});
    a.title = "Low tide";
    CatalogRow b = rowFor("t-eagle.nef", {"Eagle"});
    b.title = "High tide";
    cat.commit({a, b});

    CatalogQuery q;
    q.text = "heron OR eagle";
    QCOMPARE(cat.search(q).size(), 2);

    q.text = "tide -heron";
    QCOMPARE(cat.search(q), QStringList{imagePath("t-eagle.nef")});

    q.text = "tide NOT eagle";
    QCOMPARE(cat.search(q), QStringList{imagePath("t-heron.nef")});

    /* An all-negative query has no positive to subtract from, which FTS5's own NOT
       operator cannot express -- Catalog::search applies it as a separate NOT EXISTS. */
    q.text = "-heron";
    QCOMPARE(cat.search(q), QStringList{imagePath("t-eagle.nef")});

    q.text = "\"low tide\"";
    QCOMPARE(cat.search(q), QStringList{imagePath("t-heron.nef")});
}

void tst_catalog::subtreeCountRespectsTheSeparator()
{
/*
    WHAT THE RETAG DIALOG PROMISES. Renaming a keyword offers "This folder (N)" and
    "Everywhere (M)", and those numbers have to be the number of images the operation then
    rewrites -- a dialog that over-counts asks the user to approve work that does not
    happen, and one that under-counts changes files it did not mention.

    THE COUNT IS A PREFIX RANGE, the only one in the codebase, because "how many images
    are at or beneath this keyword" is the one keyword question plain equality cannot
    answer. The range is half-open on pathfold:

        pathfold = p  OR  (pathfold >= p||'|'  AND  pathfold < p||'}')

    '}' is one past '|'. THE SEPARATOR IS THE WHOLE POINT: without it the range from
    "fauna" would also cover "faunal" and "fauna zoo", so a rename would report -- and
    the matching keywordIsDescendant would skip -- a different set. The two must agree,
    and this pins the SQL half.
*/
    Catalog &cat = Catalog::instance();
    cat.commit({
        rowFor("k1.nef", {}, {"Fauna|Bird|Heron"}),
        rowFor("k2.nef", {}, {"Fauna|Bird|Eagle"}),
        rowFor("k3.nef", {}, {"Fauna|Mammal|Otter"}),
        /*  The trap: a sibling whose name STARTS WITH the one being counted. A bare
            prefix range would swallow it. */
        rowFor("k4.nef", {}, {"Fauna|Birdsong"}),
        rowFor("k5.nef", {}, {"Flora|Fern"}),
    });

    QCOMPARE(cat.imagesUnderKeyword("Fauna"), 4);           // everything but Flora
    QCOMPARE(cat.imagesUnderKeyword("Fauna|Bird"), 2);      // Heron + Eagle, NOT Birdsong
    QCOMPARE(cat.imagesUnderKeyword("Fauna|Birdsong"), 1);
    QCOMPARE(cat.imagesUnderKeyword("Fauna|Bird|Heron"), 1);
    QCOMPARE(cat.imagesUnderKeyword("Flora"), 1);

    /*  A keyword nothing carries, and a keyword that does not exist: zero, not an error
        and not everything. */
    QCOMPARE(cat.imagesUnderKeyword("Fauna|Bird|Wren"), 0);
    QCOMPARE(cat.imagesUnderKeyword(""), 0);

    /*  AND THE IN-MEMORY TEST AGREES WITH THE SQL, which is the pairing that matters:
        one decides what the dialog says, the other decides what the retag rewrites. */
    QVERIFY(keywordIsDescendant(keywordFold("Fauna|Bird|Heron"), keywordFold("Fauna|Bird")));
    QVERIFY(!keywordIsDescendant(keywordFold("Fauna|Birdsong"), keywordFold("Fauna|Bird")));

    /*  Folder scope is a narrowing of the same query, so a folder that holds them all
        gives the same answer and one that holds none gives zero. */
    QCOMPARE(cat.imagesUnderKeyword("Fauna", QDir(tmp.path()).path()), 4);
    QCOMPARE(cat.imagesUnderKeyword("Fauna", "/nowhere"), 0);
}

void tst_catalog::waitQueuedCommitsSeesPooledCommit()
{
/*
    READ-YOUR-WRITES ACROSS THE POOL. MW::restampCatalogAfterOwnWrite commits an edited
    row on a pool thread, and the keyword counts read straight after a rename raced it:
    a renamed keyword showed no images. The task is registered BEFORE it is queued, so a
    waiter that runs before the pool has even started it still waits. The task here is
    held at a gate until the waiter is blocked, which is exactly the case a cheap query
    under the catalog mutex does not cover.
*/
    Catalog &cat = Catalog::instance();
    QVERIFY(cat.waitQueuedCommits(0));                  // nothing queued: no wait

    QSemaphore gate;
    cat.beginQueuedCommit();
    QThreadPool::globalInstance()->start([&cat, &gate, this] {
        gate.acquire();                                 // not started until released
        cat.commit({rowFor("q1.nef", {}, {"Queued|Late"})});
        cat.endQueuedCommit();
    });

    QVERIFY(!cat.waitQueuedCommits(50));                // still outstanding: times out
    gate.release();
    QVERIFY(cat.waitQueuedCommits(5000));

    bool found = false;
    for (const CatalogKeyword &k : cat.keywords())
        if (k.path == "Queued|Late" && k.count == 1) found = true;
    QVERIFY(found);
}

void tst_catalog::versionNineFileRebuildsPathKeyedKeywords()
{
/*
    THE ORDINARY MIGRATION, as against the v3 fixture's carry-forward corner: a file
    written by a recent Winnow, which HAS image.keywordpaths and image.keywords_literal
    because schema 7 added them. Schema 10 rebuilds a path-keyed vocabulary from those two
    columns alone, re-reading no files -- schema 4's own trick, run backwards.

    Rather than hand-build a version 9 file column by column (schema 7 alone added three
    columns to a table that already had forty), this lets the current code create one and
    then stamps it back to 9 with its keyword tables emptied, which is the same shape a
    real version 9 file has: image rows carrying the verbatim keyword text, and a keyword
    vocabulary that has to be derived from them.
*/
    QTemporaryDir v9Dir;
    QVERIFY(v9Dir.isValid());
    const QString dbPath = QDir(v9Dir.path()).absoluteFilePath("index.db");

    /* Build a current file and populate it through the ordinary write path, so the
       verbatim columns hold exactly what a real index holds. */
    CacheDb::instance().setPath(dbPath);
    Catalog &cat = Catalog::instance();
    QVERIFY(cat.isAvailable());
    cat.commit({rowFor("bc.nef",  {"Vancouver"}, {"Location|Canada|BC|Vancouver"}),
                rowFor("wa.nef",  {"Vancouver"}, {"Location|USA|WA|Vancouver"}),
                rowFor("flat.nef", {"Sooke", "Beach"}, {})});

    /* Now put it back to 9: empty the derived tables and drop the version, leaving only
       the verbatim per-image text for the rebuild to work from. */
    {
        QSqlDatabase db = CacheDb::instance().db();
        QSqlQuery q(db);
        QVERIFY(q.exec("DELETE FROM image_keyword"));
        QVERIFY(q.exec("DELETE FROM keyword"));
        QVERIFY(q.exec("DROP INDEX IF EXISTS keyword_pathkey"));
        QVERIFY(q.exec("CREATE UNIQUE INDEX IF NOT EXISTS keyword_namekey"
                       " ON keyword(namefold)"));
        QVERIFY(q.exec("DROP TABLE IF EXISTS vocab"));
        /*  Schema 13 added devpreview.demoted. The sandbox file was created at the
            CURRENT schema, so it already has that column, and leaving it would make
            v13's ALTER run against a table that already has it -- which fails, and a
            failed migration is moved aside, so this test would then assert against a
            fresh empty index and prove nothing. See the maintenance note in
            migrationCollapsesDoubledPathSeparators. */
        QVERIFY(q.exec("ALTER TABLE devpreview DROP COLUMN demoted"));
        QVERIFY(q.exec("PRAGMA user_version = 9"));
    }
    /*  NOT Catalog::clear() here, which deletes every image row -- the very text the
        migration has to rebuild from. Only the connection is dropped. */
    CacheDb::instance().closeThisThread();

    /* Reopening runs the migration. setPath early-returns when handed the path it
       already holds, so it is pointed elsewhere first to force a genuine reopen. */
    CacheDb::instance().setPath(QDir(v9Dir.path()).absoluteFilePath("other.db"));
    CacheDb::instance().setPath(dbPath);
    QVERIFY2(cat.isAvailable(), "a version 9 file must migrate, not be moved aside");

    {
        QSqlDatabase db = CacheDb::instance().db();
        QSqlQuery q(db);
        QVERIFY(q.exec("PRAGMA user_version") && q.next());
        QCOMPARE(q.value(0).toInt(), CacheDb::schemaVersion());

        QVERIFY(q.exec("SELECT path FROM keyword ORDER BY pathfold"));
        QStringList paths;
        while (q.next()) paths << q.value(0).toString();

        /* Every ancestor prefix, once each, from two branches that share a root. */
        QVERIFY(paths.contains("Location"));
        QVERIFY(paths.contains("Location|Canada"));
        QVERIFY(paths.contains("Location|Canada|BC"));
        QVERIFY(paths.contains("Location|Canada|BC|Vancouver"));
        QVERIFY(paths.contains("Location|USA|WA|Vancouver"));
        QCOMPARE(paths.count("Location"), 1);

        /* THE LIGHTROOM DOUBLE, through the migration rather than through a commit: the
           dc:subject leaf "Vancouver" was consumed by the path that ends in it, so there
           is no root-level "Vancouver" beside the two real ones. */
        QVERIFY2(!paths.contains("Vancouver"), "the flat leaf must be consumed");

        /* A file with no hierarchy at all keeps its keywords, as depth-1 paths. */
        QVERIFY(paths.contains("Sooke"));
        QVERIFY(paths.contains("Beach"));

        /* keyword_context is retired rather than dropped. */
        QVERIFY(q.exec("SELECT COUNT(*) FROM keyword_context") && q.next());
        QCOMPARE(q.value(0).toInt(), 0);

        /* And the AUTHORED vocabulary was seeded from the observed one, with its parent
           links wired -- so the Keywords dock opens on the user's own hierarchy rather
           than on an empty tree. */
        QVERIFY(q.exec("SELECT COUNT(*) FROM vocab") && q.next());
        QCOMPARE(q.value(0).toInt(), paths.size());
        QVERIFY(q.exec("SELECT c.path FROM vocab c JOIN vocab p ON p.id = c.parent"
                       " WHERE p.pathfold = 'location|canada'") && q.next());
        QCOMPARE(q.value(0).toString(), QString("Location|Canada|BC"));
        QVERIFY(q.exec("SELECT COUNT(*) FROM vocab WHERE parent IS NULL") && q.next());
        QCOMPARE(q.value(0).toInt(), 3);    // Location, Sooke, Beach
    }

    /* Point the shared database back at the sandbox -- see the note in the version 3
       case for why this cannot be left to DevPreviewCache::setCacheDir. */
    CacheDb::instance().closeThisThread();
    CacheDb::instance().setPath(QDir(cacheTmp.path()).absoluteFilePath("index.db"));
}

void tst_catalog::schema28RereadsOnlyBlankAndUncalibrated()
{
/*
    Schema 28 resolves "Uncalibrated" (Metadata/colorspaces.h), so only the rows whose
    color space it can change -- blank (0) and Uncalibrated (9) -- go stale; an sRGB or
    Adobe RGB row keeps its stamp and is not re-read.
*/
    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    const QString dbPath = QDir(dir.path()).absoluteFilePath("index.db");
    CacheDb::instance().setPath(dbPath);
    Catalog &cat = Catalog::instance();
    QVERIFY(cat.isAvailable());

    QVector<CatalogRow> rows;
    const QList<int> spaces{0, 1, 2, 9};
    for (int cs : spaces) {
        CatalogRow r = rowFor(QString("cs%1.arw").arg(cs));
        r.colorSpace = cs;
        rows << r;
    }
    QCOMPARE(cat.commit(rows), 4);
    {
        QSqlDatabase db = CacheDb::instance().db();
        QSqlQuery q(db);
        QVERIFY(q.exec("PRAGMA user_version = 27"));
    }
    CacheDb::instance().closeThisThread();
    CacheDb::instance().setPath(QDir(dir.path()).absoluteFilePath("other.db"));
    CacheDb::instance().setPath(dbPath);
    QVERIFY2(cat.isAvailable(), "a version 27 file must migrate, not be moved aside");

    QSqlDatabase db = CacheDb::instance().db();
    QSqlQuery q(db);
    QVERIFY(q.exec("SELECT colorspace, srcmtime FROM image ORDER BY colorspace"));
    QHash<int, qint64> stamp;
    while (q.next()) stamp.insert(q.value(0).toInt(), q.value(1).toLongLong());
    QCOMPARE(stamp.size(), 4);
    QCOMPARE(stamp.value(0), qint64(-1));
    QCOMPARE(stamp.value(9), qint64(-1));
    QVERIFY(stamp.value(1) != -1);
    QVERIFY(stamp.value(2) != -1);
    q.finish();
    CacheDb::instance().closeThisThread();
    CacheDb::instance().setPath(QDir(cacheTmp.path()).absoluteFilePath("index.db"));
}

void tst_catalog::schema29DropsWideGamutThumbs()
{
/*
    Schema 29: thumbnails are now converted to sRGB from the file's profile, so the
    cached thumbnail of every image the catalog knows to be wide-gamut (Adobe RGB here)
    is dropped to be rebuilt. sRGB (1), unknown (0) and Uncalibrated (9) convert as
    before, so theirs are kept.
*/
    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    const QString dbPath = QDir(dir.path()).absoluteFilePath("index.db");
    CacheDb::instance().setPath(dbPath);
    Catalog &cat = Catalog::instance();
    QVERIFY(cat.isAvailable());

    QVector<CatalogRow> rows;
    const QList<int> spaces{0, 1, 2, 9};
    for (int cs : spaces) {
        CatalogRow r = rowFor(QString("cs%1.jpg").arg(cs));
        r.colorSpace = cs;
        rows << r;
    }
    QCOMPARE(cat.commit(rows), 4);
    {
        QSqlDatabase db = CacheDb::instance().db();
        QSqlQuery q(db);
        for (const CatalogRow &r : std::as_const(rows)) {
            q.prepare("INSERT INTO thumb (pathkey, path, folder, jpg) VALUES (?, ?, ?, ?)");
            q.addBindValue(cachePathKey(r.path));
            q.addBindValue(r.path);
            q.addBindValue(r.folder);
            q.addBindValue(QByteArray("x"));
            QVERIFY(q.exec());
        }
        QVERIFY(q.exec("PRAGMA user_version = 28"));
    }
    CacheDb::instance().closeThisThread();
    CacheDb::instance().setPath(QDir(dir.path()).absoluteFilePath("other.db"));
    CacheDb::instance().setPath(dbPath);
    QVERIFY2(cat.isAvailable(), "a version 28 file must migrate, not be moved aside");

    QSqlDatabase db = CacheDb::instance().db();
    QSqlQuery q(db);
    QVERIFY(q.exec("SELECT path FROM thumb"));
    QStringList kept;
    while (q.next()) kept << QFileInfo(q.value(0).toString()).fileName();
    kept.sort();
    QCOMPARE(kept, QStringList({"cs0.jpg", "cs1.jpg", "cs9.jpg"}));
    q.finish();
    CacheDb::instance().closeThisThread();
    CacheDb::instance().setPath(QDir(cacheTmp.path()).absoluteFilePath("index.db"));
}

void tst_catalog::schema31RepairsBinaryTitles()
{
/*
    Schema 31: a title that is the file's own bytes (an iPhone DNG read little-endian,
    a TIFF read at Artist's offset) is blanked and its row re-read, as is a DNG whose
    size is impossible. An ordinary titled row keeps its title and its stamp.
*/
    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    const QString dbPath = QDir(dir.path()).absoluteFilePath("index.db");
    CacheDb::instance().setPath(dbPath);
    Catalog &cat = Catalog::instance();
    QVERIFY(cat.isAvailable());

    QVector<CatalogRow> rows;
    for (const char *name : {"ok.dng", "binary.dng", "huge.dng", "header.tif", "size.dng"})
        rows << rowFor(name);
    QCOMPARE(cat.commit(rows), 5);
    {
        QSqlDatabase db = CacheDb::instance().db();
        QSqlQuery q(db);
        QVERIFY(q.exec("UPDATE image SET title = 'Low tide' WHERE filename = 'ok.dng'"));
        QVERIFY(q.exec("UPDATE image SET title = 'MM' || char(65533) || 'APPLEDNG'"
                       " WHERE filename = 'binary.dng'"));
        QVERIFY(q.exec("UPDATE image SET title = substr(hex(zeroblob(3000)), 1, 6000)"
                       " WHERE filename = 'huge.dng'"));
        QVERIFY(q.exec("UPDATE image SET title = 'II*' WHERE filename = 'header.tif'"));
        QVERIFY(q.exec("UPDATE image SET width = -1609105408 WHERE filename = 'size.dng'"));
        QVERIFY(q.exec("PRAGMA user_version = 30"));
    }
    CacheDb::instance().closeThisThread();
    CacheDb::instance().setPath(QDir(dir.path()).absoluteFilePath("other.db"));
    CacheDb::instance().setPath(dbPath);
    QVERIFY2(cat.isAvailable(), "a version 30 file must migrate, not be moved aside");

    QSqlDatabase db = CacheDb::instance().db();
    QSqlQuery q(db);
    QVERIFY(q.exec("SELECT filename, title, srcmtime FROM image"));
    QHash<QString, QPair<QString, qint64>> got;
    while (q.next())
        got.insert(q.value(0).toString(), {q.value(1).toString(), q.value(2).toLongLong()});
    QCOMPARE(got.size(), 5);
    QCOMPARE(got.value("ok.dng").first, QString("Low tide"));
    QVERIFY(got.value("ok.dng").second != -1);
    for (const char *name : {"binary.dng", "huge.dng", "header.tif"}) {
        QVERIFY2(got.value(name).first.isEmpty(), name);
        QCOMPARE(got.value(name).second, qint64(-1));
    }
    QCOMPARE(got.value("size.dng").second, qint64(-1));
    q.finish();
    CacheDb::instance().closeThisThread();
    CacheDb::instance().setPath(QDir(cacheTmp.path()).absoluteFilePath("index.db"));
}

void tst_catalog::schema36RereadsMisshapenNefs()
{
/*
    Schema 36: image.previewturn (Metadata/previewturn.h) is stored and read back, and
    the NEFs whose cached thumbnail's shape disagrees with the sensor turned by the
    stored orientation -- the Nikon Capture-rotated ones -- lose their thumbnail and
    their stamp, and a NEF with no thumbnail to judge is re-read. A NEF whose
    thumbnail agrees, and a JPEG that disagrees, are left.
*/
    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    const QString dbPath = QDir(dir.path()).absoluteFilePath("index.db");
    CacheDb::instance().setPath(dbPath);
    Catalog &cat = Catalog::instance();
    QVERIFY(cat.isAvailable());

    struct Case { const char *name; int orientation; int tw, th; bool repaired; };
    const QList<Case> cases {
        {"upright.nef",  1, 256, 171, false},
        {"nc.nef",       1, 171, 256, true},    // previews turned, EXIF still 1
        {"sidecar.nef",  8, 256, 171, true},    // ... and turned again by a sidecar 8
        {"portrait.nef", 6, 171, 256, false},
        {"shape.jpg",    1, 171, 256, false},   // not a NEF: StaleThumb's business
        {"unthumbed.nef", 1,  0,   0, true},    // no thumbnail to judge: re-read
    };
    QVector<CatalogRow> rows;
    for (const Case &c : cases) {
        CatalogRow r = rowFor(c.name);
        r.width = 3000;
        r.height = 2000;
        r.orientation = c.orientation;
        r.previewTurn = QByteArray(c.name) == "nc.nef" ? 270 : 0;
        rows << r;
    }
    QCOMPARE(cat.commit(rows), int(cases.size()));
    {
        QSqlDatabase db = CacheDb::instance().db();
        QSqlQuery q(db);
        QVERIFY(q.exec("SELECT previewturn FROM image WHERE filename = 'nc.nef'"));
        QVERIFY(q.next());
        QCOMPARE(q.value(0).toInt(), 270);
        for (int i = 0; i < cases.size(); ++i) {
            if (cases[i].tw == 0) continue;
            q.prepare("INSERT INTO thumb (pathkey, path, folder, jpg, w, h)"
                      " VALUES (?, ?, ?, ?, ?, ?)");
            q.addBindValue(cachePathKey(rows[i].path));
            q.addBindValue(rows[i].path);
            q.addBindValue(rows[i].folder);
            q.addBindValue(QByteArray("x"));
            q.addBindValue(cases[i].tw);
            q.addBindValue(cases[i].th);
            QVERIFY(q.exec());
        }
        QVERIFY(q.exec("PRAGMA user_version = 35"));
    }
    CacheDb::instance().closeThisThread();
    CacheDb::instance().setPath(QDir(dir.path()).absoluteFilePath("other.db"));
    CacheDb::instance().setPath(dbPath);
    QVERIFY2(cat.isAvailable(), "a version 35 file must migrate, not be moved aside");

    QSqlDatabase db = CacheDb::instance().db();
    QSqlQuery q(db);
    for (const Case &c : cases) {
        q.prepare("SELECT i.srcmtime, (SELECT count(*) FROM thumb t"
                  " WHERE t.pathkey = i.pathkey) FROM image i WHERE i.filename = ?");
        q.addBindValue(QString(c.name));
        QVERIFY(q.exec() && q.next());
        QCOMPARE(q.value(0).toLongLong() == -1, c.repaired);
        QCOMPARE(q.value(1).toInt(), c.repaired || c.tw == 0 ? 0 : 1);
    }
    q.finish();
    CacheDb::instance().closeThisThread();
    CacheDb::instance().setPath(QDir(cacheTmp.path()).absoluteFilePath("index.db"));
}

void tst_catalog::migrationStoresCaptureAsTheWallClock()
{
/*
    Schema 16: captured was the true instant (toSecsSinceEpoch in the indexing Mac's
    zone); it becomes the camera's wall clock read as UTC. 23:30 is the case that
    mattered -- west of Greenwich the old SQL read it in UTC and filed it under the
    NEXT day. A current file is stamped back to 15 with the old encoding written in.
*/
    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    const QString dbPath = QDir(dir.path()).absoluteFilePath("index.db");

    const QDateTime shot(QDate(2024, 6, 15), QTime(23, 30));    // local, as EXIF parses
    CatalogRow r = rowFor("late.nef");
    r.captured = shot;

    CacheDb::instance().setPath(dbPath);
    Catalog &cat = Catalog::instance();
    QVERIFY(cat.isAvailable());
    cat.commit({r});
    {
        QSqlDatabase db = CacheDb::instance().db();
        QSqlQuery q(db);
        QVERIFY(q.exec(QString("UPDATE image SET captured = %1")
                           .arg(shot.toSecsSinceEpoch())));
        QVERIFY(q.exec("PRAGMA user_version = 15"));
    }
    CacheDb::instance().closeThisThread();
    CacheDb::instance().setPath(QDir(dir.path()).absoluteFilePath("other.db"));
    CacheDb::instance().setPath(dbPath);
    QVERIFY2(cat.isAvailable(), "a version 15 file must migrate, not be moved aside");

    {
        QSqlDatabase db = CacheDb::instance().db();
        QSqlQuery q(db);
        QVERIFY(q.exec("PRAGMA user_version") && q.next());
        QCOMPARE(q.value(0).toInt(), CacheDb::schemaVersion());
        QVERIFY(q.exec("SELECT captured FROM image") && q.next());
        QCOMPARE(q.value(0).toLongLong(), Catalog::wallClockSecs(shot));
    }

    /* The fields the file records, in both the category SQL and the row read back. */
    QCOMPARE(cat.categoryItems(G::DayColumn).value("15"), 1);
    QCOMPARE(cat.categoryItems(G::MonthColumn).value("6"), 1);
    QCOMPARE(cat.mostRecentCaptureDate(), QDate(2024, 6, 15));
    const QVector<CatalogRow> rows = cat.searchRows(CatalogQuery(), 0);
    QCOMPARE(rows.size(), 1);
    QCOMPARE(rows.first().captured, shot);

    CacheDb::instance().closeThisThread();
    CacheDb::instance().setPath(QDir(cacheTmp.path()).absoluteFilePath("index.db"));
}

void tst_catalog::linksFollowTheTextEvenWhenTheExpansionDisagrees()
{
/*
    ONE SOURCE OF TRUTH PER COMMIT, and this is the case that proved it was needed.

    A CatalogRow carries the keywords THREE ways: keywordsLiteral and keywordPaths, which
    are stored verbatim on the image row, and keywords, which is their prefix expansion and
    used to be what image_keyword was built from. Two sources for one fact, and they drift:
    keywords is read out of the datamodel's G::KeywordsAllColumn, and a row committed while
    that column was stale or half-written stored text saying one thing and links saying
    another. On the author's library an image whose text carried
    "Location|New Zealand|Castlepoint" had no link to it, so the Filters panel counted four
    images and the Keywords dock counted one. Schema 12 repaired a library-wide instance of
    exactly that, and it came back -- a repair cannot outrun a writer that keeps producing
    it.

    SO THE ROW IS COMMITTED WITH A DELIBERATELY WRONG keywords FIELD. If the links follow
    it, they are wrong; they must follow the text instead, and be its full prefix
    expansion.
*/
    Catalog &cat = Catalog::instance();
    QVERIFY(cat.isAvailable());

    CatalogRow r = rowFor("truck.jpg", {"Castlepoint"},
                          {"Location|New Zealand|Castlepoint", "Thing|Toy"});
    /*  What a stale G::KeywordsAllColumn looks like: a plausible subset, missing the
        branch the image actually carries. */
    r.keywords = QStringList{"Thing", "Thing|Toy"};
    cat.commit({r});

    QSqlQuery q(CacheDb::instance().db());
    QVERIFY(q.exec("SELECT k.path FROM image_keyword ik"
                   " JOIN keyword k ON k.id = ik.keyword_id"
                   " JOIN image i   ON i.id = ik.image_id"
                   " WHERE i.path LIKE '%truck.jpg' ORDER BY k.pathfold"));
    QStringList links;
    while (q.next()) links << q.value(0).toString();

    QCOMPARE(links, QStringList({"Location", "Location|New Zealand",
                                 "Location|New Zealand|Castlepoint",
                                 "Thing", "Thing|Toy"}));

    /*  And the count the Keywords dock reads now agrees with the text the Filters panel
        counts -- the two numbers that disagreed in the report. */
    QCOMPARE(cat.imagesUnderKeyword("Location|New Zealand|Castlepoint"), 1);
}

void tst_catalog::existingKeywordLinksToItsOwnRow()
{
/*
    THE CAUSE OF THE LINK DRIFT schema 12 repaired and schema 15 repaired again.

    A keyword that ALREADY EXISTS, and that this session's memo has not seen, is the
    ordinary case: it is every keyword of every image on the first commit after a launch.
    The insert's ON CONFLICT DO NOTHING fires, and lastInsertId() then reports the
    connection's PREVIOUS insert -- the image row just written -- rather than nothing.
    keywordIdLocked trusted it, so the image was linked to whichever keyword row happened
    to have its image's id, and the memo kept that for the session.

    Decoy rows take the low ids so the stale rowid (the image's id, 1 on a cleared table)
    lands on a keyword that exists but that the image does not carry.
*/
    Catalog &cat = Catalog::instance();
    QVERIFY(cat.isAvailable());

    QSqlQuery q(CacheDb::instance().db());
    for (const char *k : {"Decoy A", "Decoy B", "Decoy C", "Fauna", "Fauna|Fish"}) {
        const QString path = QString::fromUtf8(k);
        const QString leaf = path.section('|', -1);
        q.prepare("INSERT INTO keyword (name, namefold, path, pathfold)"
                  " VALUES (?, ?, ?, ?)");
        q.addBindValue(leaf);
        q.addBindValue(leaf.toCaseFolded());
        q.addBindValue(path);
        q.addBindValue(path.toCaseFolded());
        QVERIFY2(q.exec(), qPrintable(q.lastError().text()));
    }

    cat.commit({rowFor("fish1.jpg", {}, {"Fauna|Fish"}),
                rowFor("fish2.jpg", {}, {"Fauna|Fish"})});

    for (const char *name : {"fish1.jpg", "fish2.jpg"}) {
        QVERIFY(q.exec(QString("SELECT k.path FROM image_keyword ik"
                               " JOIN keyword k ON k.id = ik.keyword_id"
                               " JOIN image i   ON i.id = ik.image_id"
                               " WHERE i.path LIKE '%%1' ORDER BY k.pathfold")
                           .arg(QString::fromUtf8(name))));
        QStringList links;
        while (q.next()) links << q.value(0).toString();
        QCOMPARE(links, QStringList({"Fauna", "Fauna|Fish"}));
    }
    QCOMPARE(cat.imagesUnderKeyword("Fauna|Fish"), 2);
}

void tst_catalog::versionTwelveRepairsDriftedLinksAndLeavesTheVocabularyAlone()
{
/*
    THE THIRD DATA REPAIR, and the case that made it necessary: an index whose
    image_keyword links no longer match the text they are derived from. On the author's
    library 179 of a 300-image sample disagreed -- 1,285 links missing and 689 belonging
    to some other picture -- which made the Filters panel (counting the datamodel, built
    from the text) and the Keywords dock (counting the links) report different numbers for
    the same keyword: 574 images against 1.

    A RESCAN CANNOT FIX IT, which is why this is a migration. The text is correct and the
    files are untouched, so every freshness stamp still matches and Catalog::commit skips
    the row. The user reported precisely that: "I did a new scan - no change."

    THE SECOND HALF OF THIS TEST IS THE HALF THAT WILL SAVE SOMEONE. rebuildPathKeyedKeywords
    also SEEDS the authored vocabulary, additively, so that a first-ever index opens the
    Keywords dock on the user's own hierarchy. Run again as part of a repair that would push
    every observed path back into the vocabulary -- including the mis-parented ones
    ("Buoy|Thing") the user has since spent an afternoon filing away. Links are DERIVED and
    may be rebuilt at will; the vocabulary is AUTHORED and may not. So the repair passes
    seedVocab = false, and this pins it.
*/
    QTemporaryDir v11Dir;
    QVERIFY(v11Dir.isValid());
    const QString dbPath = QDir(v11Dir.path()).absoluteFilePath("index.db");

    CacheDb::instance().setPath(dbPath);
    Catalog &cat = Catalog::instance();
    QVERIFY(cat.isAvailable());
    cat.commit({rowFor("a.nef", {"Heron"}, {"Fauna|Bird|Heron"}),
                rowFor("b.nef", {"Rain"},  {"Thing|Rain"})});

    /*  Drift the links exactly the way the real index had drifted: drop most of them and
        attach one that belongs to nothing in this image. Then stamp back to 11, leaving
        the verbatim text -- which is correct -- for the repair to work from. */
    {
        QSqlDatabase db = CacheDb::instance().db();
        QSqlQuery q(db);
        QVERIFY(q.exec("DELETE FROM image_keyword"));
        QVERIFY(q.exec("INSERT INTO keyword (name, namefold, path, pathfold, parent)"
                       " VALUES ('People','people','People','people',NULL)"));
        QVERIFY(q.exec("INSERT INTO image_keyword (image_id, keyword_id)"
                       " SELECT (SELECT id FROM image WHERE path LIKE '%a.nef'),"
                       "        (SELECT id FROM keyword WHERE pathfold='people')"));

        /*  A vocabulary the user has curated: it holds Fauna|Bird and NOT the junk path.
            If the repair seeds, "Thing|Rain" and "Thing" reappear here. */
        QVERIFY(q.exec("DELETE FROM vocab"));
        QVERIFY(q.exec("INSERT INTO vocab (name, namefold, path, pathfold, parent)"
                       " VALUES ('Fauna','fauna','Fauna','fauna',NULL)"));
        /*  Schema 13 added devpreview.demoted. The sandbox file was created at the
            CURRENT schema, so it already has that column, and leaving it would make
            v13's ALTER run against a table that already has it -- which fails, and a
            failed migration is moved aside, so this test would then assert against a
            fresh empty index and prove nothing. See the maintenance note in
            migrationCollapsesDoubledPathSeparators. */
        QVERIFY(q.exec("ALTER TABLE devpreview DROP COLUMN demoted"));
        QVERIFY(q.exec("PRAGMA user_version = 11"));
    }
    CacheDb::instance().closeThisThread();

    CacheDb::instance().setPath(QDir(v11Dir.path()).absoluteFilePath("other.db"));
    CacheDb::instance().setPath(dbPath);
    QVERIFY2(cat.isAvailable(), "a version 11 file must migrate, not be moved aside");

    {
        QSqlDatabase db = CacheDb::instance().db();
        QSqlQuery q(db);
        QVERIFY(q.exec("PRAGMA user_version") && q.next());
        QCOMPARE(q.value(0).toInt(), CacheDb::schemaVersion());

        /*  a.nef is linked to its whole prefix expansion again, and NOT to the stray. */
        QVERIFY(q.exec("SELECT k.path FROM image_keyword ik"
                       " JOIN keyword k ON k.id = ik.keyword_id"
                       " JOIN image i   ON i.id = ik.image_id"
                       " WHERE i.path LIKE '%a.nef' ORDER BY k.pathfold"));
        QStringList links;
        while (q.next()) links << q.value(0).toString();
        QCOMPARE(links, QStringList({"Fauna", "Fauna|Bird", "Fauna|Bird|Heron"}));

        /*  THE VOCABULARY IS UNTOUCHED. Exactly what the user authored, and nothing the
            repair happened to observe. */
        QVERIFY(q.exec("SELECT path FROM vocab ORDER BY pathfold"));
        QStringList vocab;
        while (q.next()) vocab << q.value(0).toString();
        QCOMPARE(vocab, QStringList({"Fauna"}));
    }
}

void tst_catalog::migrationFromVersionThreeMergesKeywords()
{
/*
    An EXISTING catalog must migrate in place rather than being rebuilt: rebuilding means
    re-parsing a whole library to recover facts the database already holds.

    A version 3 file is built here by hand, in the shape schema 3 actually wrote -- one
    keyword row per hierarchy NODE with its path, PLUS a path-less row for the flat
    dc:subject leaf, with the image linked to all of them. After migration that image must
    have exactly the same keyword VOCABULARY, with the duplicate leaf merged away.

    IT IS ALSO THE CARRY-FORWARD PROOF, and that is why the numbers below did not change
    when schema 10 rebuilt the vocabulary from image.keywordpaths. This fixture predates
    schema 7, so its image row gets keywordpaths = '' and keywords_literal = '' by DEFAULT
    and has NOTHING for schema 10 to rebuild from. A rebuild that read only those columns
    would leave this image with no keywords at all -- silently -- and the honest-looking
    fix would be to edit the expectations here, which would be papering over real data
    loss. Instead the migration snapshots the existing links first and promotes their
    names to depth-1 paths, so the vocabulary survives, flat, which is all this row ever
    recorded. The stamp reset is what upgrades it to real hierarchy when it is next seen.
*/
    /* A separate database, so the migration is exercised from 3 and not from scratch. */
    QTemporaryDir v3Dir;
    QVERIFY(v3Dir.isValid());
    const QString dbPath = QDir(v3Dir.path()).absoluteFilePath("index.db");

    {
        QSqlDatabase db = QSqlDatabase::addDatabase("QSQLITE", "v3fixture");
        db.setDatabaseName(dbPath);
        QVERIFY(db.open());
        QSqlQuery q(db);
        QVERIFY(q.exec("CREATE TABLE image (id INTEGER PRIMARY KEY, pathkey TEXT NOT NULL,"
                       " path TEXT NOT NULL, folder TEXT NOT NULL, vol TEXT NOT NULL"
                       " DEFAULT '', filename TEXT NOT NULL DEFAULT '', ext TEXT NOT NULL"
                       " DEFAULT '', srcsize INTEGER NOT NULL DEFAULT 0, srcmtime INTEGER"
                       " NOT NULL DEFAULT 0, sidecarmtime INTEGER NOT NULL DEFAULT 0,"
                       " indexed INTEGER NOT NULL DEFAULT 0, live INTEGER NOT NULL"
                       " DEFAULT 1, captured INTEGER, rating INTEGER NOT NULL DEFAULT 0,"
                       " label TEXT NOT NULL DEFAULT '', pick INTEGER NOT NULL DEFAULT 0,"
                       " title TEXT NOT NULL DEFAULT '', creator TEXT NOT NULL DEFAULT '',"
                       " copyright TEXT NOT NULL DEFAULT '', make TEXT NOT NULL DEFAULT '',"
                       " model TEXT NOT NULL DEFAULT '', lens TEXT NOT NULL DEFAULT '',"
                       " iso INTEGER NOT NULL DEFAULT 0, aperture REAL NOT NULL DEFAULT 0,"
                       " shutter REAL NOT NULL DEFAULT 0, focallength REAL NOT NULL"
                       " DEFAULT 0, width INTEGER NOT NULL DEFAULT 0, height INTEGER NOT"
                       " NULL DEFAULT 0, gpscoord TEXT NOT NULL DEFAULT '')"));
        QVERIFY(q.exec("CREATE UNIQUE INDEX image_pathkey ON image(pathkey)"));
        /*  THE FIXTURE MUST BE A FAITHFUL VERSION 3 FILE, devpreview included. Every
            real one has it: schema 1 creates the table and schema 2 adds its pathkey, so
            a file cannot reach version 3 without going through both. Omitting it here
            made the fixture a database that has never existed in the field -- and schema
            8's data repair, which touches devpreview, failed on it. A failed migration
            is MOVED ASIDE and recreated, so this test then ran against a fresh empty
            index whose user_version was legitimately current: the version assertion
            passed, the keywords were simply gone, and the reported failure ("0 keywords,
            expected 3") pointed at the merge rather than at the fixture. It also left
            CacheDb pointing at a recreated file, which is why every case after this one
            failed too. */
        QVERIFY(q.exec("CREATE TABLE devpreview (id INTEGER PRIMARY KEY, path TEXT NOT"
                       " NULL, folder TEXT NOT NULL, hash TEXT NOT NULL, bytes INTEGER"
                       " NOT NULL, used INTEGER NOT NULL, live INTEGER NOT NULL DEFAULT"
                       " 1, vol TEXT NOT NULL DEFAULT '', srcsize INTEGER NOT NULL"
                       " DEFAULT 0, srcmtime INTEGER NOT NULL DEFAULT 0,"
                       " pathkey TEXT NOT NULL DEFAULT '')"));
        QVERIFY(q.exec("CREATE UNIQUE INDEX devpreview_pathkey ON devpreview(pathkey)"));
        QVERIFY(q.exec("CREATE INDEX devpreview_evict ON devpreview(live, used)"));
        QVERIFY(q.exec("CREATE INDEX devpreview_folder ON devpreview(folder)"));
        QVERIFY(q.exec("CREATE TABLE keyword (id INTEGER PRIMARY KEY, name TEXT NOT NULL,"
                       " namefold TEXT NOT NULL, path TEXT NOT NULL DEFAULT '',"
                       " pathfold TEXT NOT NULL DEFAULT '',"
                       " parent INTEGER REFERENCES keyword(id) ON DELETE SET NULL)"));
        QVERIFY(q.exec("CREATE UNIQUE INDEX keyword_key ON keyword(pathfold, namefold)"));
        QVERIFY(q.exec("CREATE INDEX keyword_name ON keyword(namefold)"));
        QVERIFY(q.exec("CREATE TABLE image_keyword (image_id INTEGER NOT NULL REFERENCES"
                       " image(id) ON DELETE CASCADE, keyword_id INTEGER NOT NULL"
                       " REFERENCES keyword(id) ON DELETE CASCADE,"
                       " PRIMARY KEY (image_id, keyword_id)) WITHOUT ROWID"));
        QVERIFY(q.exec("CREATE VIRTUAL TABLE image_fts USING fts5(keywords, title,"
                       " creator, copyright, gear, filename,"
                       " tokenize = 'unicode61 remove_diacritics 2')"));
        QVERIFY(q.exec("INSERT INTO image (id, pathkey, path, folder) VALUES"
                       " (1, '/lib/a.nef', '/lib/a.nef', '/lib')"));

        /* Exactly what schema 3 wrote for dc:subject = {Heron},
           lr:hierarchicalSubject = {Fauna|Bird|Heron}: three hierarchy rows wired by
           parent, and a FOURTH path-less row for the same leaf. */
        QVERIFY(q.exec("INSERT INTO keyword (id,name,namefold,path,pathfold,parent) VALUES"
                       " (1,'Fauna','fauna','Fauna','fauna',NULL),"
                       " (2,'Bird','bird','Fauna|Bird','fauna|bird',1),"
                       " (3,'Heron','heron','Fauna|Bird|Heron','fauna|bird|heron',2),"
                       " (4,'Heron','heron','','',NULL)"));
        QVERIFY(q.exec("INSERT INTO image_keyword (image_id, keyword_id) VALUES"
                       " (1,1),(1,2),(1,3),(1,4)"));
        QVERIFY(q.exec("PRAGMA user_version = 3"));
        db.close();
    }
    QSqlDatabase::removeDatabase("v3fixture");

    /* Open it as the app would. Migration runs on first use. */
    CacheDb::instance().setPath(dbPath);
    Catalog &cat = Catalog::instance();
    QVERIFY2(cat.isAvailable(), "a version 3 file must migrate, not be moved aside");

    /* Scoped, so no QSqlDatabase or QSqlQuery is still alive when the connection is
       closed below -- Qt warns that the connection "is still in use" otherwise, and a
       warning nobody can act on is worse than no output at all. */
    {
        QSqlDatabase db = CacheDb::instance().db();
        QSqlQuery q(db);
        QVERIFY(q.exec("PRAGMA user_version") && q.next());
        /*  Against the CURRENT version, not a literal: what this case is about
            is that a version 3 file migrates all the way UP and keeps its
            keywords, not which number it stops at. The literal belongs in the
            tripwire above, where changing it is the deliberate act. */
        QCOMPARE(q.value(0).toInt(), CacheDb::schemaVersion());

        /* The duplicate leaf is gone: three keywords, not four. */
        QVERIFY(q.exec("SELECT COUNT(*) FROM keyword") && q.next());
        QCOMPARE(q.value(0).toInt(), 3);

        /* The image still carries all three, and no link was lost or doubled. */
        QVERIFY(q.exec("SELECT COUNT(*) FROM image_keyword WHERE image_id = 1")
                && q.next());
        QCOMPARE(q.value(0).toInt(), 3);

        QStringList names;
        for (const CatalogKeyword &k : cat.keywords()) names << keywordFold(k.name);
        names.sort();
        QCOMPARE(names, (QStringList{"bird", "fauna", "heron"}));

        /*  CARRIED FORWARD FLAT: three depth-1 paths, because the file recorded no
            hierarchy for schema 10 to recover. Not "Fauna|Bird|Heron" -- claiming a
            hierarchy this row never carried would be inventing data, and the paths it
            DID once have are exactly what schema 4 discarded. */
        QVERIFY(q.exec("SELECT path FROM keyword ORDER BY pathfold"));
        QStringList paths;
        while (q.next()) paths << q.value(0).toString();
        QCOMPARE(paths, (QStringList{"Bird", "Fauna", "Heron"}));

        /* keyword_context is retired: emptied, and the table kept for the additive
           rule's sake. */
        QVERIFY(q.exec("SELECT COUNT(*) FROM keyword_context") && q.next());
        QCOMPARE(q.value(0).toInt(), 0);
    }

    /* Point the shared database back at the sandbox EXPLICITLY.

       DevPreviewCache::setCacheDir cannot do it: it early-returns when the directory it
       is given is the one it already holds, which after this test it is -- so the
       database would silently stay pointed at the v3 fixture, and every test after this
       one would run against a file QTemporaryDir is about to delete. That failure looks
       like "commit did nothing", which is a long way from its cause. */
    CacheDb::instance().closeThisThread();
    CacheDb::instance().setPath(QDir(cacheTmp.path()).absoluteFilePath("index.db"));
}


void tst_catalog::unreadableFileIsCataloguedAsAStubAndClearsWhenItParses()
{
/*
    A FILE THE PARSERS CANNOT READ MUST STILL BE ACCOUNTABLE FOR. Dropped, it is on disk,
    absent from the index, and the only evidence is a gap between two counts that no scan
    can close -- which is exactly how it presented in the field. Recorded as a stub, it is
    one Availability value the user can filter on.

    AND THE FLAG MUST CLEAR. A file that is replaced, repaired, or whose format Winnow
    later learns, parses on the next scan; if the ordinary commit did not clear the flag,
    the row would go on claiming to be unreadable forever.
*/
    Catalog &cat = Catalog::instance();
    const QString path = imagePath("a.nef");

    CatalogRow stub;
    stub.path = path;
    stub.folder = QFileInfo(path).absoluteDir().path();
    stub.filename = QFileInfo(path).fileName();
    stub.ext = "nef";
    stub.srcSize = QFileInfo(path).size();
    stub.srcMtime = QFileInfo(path).lastModified().toSecsSinceEpoch();

    QCOMPARE(cat.commitUnreadable({stub}), 1);
    QCOMPARE(cat.unreadableCount(), 1);
    QCOMPARE(cat.count(), 1);           // it IS catalogued, which is the point

    auto avail = cat.availabilityOf({path});
    QVERIFY(avail.contains(path));
    QCOMPARE(int(avail.value(path)), int(Catalog::Availability::Unreadable));

    /* The same file, parsed. One ordinary commit and the row is a normal row again. */
    QCOMPARE(cat.commit({rowFor("a.nef", {"Heron"})}), 1);
    QCOMPARE(cat.unreadableCount(), 0);
    QCOMPARE(cat.count(), 1);           // updated in place, not duplicated
    avail = cat.availabilityOf({path});
    QCOMPARE(int(avail.value(path)), int(Catalog::Availability::Present));
}

void tst_catalog::changeTrackingRecordsOnlyRealWrites()
{
/*
    WHAT A PARKED LIBRARY IS TOLD CHANGED (Catalog::trackChangedPaths, used by
    MW::restoreParkedLibrary): only rows actually rewritten. Every path recorded here is
    re-read on the return, so a write that changes nothing must not be one -- the first
    measurement found the scanner re-committing all 2,488 unreadable stubs on every visit,
    identical each time, and the return re-reading every one of them.
*/
    Catalog &cat = Catalog::instance();
    const CatalogRow a = rowFor("track-a.jpg");
    CatalogRow stub = rowFor("track-stub.nef");
    QCOMPARE(cat.commit({a}), 1);
    QCOMPARE(cat.commitUnreadable({stub}), 1);

    cat.trackChangedPaths(true);
    QCOMPARE(cat.commit({a}), 0);                   // unchanged: skipped
    QCOMPARE(cat.commitUnreadable({stub}), 0);      // the same stub again: skipped
    bool overflow = true;
    QVERIFY(cat.takeChangedPaths(&overflow).isEmpty());
    QVERIFY(!overflow);

    CatalogRow a2 = a;
    a2.srcMtime += 1;                               // the file changed
    stub.srcSize += 1;
    QCOMPARE(cat.commit({a2}), 1);
    QCOMPARE(cat.commitUnreadable({stub}), 1);
    const QSet<QString> changed = cat.takeChangedPaths(&overflow);
    QVERIFY(!overflow);
    QCOMPARE(changed, QSet<QString>({a.path, stub.path}));
    QVERIFY(cat.takeChangedPaths().isEmpty());      // taken means emptied

    cat.clear();                                    // every row changed at once
    cat.takeChangedPaths(&overflow);
    QVERIFY(overflow);

    cat.trackChangedPaths(false);
    QCOMPARE(cat.commit({a}), 1);
    QVERIFY(cat.takeChangedPaths().isEmpty());      // not tracking: nothing recorded
}

void tst_catalog::changeSequenceStampsWrittenRows()
{
/*
    THE LIBRARY SNAPSHOT'S QUESTION (schema 20): which rows did the index rewrite after
    the snapshot's sequence? Once per writing transaction, never for a skipped row, and
    "too many" said rather than truncated. The identity must survive reads and change
    when the index is emptied.
*/
    Catalog &cat = Catalog::instance();
    const QString id = cat.catalogId();
    QVERIFY(!id.isEmpty());
    QCOMPARE(cat.catalogId(), id);

    const qint64 s0 = cat.changeSeq();
    QVERIFY(s0 >= 0);
    const CatalogRow a = rowFor("seq-a.jpg");
    const CatalogRow b = rowFor("seq-b.jpg");
    QCOMPARE(cat.commit({a, b}), 2);
    const qint64 s1 = cat.changeSeq();
    QCOMPARE(s1, s0 + 1);                               // one transaction, one step
    QStringList changed = cat.pathsChangedSince(s0, 100);
    changed.sort();
    QCOMPARE(changed, QStringList({a.path, b.path}));

    QCOMPARE(cat.commit({a}), 0);                       // unchanged: skipped
    QCOMPARE(cat.changeSeq(), s1);
    QVERIFY(cat.pathsChangedSince(s1, 100).isEmpty());

    CatalogRow a2 = a;
    a2.srcMtime += 1;
    QCOMPARE(cat.commit({a2}), 1);
    QCOMPARE(cat.pathsChangedSince(s1, 100), QStringList{a.path});

    bool overflow = false;
    QVERIFY(cat.pathsChangedSince(s0, 1, &overflow).isEmpty());
    QVERIFY(overflow);

    CatalogRow stub = rowFor("seq-stub.nef");
    const qint64 s2 = cat.changeSeq();
    QCOMPARE(cat.commitUnreadable({stub}), 1);
    QCOMPARE(cat.pathsChangedSince(s2, 100), QStringList{stub.path});

    const QHash<QString, CatalogRow> rows = cat.rowsForPaths({b.path, "/nowhere.jpg"});
    QCOMPARE(rows.size(), 1);
    QCOMPARE(rows.value(b.path).path, b.path);

    cat.clear();
    QVERIFY(cat.catalogId() != id);
}

void tst_catalog::migrationCollapsesDoubledPathSeparators()
{
/*
    SCHEMA 8 IS A DATA REPAIR, and the rows it repairs are the ones a shipped build wrote
    -- a scanner root spelled with a trailing separator put a doubled slash into every
    path below it (5,059 rows of 6,200 on the library that found it). A fresh database
    proves nothing about that, so this puts a current file BACK to version 7 with the
    damaged rows in it, the way tst_thumbcache exercises its own migration.

    THE COLLIDING ROW IS THE INTERESTING ONE. Rows whose cleaned path already exists must
    be deleted rather than rewritten, and their FTS row with them -- image_fts has no
    foreign key onto image, so a row left behind there would keep matching searches for an
    image that no longer exists.
*/
    /*  SCOPED, so no QSqlDatabase or QSqlQuery of ours is still alive when the
        connection is closed below. Held open across closeThisThread they keep the
        connection in use, Qt refuses to retire it ("connection ... is still in use"),
        and the reopen -- which addDatabase's the SAME name, the generation being
        unchanged -- comes back CLOSED. The failure then reads "the version 7 index
        failed to reopen", which sounds like the migration and is not. */
    {
        QSqlDatabase db = CacheDb::instance().db();
        QVERIFY(db.isOpen());
        QSqlQuery q(db);

        /* pathkey is spelled RAW here, not cleaned, purely so the two collision rows can
           coexist under a unique index; the field itself is not what schema 8 repairs. */
        QVERIFY(q.exec("INSERT INTO image (id, pathkey, path, folder) VALUES"
                       " (901, '/lib//solo.nef', '/lib//solo.nef', '/lib'),"
                       " (902, '/lib/twin.nef',  '/lib/twin.nef',  '/lib'),"
                       " (903, '/lib//twin.nef', '/lib//twin.nef', '/lib')"));
        QVERIFY(q.exec("INSERT INTO image_fts (rowid, filename) VALUES"
                       " (901, 'solo.nef'), (902, 'twin.nef'), (903, 'twin.nef')"));
        QVERIFY(q.exec("INSERT INTO devpreview (id, path, folder, hash, bytes, used)"
                       " VALUES (901, '/lib//solo.jpg', '/lib', 'h', 1, 1)"));
        /*  PUTTING THE FILE BACK TO 7 MEANS UNDOING WHAT CAME AFTER 7, not just
            rewriting the number. The sandbox file was created at the current schema, so
            it already carries schema 9's `unreadable` column; stamping user_version to 7
            and reopening ran v9's ALTER TABLE ... ADD COLUMN against a table that
            already had it, which fails -- and a failed migration is moved aside and
            recreated, so this case then asserted against a fresh EMPTY index and the
            repair it exists to prove was never executed at all. It reported as "the
            version 7 index failed to reopen", which named the symptom and not the cause.

            THIS IS A MAINTENANCE POINT: every schema added above 7 has to be undone
            here, or this test silently stops testing anything. It applies to a column on
            EITHER tenant -- schema 13's devpreview.demoted is not a catalog column, but
            it is in the same file and the same migration, so it has to come out too. */
        QVERIFY(q.exec("ALTER TABLE image DROP COLUMN unreadable"));
        QVERIFY(q.exec("ALTER TABLE devpreview DROP COLUMN demoted"));   // schema 13
        QVERIFY(q.exec("PRAGMA user_version = 7"));
    }

    CacheDb::instance().closeThisThread();
    QSqlDatabase back = CacheDb::instance().db();
    QVERIFY2(back.isOpen(), "the version 7 index failed to reopen");

    QSqlQuery v(back);
    QVERIFY(v.exec("PRAGMA user_version") && v.next());
    QCOMPARE(v.value(0).toInt(), CacheDb::schemaVersion());

    /* Nothing anywhere still carries the doubled separator. */
    for (const char *sql : {"SELECT COUNT(*) FROM image WHERE path LIKE '%//%'",
                            "SELECT COUNT(*) FROM image WHERE folder LIKE '%//%'",
                            "SELECT COUNT(*) FROM devpreview WHERE path LIKE '%//%'"}) {
        QVERIFY(v.exec(QString::fromLatin1(sql)) && v.next());
        QCOMPARE(v.value(0).toInt(), 0);
    }

    /* The row with no twin was rewritten, keeping its id and its FTS row. */
    QVERIFY(v.exec("SELECT path FROM image WHERE id = 901") && v.next());
    QCOMPARE(v.value(0).toString(), QString("/lib/solo.nef"));
    QVERIFY(v.exec("SELECT COUNT(*) FROM image_fts WHERE rowid = 901") && v.next());
    QCOMPARE(v.value(0).toInt(), 1);

    /* The duplicate went, the original stayed, and no FTS row was orphaned. */
    QVERIFY(v.exec("SELECT COUNT(*) FROM image WHERE id = 903") && v.next());
    QCOMPARE(v.value(0).toInt(), 0);
    QVERIFY(v.exec("SELECT COUNT(*) FROM image WHERE id = 902") && v.next());
    QCOMPARE(v.value(0).toInt(), 1);
    QVERIFY(v.exec("SELECT COUNT(*) FROM image_fts WHERE rowid = 903") && v.next());
    QCOMPARE(v.value(0).toInt(), 0);

    QVERIFY(v.exec("SELECT path FROM devpreview WHERE id = 901") && v.next());
    QCOMPARE(v.value(0).toString(), QString("/lib/solo.jpg"));
}

void tst_catalog::cameraTextIsStoredTrimmed()
{
/*
    Cameras pad make, model and lens ("NIKON D100 "), and the Filters panel counts and
    matches the TRIMMED value, so the index must hold it trimmed: otherwise the item
    reads "NIKON D100" with a count while checking it matches no row, and the Olympus
    bodies' "E-M1" splits by how many spaces each firmware wrote.
*/
    Catalog &cat = Catalog::instance();
    CatalogRow a = rowFor("pad1.nef");
    a.make = "NIKON CORPORATION  ";
    a.model = "NIKON D100 ";
    a.lens = " 24-85mm ";
    CatalogRow b = rowFor("pad2.orf");
    b.model = "E-M1           ";
    CatalogRow c = rowFor("pad3.orf");
    c.model = "E-M1            ";
    QCOMPARE(cat.commit({a, b, c}), 3);

    const CatalogRow r = cat.fetchFresh({a}).value(a.path);
    QCOMPARE(r.make, QString("NIKON CORPORATION"));
    QCOMPARE(r.model, QString("NIKON D100"));
    QCOMPARE(r.lens, QString("24-85mm"));

    const QMap<QString, int> models = cat.categoryItems(G::CameraModelColumn);
    QCOMPARE(models.value("NIKON D100"), 1);
    QCOMPARE(models.value("E-M1"), 2);
    QVERIFY(!models.contains("NIKON D100 "));
}

void tst_catalog::categoryItemsMatchWhatTheDatamodelWrites()
{
/*
    The Filter dock shows ONE category list and the user cannot tell which scope produced
    it,
    so a value the catalog offers must be spelled exactly as DataModel spells the same
    value -- otherwise checking "NEF" in Catalog would mean nothing in Folders, and the
    scope switch would quietly change the question.
*/
    Catalog &cat = Catalog::instance();
    CatalogRow a = rowFor("fa1.nef");
    a.model = "NIKON Z 9";
    a.lens = "NIKKOR Z 100-400mm";
    a.rating = 3;
    a.pick = true;
    a.focalLength = 400;
    a.iso = 800;
    a.captured = QDateTime(QDate(2024, 6, 15), QTime(9, 30), QTimeZone::utc());
    CatalogRow b = rowFor("fb1.jpg");
    b.model = "NIKON Z 9";
    b.rating = 0;
    b.pick = false;
    b.iso = 6400;
    b.captured = QDateTime(QDate(2024, 6, 15), QTime(10, 0), QTimeZone::utc());
    cat.commit({a, b});

    /* Type is the suffix UPPER-cased, as DataModel::addFileDataForRow writes it. */
    const QMap<QString, int> types = cat.categoryItems(G::TypeColumn);
    QCOMPARE(types.value("NEF"), 1);
    QCOMPARE(types.value("JPG"), 1);

    /* Year "yyyy" and Day the unpadded day of the month, as addMetadataForItem writes
       them. */
    QCOMPARE(cat.categoryItems(G::YearColumn).value("2024"), 2);
    QCOMPARE(cat.categoryItems(G::DayColumn).value("15"), 2);

    /* Month is the NUMBER Catalog::monthLabel spells, unpadded -- "6", not "06" and
       not a name: the datamodel writes that string into G::MonthColumn, so the SQL has
       to produce the same one or the same June would be two different filter items in
       the two scopes. A number so a query can compare it (month:>5). */
    QCOMPARE(cat.categoryItems(G::MonthColumn).value("6"), 2);
    QVERIFY(!cat.categoryItems(G::MonthColumn).contains("06"));
    QCOMPARE(cat.categoryItems(G::MonthColumn).value(Catalog::monthLabel(6)), 2);

    /* ISO is right-justified to six, which is what BuildFilters does to the datamodel's
       int before counting it -- unpadded, "800" would sort between "100" and "8000". */
    const QMap<QString, int> isos = cat.categoryItems(G::ISOColumn);
    QCOMPARE(isos.value("   800"), 1);
    QCOMPARE(isos.value("  6400"), 1);
    QVERIFY(!isos.contains("800"));

    /* Pick is the WORDS, not a boolean. */
    const QMap<QString, int> picks = cat.categoryItems(G::PickColumn);
    QCOMPARE(picks.value("Picked"), 1);
    QCOMPARE(picks.value("Unpicked"), 1);

    /* Rating is the digit as text, and unrated is the EMPTY key rather than "0" -- the
       blank is a category item in its own right so the category adds up. */
    const QMap<QString, int> ratings = cat.categoryItems(G::RatingColumn);
    QCOMPARE(ratings.value("3"), 1);
    QCOMPARE(ratings.value(""), 1);
    QVERIFY(!ratings.contains("0"));

    /* Focal length carries no trailing ".0", or "400" and "400.0" would look like two
       different lenses' worth of category. */
    QCOMPARE(cat.categoryItems(G::FocalLengthColumn).value("400"), 1);

    /* The folder NAME, not its path. */
    const QString folderName = QFileInfo(tmp.path()).fileName();
    QCOMPARE(cat.categoryItems(G::FolderNameColumn).value(folderName), 2);

    QCOMPARE(cat.categoryItems(G::CameraModelColumn).value("NIKON Z 9"), 2);
    QCOMPARE(cat.categoryItems(G::LensColumn).value("NIKKOR Z 100-400mm"), 1);
}

void tst_catalog::categoryItemsAreEmptyForColumnsTheIndexCannotAnswer()
{
/*
    Duplicates is a comparison of what is LOADED and the search flag is the panel's own
    box; neither means anything across a library. An empty answer is what tells the Filter
    dock to HIDE those categories rather than show them empty, which would read as "you
    have no duplicates" -- a claim the catalog is in no position to make.
*/
    Catalog &cat = Catalog::instance();
    cat.commit({rowFor("fc1.nef", {"Heron"})});

    QVERIFY(cat.categoryItems(G::CompareColumn).isEmpty());
    QVERIFY(cat.categoryItems(G::SearchColumn).isEmpty());
    /* And a real one is not empty, so the assertions above are about the column and not
       about an empty catalog. */
    QVERIFY(!cat.categoryItems(G::KeywordsAllColumn).isEmpty());
}

void tst_catalog::genericIncludeAndExcludeNarrowTheSearch()
{
/* The Filter dock hands the SAME checked-item structure to either scope, so the query
    carries category items as a map keyed by datamodel column rather than a named field
    per category. Within a column the values are OR-ed, columns are AND-ed, and exclude is
    AND-NOT -- exactly what checking and Opt+clicking items in the tree means. */
    Catalog &cat = Catalog::instance();
    CatalogRow z9 = rowFor("g-z9.nef");
    z9.model = "NIKON Z 9";
    z9.lens = "NIKKOR Z 100-400mm";
    CatalogRow z8 = rowFor("g-z8.nef");
    z8.model = "NIKON Z 8";
    z8.lens = "NIKKOR Z 24-70mm";
    CatalogRow d850 = rowFor("g-d850.nef");
    d850.model = "NIKON D850";
    d850.lens = "NIKKOR Z 100-400mm";
    cat.commit({z9, z8, d850});

    CatalogQuery q;
    q.include.insert(G::CameraModelColumn, {"NIKON Z 9", "NIKON Z 8"});
    QCOMPARE(cat.search(q).size(), 2);                  // OR within the column

    q.include.insert(G::LensColumn, {"NIKKOR Z 100-400mm"});
    QCOMPARE(cat.search(q), QStringList{imagePath("g-z9.nef")});   // AND between columns

    CatalogQuery x;
    x.exclude.insert(G::CameraModelColumn, {"NIKON D850"});
    QCOMPARE(cat.search(x).size(), 2);                  // AND-NOT

    /* An exclusion of something nothing carries subtracts nothing -- it must not be
       mistaken for an empty inclusion. */
    CatalogQuery none;
    none.exclude.insert(G::CameraModelColumn, {"CANON R5"});
    QCOMPARE(cat.search(none).size(), 3);
}

void tst_catalog::folderQueryTakesTheSubtreeAndNothingBeside()
{
/*
    A checked FOLDER is that folder and everything beneath it -- what the datamodel does
    through G::FolderPathsAllColumn -- and must not leak to a neighbour that merely shares
    a prefix ("2024 raw" beside "2024") or, through LIKE's '_' wildcard, to a name one
    character different ("a_b" vs "aXb"). Two folders with the same NAME stay apart.
*/
    Catalog &cat = Catalog::instance();
    const QString root = QDir(tmp.path()).absolutePath();
    cat.commit({rowIn("fq/2024", "a.jpg"), rowIn("fq/2024/DxO", "b.jpg"),
                rowIn("fq/2024 raw", "c.jpg"), rowIn("fq/a_b", "d.jpg"),
                rowIn("fq/aXb", "e.jpg"), rowIn("fq/2025/DxO", "f.jpg")});

    CatalogQuery q;
    q.include.insert(G::FolderPathsAllColumn, {root + "/fq/2024"});
    QStringList got = cat.search(q);
    got.sort();
    QCOMPARE(got, QStringList({imagePath("fq/2024/DxO/b.jpg"), imagePath("fq/2024/a.jpg")}));

    // a trailing slash is the same folder
    CatalogQuery slash;
    slash.include.insert(G::FolderPathsAllColumn, {root + "/fq/2024/"});
    QCOMPARE(cat.search(slash).size(), 2);

    CatalogQuery under;
    under.include.insert(G::FolderPathsAllColumn, {root + "/fq/a_b"});
    QCOMPARE(cat.search(under), QStringList{imagePath("fq/a_b/d.jpg")});

    // one DxO is not the other
    CatalogQuery dxo;
    dxo.include.insert(G::FolderPathsAllColumn, {root + "/fq/2025/DxO"});
    QCOMPARE(cat.search(dxo), QStringList{imagePath("fq/2025/DxO/f.jpg")});

    // include a branch, exclude a sub-branch: "this folder only"
    CatalogQuery only;
    only.include.insert(G::FolderPathsAllColumn, {root + "/fq/2024"});
    only.exclude.insert(G::FolderPathsAllColumn, {root + "/fq/2024/DxO"});
    QCOMPARE(cat.search(only), QStringList{imagePath("fq/2024/a.jpg")});

    // the category lists folders one by one; Filters rolls them up
    const QMap<QString, int> items = cat.categoryItems(G::FolderPathsAllColumn);
    QCOMPARE(items.value(root + "/fq/2024"), 1);
    QCOMPARE(items.value(root + "/fq/2024/DxO"), 1);
}

void tst_catalog::liveFolderCountsSkipDemotedRows()
{
/*
    LibTree is built from these. A folder whose images have all gone must not be offered
    as a place to browse -- but reconciling (folderCounts) must still see it.
*/
    Catalog &cat = Catalog::instance();
    const QString gone = QDir(tmp.path()).absoluteFilePath("lf-gone");
    const QString kept = QDir(tmp.path()).absoluteFilePath("lf-kept");
    const CatalogRow g = rowIn("lf-gone", "g.jpg");
    cat.commit({g, rowIn("lf-kept", "k.jpg")});
    QVERIFY(QFile::remove(g.path));
    QCOMPARE(cat.sweep(), 1);

    const QMap<QString, int> live = cat.liveFolderCounts();
    QVERIFY(!live.contains(gone));
    QCOMPARE(live.value(kept), 1);
    QCOMPARE(cat.folderCounts().value(gone), 1);
}

void tst_catalog::demotedRowIsPromotedByTheNextScan()
{
/*
    A row demoted on a wrong inference (here a reconcile that did not list the file) comes
    back when the file is seen again UNCHANGED. Its stamps still match, so freshness alone
    called it fresh: the scan skipped it, commit skipped it, and the folder stayed out of
    the Library through every rescan.
*/
    Catalog &cat = Catalog::instance();
    const QString folder = QDir(tmp.path()).absoluteFilePath("dp");
    const CatalogRow r = rowIn("dp", "d.jpg");
    cat.commit({r});
    QCOMPARE(cat.reconcileFolder(folder, {}), 1);
    QVERIFY(!cat.liveFolderCounts().contains(folder));

    QVERIFY(cat.staleOf({r}).contains(r.path));
    cat.commit({r});
    QCOMPARE(cat.liveFolderCounts().value(folder), 1);
    QVERIFY(cat.staleOf({r}).isEmpty());
}

void tst_catalog::reconcileNeverDemotesAnUnmountedVolume()
{
/*
    AN EJECTED DRIVE LISTS AS NOTHING, and nothing is a complete listing of a folder that
    is not there. CatalogScanner's gone-folder pass handed exactly that to
    reconcileFolder for every folder on an unplugged external drive (its own mount guard
    never fired, see anEjectedDriveIsNotAMountedPath), and the whole drive left the
    Library. reconcileFolder now refuses a row whose recorded volume is not mounted,
    whoever calls it.

    A test cannot unmount a volume, so the row's recorded vol is pointed at one that is
    not in the mount table -- the same device availabilityDistinguishesOfflineFromMissing
    uses.
*/
    Catalog &cat = Catalog::instance();
    const QString folder = QDir(tmp.path()).absoluteFilePath("ejected");
    const CatalogRow r = rowIn("ejected", "e.jpg");
    cat.commit({r});

    QSqlQuery u(CacheDb::instance().db());
    u.prepare("UPDATE image SET vol = ? WHERE pathkey = ?");
    u.addBindValue("/Volumes/NotMountedAnywhere");
    u.addBindValue(cachePathKey(r.path));
    QVERIFY(u.exec());

    QCOMPARE(cat.reconcileFolder(folder, {}, "test"), 0);
    QCOMPARE(cat.liveFolderCounts().value(folder), 1);
}

void tst_catalog::anEjectedDriveIsNotAMountedPath()
{
/*
    rootOf IS NOT A MOUNTED TEST. With only the boot volume mounted, a path on an
    unplugged drive still has a longest mounted prefix on macOS and Linux -- "/" -- so
    rootOf(path).isEmpty() is false and a guard built on it never fires. isPathMounted
    answers the question from the path alone. Pure: the snapshot's roots are set by hand.
*/
    MountSnapshot m;
#if defined(Q_OS_WIN)
    m.roots = {"C:/"};
    QVERIFY(m.isPathMounted("C:/Users/me/Pictures/a.jpg"));
    QVERIFY(!m.isPathMounted("E:/Photos/a.nef"));
    m.roots << "E:/";
    QVERIFY(m.isPathMounted("E:/Photos/a.nef"));
#else
#  if defined(Q_OS_MAC)
    const QString onDrive = "/Volumes/Yukon/2018/a.nef";
    const QString driveRoot = "/Volumes/Yukon";
#  else
    const QString onDrive = "/media/me/Yukon/2018/a.nef";
    const QString driveRoot = "/media/me/Yukon";
#  endif
    m.roots = {"/"};
    QCOMPARE(m.rootOf(onDrive), QString("/"));      // the trap: not empty
    QVERIFY(!m.isPathMounted(onDrive));
    QVERIFY(m.isPathMounted(QDir::homePath() + "/Pictures/a.jpg"));
    QVERIFY(!m.isPathMounted(driveRoot));
    m.roots << driveRoot;
    QVERIFY(m.isPathMounted(onDrive));
    // the drive's own root -- a whole drive catalogued, a Filters drive row
    QCOMPARE(m.rootOf(driveRoot), driveRoot);
    QVERIFY(m.isPathMounted(driveRoot));
    QVERIFY(m.isPathMounted(driveRoot + "/"));
#endif
}

void tst_catalog::keywordsMatchAllNeedsEveryOne()
{
/*
    The index answers "all of these keywords" the same way the datamodel does: one EXISTS
    per keyword, ancestors reached through the prefix expansion, and no row returned
    twice for carrying several of them.
*/
    Catalog &cat = Catalog::instance();
    cat.commit({rowFor("ma-both.jpg", {}, {"Family", "Place|Beach"}),
                rowFor("ma-fam.jpg", {}, {"Family"}),
                rowFor("ma-beach.jpg", {}, {"Place|Beach"})});

    CatalogQuery any;
    any.keywords = {"Family", "Place|Beach"};
    QCOMPARE(cat.search(any).size(), 3);

    CatalogQuery all = any;
    all.keywordsMatchAll = true;
    QCOMPARE(cat.search(all), QStringList{imagePath("ma-both.jpg")});

    CatalogQuery viaAncestor;
    viaAncestor.keywords = {"Family", "Place"};
    viaAncestor.keywordsMatchAll = true;
    QCOMPARE(cat.search(viaAncestor), QStringList{imagePath("ma-both.jpg")});

    all.excludeKeywords = {"Family"};
    QVERIFY(cat.search(all).isEmpty());
}

void tst_catalog::noKeywordsItemCountsAndFilters()
{
/*
    "No keywords", the Keywords category's blank item: counted under "" and matched as
    "has no keyword link", in each mode and as an exclusion.
*/
    Catalog &cat = Catalog::instance();
    cat.commit({rowFor("nk-fam.jpg", {}, {"Family"}),
                rowFor("nk-beach.jpg", {}, {"Place|Beach"}),
                rowFor("nk-none1.jpg"),
                rowFor("nk-none2.jpg")});

    const QMap<QString, int> kw = cat.categoryItems(G::KeywordsAllColumn);
    QCOMPARE(kw.value(QString()), 2);
    QCOMPARE(kw.value("Family"), 1);

    auto sorted = [&](const CatalogQuery &q) {
        QStringList hits = cat.search(q);
        hits.sort();
        return hits;
    };
    const QStringList none {imagePath("nk-none1.jpg"), imagePath("nk-none2.jpg")};

    CatalogQuery only;
    only.keywords = {QString()};
    QCOMPARE(sorted(only), none);

    CatalogQuery orFamily;
    orFamily.keywords = {QString(), "Family"};
    QStringList want = none;
    want << imagePath("nk-fam.jpg");
    want.sort();
    QCOMPARE(sorted(orFamily), want);

    CatalogQuery allOnly = only;
    allOnly.keywordsMatchAll = true;
    QCOMPARE(sorted(allOnly), none);

    CatalogQuery allFamily = orFamily;
    allFamily.keywordsMatchAll = true;
    QVERIFY(cat.search(allFamily).isEmpty());

    CatalogQuery exclude;
    exclude.excludeKeywords = {QString()};
    QStringList kept {imagePath("nk-fam.jpg"), imagePath("nk-beach.jpg")};
    kept.sort();
    QCOMPARE(sorted(exclude), kept);
}

void tst_catalog::blankCategoryItemAccountsForEveryImage()
{
/*
    A single-valued category has to add up to the catalog. If 3 images are indexed and one
    has a lens, the Lens category says one lens and two blank -- not one lens and a silent
    shortfall the user has no way to read. This is how the Folders scope has always
    behaved: BuildFilters counts the empty string like any other key, so the panel already
    shows a blank first row there.

    AND THE BLANK MUST BE SELECTABLE, because a count nobody can click on is trivia.
    Checking it means "the ones with nothing here", which is why categorySql folds NULL
    into '' -- a plain column compare would drop the NULL rows out of both the list and
    the query. */
    Catalog &cat = Catalog::instance();
    CatalogRow withLens = rowFor("h-lens.nef");
    withLens.lens = "NIKKOR Z 100-400mm";
    withLens.captured = QDateTime(QDate(2024, 6, 15), QTime(9, 30), QTimeZone::utc());
    /* No lens, and no capture date at all -- captured lands in the database as NULL. */
    CatalogRow bare1 = rowFor("h-bare1.nef");
    bare1.captured = QDateTime();
    CatalogRow bare2 = rowFor("h-bare2.jpg");
    bare2.captured = QDateTime();
    cat.commit({withLens, bare1, bare2});

    int total = 0;
    cat.search(CatalogQuery(), -1, &total);
    QCOMPARE(total, 3);

    const QMap<QString, int> lenses = cat.categoryItems(G::LensColumn);
    QCOMPARE(lenses.value("NIKKOR Z 100-400mm"), 1);
    QCOMPARE(lenses.value(""), 2);
    int sum = 0;
    for (int n : lenses) sum += n;
    QCOMPARE(sum, total);

    /* A NULL date is blank, not 1970: IFNULL has to sit outside strftime. */
    const QMap<QString, int> years = cat.categoryItems(G::YearColumn);
    QCOMPARE(years.value("2024"), 1);
    QCOMPARE(years.value(""), 2);
    QVERIFY(!years.contains("1970"));

    /* Checking the blank row returns exactly the images with no lens. */
    CatalogQuery blank;
    blank.include.insert(G::LensColumn, {QString()});
    QStringList hits = cat.search(blank);
    hits.sort();
    QCOMPARE(hits, QStringList({imagePath("h-bare1.nef"), imagePath("h-bare2.jpg")}));

    /* And excluding it leaves the ones that have a value. */
    CatalogQuery notBlank;
    notBlank.exclude.insert(G::LensColumn, {QString()});
    QCOMPARE(notBlank.exclude.size(), 1);
    QCOMPARE(cat.search(notBlank), QStringList{imagePath("h-lens.nef")});
}

void tst_catalog::folderCountsReportEveryFolderAndItsSize()
{
/*
    One query has to answer both halves of a scope reconcile: WHICH folders are
    catalogued, so each can be put to the scope table, and what forgetting one would
    cost, so the total can be shown before anything is deleted. Asking countUnder per
    folder would be the same answer for one query per folder.
*/
    Catalog &cat = Catalog::instance();
    const QString a = QDir(tmp.path()).absoluteFilePath("fc-a");
    const QString b = QDir(tmp.path()).absoluteFilePath("fc-b");
    cat.commit({rowIn("fc-a", "one.jpg"), rowIn("fc-a", "two.jpg"),
                rowIn("fc-b", "three.jpg")});

    const QMap<QString, int> counts = cat.folderCounts();
    QCOMPARE(counts.size(), 2);
    QCOMPARE(counts.value(a), 2);
    QCOMPARE(counts.value(b), 1);

    /* The sum is the catalog, which is what makes "this empties it" a safe thing to say
       in the confirmation. */
    int sum = 0;
    for (int n : counts) sum += n;
    QCOMPARE(sum, cat.count());
}

void tst_catalog::forgetFoldersDeletesExactlyThoseFolders()
{
/*
    Exact folders, not a prefix. The reconcile has already decided folder by folder --
    an included branch may sit inside an excluded tree -- so a prefix delete would take
    rows the scope still admits.

    AND THE FTS ROWS MUST GO WITH THEM. image_fts has no foreign key onto image, so a
    delete that forgot it would leave the images unfindable by path and still matching a
    keyword search, which is the worst of both.
*/
    Catalog &cat = Catalog::instance();
    const QString keep = QDir(tmp.path()).absoluteFilePath("ff-keep");
    const QString drop = QDir(tmp.path()).absoluteFilePath("ff-drop");
    const QString nested = QDir(tmp.path()).absoluteFilePath("ff-drop/inner");
    cat.commit({rowIn("ff-keep", "keeper.jpg", {"heron"}),
                rowIn("ff-drop", "goner.jpg", {"osprey"}),
                rowIn("ff-drop/inner", "deeper.jpg", {"osprey"})});
    QCOMPARE(cat.count(), 3);

    /* Only the named folder: the nested one was not asked for and must survive, which is
       exactly what a prefix delete would get wrong. */
    QCOMPARE(cat.forgetFolders({drop}), 1);
    QCOMPARE(cat.count(), 2);

    const QMap<QString, int> after = cat.folderCounts();
    QCOMPARE(after.value(keep), 1);
    QCOMPARE(after.value(nested), 1);
    QVERIFY(!after.contains(drop));

    /* The free-text row went too -- "osprey" now finds only the nested image. */
    CatalogQuery q;
    q.text = "osprey";
    QCOMPARE(cat.search(q), QStringList{imagePath("ff-drop/inner/deeper.jpg")});

    QCOMPARE(cat.forgetFolders({nested}), 1);
    q.text = "osprey";
    QVERIFY(cat.search(q).isEmpty());
    q.text = "heron";
    QCOMPARE(cat.search(q), QStringList{imagePath("ff-keep/keeper.jpg")});
}

void tst_catalog::forgettingEveryFolderKeepsTheKeywordVocabulary()
{
/*
    THE VOCABULARY IS USER INTENT, NOT AN INDEX. Emptying the scope table empties the
    catalog -- every image row, every FTS row, every image_keyword link -- but the
    keywords the user has accumulated are not something a scan rebuilds from files it may
    no longer be pointed at, and a keywords module will own them. This is why the whole
    catalog path goes through forgetFolders and NOT through clear(), which does delete
    the vocabulary and keeps that meaning for callers who want it.
*/
    Catalog &cat = Catalog::instance();
    cat.commit({rowIn("kv-a", "one.jpg", {"heron"}),
                rowIn("kv-b", "two.jpg", {"osprey"})});
    QCOMPARE(cat.keywords().size(), 2);

    QStringList all;
    const QMap<QString, int> counts = cat.folderCounts();
    for (auto it = counts.constBegin(); it != counts.constEnd(); ++it) all << it.key();
    QCOMPARE(cat.forgetFolders(all), 2);

    QCOMPARE(cat.count(), 0);
    QVERIFY(cat.folderCounts().isEmpty());

    /* Still two keywords, now attached to nothing -- a count of 0, not an absence. */
    const QList<CatalogKeyword> kws = cat.keywords();
    QCOMPARE(kws.size(), 2);
    for (const CatalogKeyword &k : kws) QCOMPARE(k.count, 0);

    /* clear() is the other statement, and it still means what it always did. */
    cat.clear();
    QVERIFY(cat.keywords().isEmpty());
}

void tst_catalog::forgetFoldersHandlesMoreFoldersThanOneBind()
{
/*
    A library holds more folders than SQLite will take bound variables, so the IN list is
    chunked -- inside ONE transaction, because a reconcile that half succeeded would
    leave the catalog disagreeing with the scope table it was just made to match.
*/
    Catalog &cat = Catalog::instance();
    QVector<CatalogRow> rows;
    const int n = 1200;                 // more than two chunks
    for (int i = 0; i < n; ++i)
        rows << rowIn(QString("fb-%1").arg(i, 4, 10, QChar('0')), "img.jpg");
    cat.commit(rows);
    QCOMPARE(cat.count(), n);

    QStringList folders;
    const QMap<QString, int> counts = cat.folderCounts();
    for (auto it = counts.constBegin(); it != counts.constEnd(); ++it)
        folders << it.key();
    QCOMPARE(folders.size(), n);

    /* All but the last, so a chunk boundary is not the same thing as the end. */
    const QString survivor = folders.takeLast();
    QCOMPARE(cat.forgetFolders(folders), n - 1);
    QCOMPARE(cat.count(), 1);
    QCOMPARE(cat.folderCounts().value(survivor), 1);
}

void tst_catalog::flatKeywordsAreTheROOTSAnImageCarries()
{
/*
    THE DISTINCTION THE TIDY DEPENDS ON. "Fauna" is a keyword ROW -- prefix expansion
    links every image under Fauna|Bird|Heron to it -- but no image carries it as a flat
    keyword unless a file actually said "Fauna" on its own with nothing hierarchical
    naming it. A tidy that read the keyword table and called every separator-less path
    flat would offer to delete the entire top level of the vocabulary.
*/
    Catalog &cat = Catalog::instance();
    cat.commit({rowFor("hier.nef", {"Heron"}, {"Fauna|Bird|Heron"}),
                rowFor("flat1.jpg", {"Heron", "Nanaimo"}, {}),
                rowFor("flat2.jpg", {"heron"}, {})});

    QHash<QString, int> flat;
    for (const CatalogKeyword &k : cat.flatKeywords()) flat.insert(keywordFold(k.path),
                                                                   k.count);

    /* The hierarchical file contributes NOTHING: its dc:subject "Heron" is consumed by
       its own path, and Fauna and Fauna|Bird are ancestors, not flat keywords. */
    QCOMPARE(flat.value("heron"), 2);           // the two flat files, folded together
    QCOMPARE(flat.value("nanaimo"), 1);
    QVERIFY2(!flat.contains("fauna"), "an ancestor is not a flat keyword");
    QVERIFY2(!flat.contains("fauna|bird"), "and a path is not one either");

    /* Biggest first, which is the order the review list is read in. */
    const QList<CatalogKeyword> ordered = cat.flatKeywords();
    QVERIFY(ordered.size() >= 2);
    QVERIFY(ordered.first().count >= ordered.last().count);
}

void tst_catalog::tidyKeywordsAddUnfiledBranches()
{
/*
    TIDY KEYWORDS reviews unfiled BRANCHES as well as flat names: a hierarchical path an
    image carries that the vocabulary does not hold. A path the vocabulary DOES hold is
    filed and is not offered; the flat name is offered as before; and an image whose only
    keyword is an unfiled branch -- no dc:subject at all -- is still found.
*/
    Catalog &cat = Catalog::instance();
    cat.commit({rowFor("filed.nef", {"Robin"}, {"Fauna|Bird|Robin"}),
                rowFor("stray1.nef", {"Robin"}, {"Birds|Robin"}),
                rowFor("stray2.nef", {}, {"Birds|Robin"}),
                rowFor("flat.jpg", {"Nanaimo"}, {})});

    const QSet<QString> vocab = {"fauna", "fauna|bird", "fauna|bird|robin"};

    QHash<QString, int> tidy;
    for (const CatalogKeyword &k : cat.tidyKeywords(vocab))
        tidy.insert(keywordFold(k.path), k.count);
    QCOMPARE(tidy.value("birds|robin"), 2);
    QCOMPARE(tidy.value("nanaimo"), 1);
    QVERIFY2(!tidy.contains("fauna|bird|robin"), "a filed path is not offered");

    /*  The rows the apply walks are the rows the counts came from. */
    QCOMPARE(cat.tidyKeywordRows(vocab).size(), 3);

    /*  No vocabulary: exactly the flat scan, as flatKeywords() reports it. */
    QCOMPARE(cat.tidyKeywords(QSet<QString>()).size(), cat.flatKeywords().size());
    QVERIFY(!cat.flatKeywords().isEmpty());
    for (const CatalogKeyword &k : cat.flatKeywords()) QVERIFY(!k.path.contains('|'));
}

void tst_catalog::flatKeywordRowsMatchTheCounts()
{
/*
    The dialog counts from flatKeywords() and the apply walks flatKeywordRows(). If those
    two disagreed, the operation would touch images the user was never shown -- so they
    are the same scan and the same test, and this is what says so.
*/
    Catalog &cat = Catalog::instance();
    cat.commit({rowFor("hier.nef", {"Heron"}, {"Fauna|Bird|Heron"}),
                rowFor("flat1.jpg", {"Heron"}, {}),
                rowFor("flat2.jpg", {"Nanaimo"}, {})});

    const QVector<CatalogRow> rows = cat.flatKeywordRows();
    QCOMPARE(rows.size(), 2);                   // the hierarchical file is not in it

    int total = 0;
    for (const CatalogKeyword &k : cat.flatKeywords()) total += k.count;
    QCOMPARE(total, 2);                         // one flat keyword on each of two rows

    /*  THE ROWS COME BACK WHOLE, because the caller commits them again with new
        keywords and commit() replaces the row: a partial row would erase the fields it
        did not carry. */
    for (const CatalogRow &r : rows) {
        QVERIFY(!r.folder.isEmpty());
        QVERIFY(!r.filename.isEmpty());
        QVERIFY(r.captured.isValid());
        QVERIFY(r.srcSize > 0);
    }
}

void tst_catalog::pruneUnusedKeywordsKeepsWhatIsStillLinked()
{
/*
    After a tidy the flat keyword is on no image. Its OBSERVED row would otherwise sit in
    the Find panel's keyword list forever, offering a filter that matches nothing -- and
    the memo that maps a path to its row id has to be dropped with it, or the next commit
    would link an image to an id that no longer exists.
*/
    Catalog &cat = Catalog::instance();
    cat.commit({rowFor("a.jpg", {"Nanaimo"}, {}),
                rowFor("b.nef", {"Heron"}, {"Fauna|Bird|Heron"})});

    /*  The tidy's effect: a.jpg is refiled, so nothing says "Nanaimo" any more.

        THE FILE IS CHANGED FIRST, and this is not incidental: commit() skips a row whose
        (size, mtime) still match the index -- see unchangedRowsAreSkipped -- so a fixture
        that only handed it new keywords would be asserting against a write that never
        happened. A real tidy rewrites the sidecar, which is exactly this stamp moving. */
    {
        QFile f(imagePath("a.jpg"));
        QVERIFY(f.open(QIODevice::Append));
        f.write("edited");
        f.close();
    }
    cat.commit({rowFor("a.jpg", {"Nanaimo"},
                       {"Location|Canada|BC|Vancouver Island|Nanaimo"})});

    QVERIFY(cat.pruneUnusedKeywords() > 0);

    QSet<QString> left;
    for (const CatalogKeyword &k : cat.keywords()) left.insert(keywordFold(k.path));
    QVERIFY2(!left.contains("nanaimo"), "the emptied root is gone");
    QVERIFY(left.contains("location|canada|bc|vancouver island|nanaimo"));
    QVERIFY(left.contains("fauna|bird|heron"));
    QVERIFY(left.contains("fauna"));            // an ancestor is still linked

    /*  AND THE INDEX STILL WORKS AFTERWARDS, which is the memo's half of it: a commit
        following the prune must relink, not reuse a deleted id. */
    cat.commit({rowFor("c.jpg", {"Nanaimo"}, {})});
    CatalogQuery q;
    q.keywords = {"Nanaimo"};
    QCOMPARE(cat.search(q).size(), 1);
}

void tst_catalog::scopeFoldersHonourExcludesAndPhotosLibrary()
{
/*
    ONE DEFINITION OF THE SCOPE ON DISK. The scanner, the Manage Catalog count and the
    diagnostics all walk catalogScopeFolders, so this is what each of them means by "in
    scope": a recursive exclude prunes its whole subtree, a non-recursive one drops that
    folder alone and keeps what is under it, and a .photoslibrary is never entered.
*/
    const QDir root(QDir(tmp.path()).absoluteFilePath("ce"));
    for (const char *d : {"a/b", "x/y", "lib.photoslibrary/m", "n/deep"})
        QVERIFY(root.mkpath(d));
    const QString r = root.path();

    CatalogScope scope;
    scope << CatalogScopeEntry{r, true, true}
          << CatalogScopeEntry{r + "/x", false, true}
          << CatalogScopeEntry{r + "/n", false, false};

    QStringList got = catalogScopeFolders(scope);
    got.sort();
    QStringList want{r, r + "/a", r + "/a/b", r + "/n/deep"};
    want.sort();
    QCOMPARE(got, want);

    /* keepGoing refusing stops the walk and says so. */
    bool aborted = false;
    QVERIFY(catalogScopeFolders(scope, []{ return false; }, &aborted).isEmpty());
    QVERIFY(aborted);
}

void tst_catalog::scopeFileCountUsesTheScannersNameRule()
{
/*
    The count is by NAME, as the scanner filters: a supported extension in any case, and
    nothing else. A zero-byte image is counted -- a names-only count cannot see size --
    which is why the scanner reports the ones it skips and the status line takes them
    out of the backlog.
*/
    const QDir dir(QDir(tmp.path()).absoluteFilePath("cc"));
    QVERIFY(dir.mkpath("."));
    for (const char *name : {"a.jpg", "b.JPG", "c.txt"}) {
        QFile f(dir.filePath(name));
        QVERIFY(f.open(QIODevice::WriteOnly));
        f.write("x");
    }
    {
        QFile f(dir.filePath("empty.jpg"));
        QVERIFY(f.open(QIODevice::WriteOnly));
    }
    CatalogScope scope;
    scope << CatalogScopeEntry{dir.path(), true, false};
    const QSet<QString> exts{"jpg"};

    QCOMPARE(catalogScopeFileCount(scope, exts), 3);

    const QVector<CatalogDiskFile> files = catalogScopeFiles(scope, exts, true);
    QCOMPARE(files.size(), 3);
    for (const CatalogDiskFile &f : files)
        QCOMPARE(f.size, f.path.endsWith("empty.jpg") ? 0 : 1);
}

void tst_catalog::gapAnalysisNamesEveryFileWithItsReason()
{
/*
    Every image behind the status line's difference is named, and the counts add up:
        onDisk - rows == notCatalogued - notOnDisk - outsideScope
    Synthetic paths, because a case twin cannot be made on a case-insensitive volume.
    A.JPG is listed BEFORE a.jpg on purpose: the twin reported must be the one the index
    does not hold, whichever the walk met first.
*/
    auto disk = [](const QString &p, qint64 size) {
        CatalogDiskFile d;
        d.path = p;
        d.size = size;
        d.mtime = 100;
        return d;
    };
    auto row = [](const QString &p, qint64 size) {
        CatalogPathInfo r;
        r.path = p;
        r.pathKey = p.toCaseFolded();
        r.folder = QFileInfo(p).path();
        r.srcSize = size;
        r.srcMtime = 100;
        return r;
    };

    const QVector<CatalogDiskFile> onDisk{
        disk("/L/A.JPG", 10), disk("/L/a.jpg", 10), disk("/L/z.jpg", 0),
        disk("/L/new.jpg", 5), disk("/L/s.jpg", 7), disk("/L/u.jpg", 3)};
    CatalogPathInfo unreadable = row("/L/u.jpg", 3);
    unreadable.unreadable = true;
    const QVector<CatalogPathInfo> rows{
        row("/L/a.jpg", 10), row("/L/s.jpg", 6), row("/L/gone.jpg", 4),
        row("/Out/o.jpg", 4), unreadable};
    CatalogScope scope;
    scope << CatalogScopeEntry{"/L", true, true};

    const CatalogGapReport g = catalogAnalyzeGap(
        onDisk, rows, scope,
        [](const QString &p) { return p.toCaseFolded(); },
        [](const QString &) { return false; },
        [](const QString &) { return true; });

    QCOMPARE(g.onDisk, 6);
    QCOMPARE(g.rows, 5);
    QCOMPARE(g.onDisk - g.rows,
             int(g.notCatalogued.size() - g.notOnDisk.size() - g.outsideScope.size()));

    QCOMPARE(g.collisions, 1);
    QCOMPARE(g.zeroByte, 1);
    QCOMPARE(g.neverIndexed, 1);
    QStringList missing;
    for (const CatalogGapItem &i : g.notCatalogued) missing << i.path;
    missing.sort();
    QCOMPARE(missing, (QStringList{"/L/A.JPG", "/L/new.jpg", "/L/z.jpg"}));

    QCOMPARE(g.notOnDisk.size(), 1);
    QCOMPARE(g.notOnDisk.first().path, QString("/L/gone.jpg"));
    QCOMPARE(g.outsideScope.size(), 1);
    QCOMPARE(g.outsideScope.first().path, QString("/Out/o.jpg"));
    QCOMPARE(g.stale.size(), 1);
    QCOMPARE(g.stale.first().path, QString("/L/s.jpg"));
    QCOMPARE(g.unreadable.size(), 1);
    QCOMPARE(g.unreadable.first().path, QString("/L/u.jpg"));
}

void tst_catalog::allPathsReturnsEveryRowWithItsStamps()
{
    Catalog &cat = Catalog::instance();
    const CatalogRow a = rowFor("ap-a.jpg");
    const CatalogRow b = rowFor("ap-b.jpg");
    cat.commit({a});
    cat.commitUnreadable({b});

    const QVector<CatalogPathInfo> all = cat.allPaths();
    QCOMPARE(all.size(), 2);
    for (const CatalogPathInfo &p : all) {
        const CatalogRow &r = p.path == a.path ? a : b;
        QCOMPARE(p.path, r.path);
        QCOMPARE(p.pathKey, cachePathKey(r.path));
        QCOMPARE(p.folder, r.folder);
        QCOMPARE(p.srcSize, r.srcSize);
        QCOMPARE(p.srcMtime, r.srcMtime);
        QVERIFY(p.live);
        QCOMPARE(p.unreadable, p.path == b.path);
    }
}

void tst_catalog::etaWording()
{
    QCOMPARE(catalogFormatEta(-1), QString::fromUtf8("estimating…"));
    QCOMPARE(catalogFormatEta(30), QString("less than a minute"));
    QCOMPARE(catalogFormatEta(60), QString("about 1 min"));
    QCOMPARE(catalogFormatEta(61), QString("about 2 min"));
    QCOMPARE(catalogFormatEta(3599), QString("about 1 h"));
    QCOMPARE(catalogFormatEta(7800), QString("about 2 h 10 m"));
}

void tst_catalog::reconcileQueryUsesTheFolderIndex()
{
/*
    THE SCAN'S HOT QUERY MUST SEARCH BY FOLDER. Without ANALYZE statistics SQLite chose
    image_live (live, id) for "folder = ? AND live = 1", and since nearly every row is
    live that read the whole table once per folder: 268 s of a 290 s rescan of 8,842
    folders. The plan is the same on an empty table, so it can be pinned here.
*/
    QSqlQuery q(CacheDb::instance().db());
    QVERIFY(q.prepare(QString("EXPLAIN QUERY PLAN ") + Catalog::reconcileSelectSql()));
    q.addBindValue("/some/folder");
    QVERIFY(q.exec());
    QString plan;
    while (q.next()) plan += q.value(3).toString() + "\n";
    QVERIFY2(plan.contains("image_folder"), qPrintable(plan));
}

void tst_catalog::storageUsageMeasuresTheIndex()
{
/*
    Manage Catalog's Disk space row. The file is measured whatever the driver offers;
    the per-table split is exact only when SQLite was built with dbstat, and the test
    reports which, since that decides whether the dialog shows "≈".
*/
    Catalog::instance().commit({rowFor("su-a.jpg"), rowFor("su-b.jpg")});
    const CacheDb::StorageUsage u = CacheDb::instance().storageUsage();
    QVERIFY(u.valid);
    QVERIFY(u.fileBytes > 0);
    QVERIFY(u.catalogBytes > 0);
    QVERIFY(u.catalogBytes <= u.fileBytes);
    QVERIFY(!u.dir.isEmpty());
    qInfo("dbstat available: %s", u.exact ? "yes" : "no");
}

void tst_catalog::versionsRoundTripThroughTheIndex()
{
/*
    Schema 17. A row served from the index never parses its sidecar, so the versions
    (virtual copies) the sidecar lists must come back from the index -- through BOTH
    loaders: fetchFresh (a folder load's fresh rows) and searchRows (a catalog scope).
    A re-commit after the sidecar changed replaces them whole, and deleting the image
    takes them with it (ON DELETE CASCADE).
*/
    Catalog &cat = Catalog::instance();
    CatalogRow a = rowFor("versions.nef", {"Heron"});
    a.sidecarMtime = 1600000000;
    VersionSummary v1;
    v1.id = 1; v1.name = "B&W"; v1.rating = 4; v1.label = "Red"; v1.pick = "Picked";
    v1.developed = true; v1.devPreviewKey = "abc123";
    VersionSummary v3;
    v3.id = 3;
    a.versions = {v1, v3};
    QCOMPARE(cat.commit({a}), 1);

    auto check = [&](const QList<VersionSummary> &got, const char *where) {
        QVERIFY2(got.size() == 2, where);
        QCOMPARE(got.at(0).id, 1);
        QCOMPARE(got.at(0).name, QString("B&W"));
        QCOMPARE(got.at(0).rating, 4);
        QCOMPARE(got.at(0).label, QString("Red"));
        QCOMPARE(got.at(0).pick, QString("Picked"));
        QVERIFY(got.at(0).developed);
        QCOMPARE(got.at(0).devPreviewKey, QString("abc123"));
        QCOMPARE(got.at(1).id, 3);
        QVERIFY(!got.at(1).developed);
    };
    const QHash<QString, CatalogRow> fresh = cat.fetchFresh({a});
    QVERIFY(fresh.contains(a.path));
    check(fresh.value(a.path).versions, "fetchFresh");

    const QVector<CatalogRow> rows = cat.searchRows(CatalogQuery(), 0, nullptr);
    bool found = false;
    for (const CatalogRow &r : rows) {
        if (r.path != a.path) continue;
        found = true;
        check(r.versions, "searchRows");
    }
    QVERIFY(found);

    // the sidecar changed: one version deleted -- replaced whole, not merged
    a.sidecarMtime = 1600000100;
    a.versions = {v3};
    QCOMPARE(cat.commit({a}), 1);
    const auto after = cat.fetchFresh({a}).value(a.path).versions;
    QCOMPARE(after.size(), 1);
    QCOMPARE(after.at(0).id, 3);

    // an image without versions has none, and deleting an image takes its versions
    const CatalogRow plain = rowFor("plain.nef", {});
    cat.commit({plain});
    QVERIFY(cat.fetchFresh({plain}).value(plain.path).versions.isEmpty());
    cat.onDeleted(a.path);
    QSqlQuery q(CacheDb::instance().db());
    QVERIFY(q.exec("SELECT COUNT(*) FROM image_version") && q.next());
    QCOMPARE(q.value(0).toInt(), 0);
}

void tst_catalog::aLockedIndexIsLeftInPlace()
{
/*
    A LOCK SAYS NOTHING ABOUT THE FILE. Several Winnow processes on one profile (the
    parallel smoke tests) made CacheDb move a healthy index aside because another held a
    lock for a moment. The file here is held under an EXCLUSIVE lock in rollback-journal
    mode, which blocks even reading the schema, for the whole call: db() must come back
    closed with the file untouched and no .corrupt beside it -- and once the lock goes,
    open the SAME file, its own table still in it.

    Slow on purpose (~10 s): the open and the probe each wait out busy_timeout.
*/
    const QString prev = CacheDb::instance().path();
    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    const QString dbPath = QDir(dir.path()).absoluteFilePath("index.db");

    const QString holder = "tst_catalog_lock_holder";
    {
        QSqlDatabase h = QSqlDatabase::addDatabase("QSQLITE", holder);
        h.setDatabaseName(dbPath);
        QVERIFY(h.open());
        QSqlQuery q(h);
        QVERIFY(q.exec("PRAGMA journal_mode = DELETE"));
        QVERIFY(q.exec("CREATE TABLE mine (x INTEGER)"));
        QVERIFY(q.exec("INSERT INTO mine VALUES (42)"));
        QVERIFY(q.exec("BEGIN EXCLUSIVE"));
        QVERIFY(q.exec("INSERT INTO mine VALUES (43)"));

        CacheDb::instance().setPath(dbPath);
        QVERIFY2(!CacheDb::instance().db().isOpen(), "a locked file cannot open");
        QVERIFY(QFile::exists(dbPath));
        const QStringList corrupt =
            QDir(dir.path()).entryList({"*.corrupt.*"}, QDir::Files);
        QVERIFY2(corrupt.isEmpty(), "a locked index must not be moved aside");

        QVERIFY(q.exec("ROLLBACK"));
        h.close();
    }
    QSqlDatabase::removeDatabase(holder);

    // a new path clears the lock back-off; then the same file opens and migrates
    CacheDb::instance().setPath(QDir(dir.path()).absoluteFilePath("other.db"));
    CacheDb::instance().setPath(dbPath);
    {
        QSqlDatabase db = CacheDb::instance().db();
        QVERIFY(db.isOpen());
        QSqlQuery q(db);
        QVERIFY2(q.exec("SELECT x FROM mine") && q.next(),
                 "the same file, not a new one");
        QCOMPARE(q.value(0).toInt(), 42);
    }

    CacheDb::instance().closeThisThread();
    CacheDb::instance().setPath(prev);
}

void tst_catalog::anUnreadableIndexIsStillMovedAside()
{
/*
    The other half of the policy, unchanged: a file that is not a database is moved
    aside (.corrupt) and a fresh index takes its place, at once.
*/
    const QString prev = CacheDb::instance().path();
    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    const QString dbPath = QDir(dir.path()).absoluteFilePath("index.db");
    {
        QFile f(dbPath);
        QVERIFY(f.open(QIODevice::WriteOnly));
        f.write(QByteArray(8192, 'x'));     // not a SQLite header
    }

    CacheDb::instance().setPath(dbPath);
    QElapsedTimer t;
    t.start();
    QVERIFY(CacheDb::instance().db().isOpen());
    QVERIFY2(t.elapsed() < 4000, "a broken file must not wait out a lock timeout");
    QCOMPARE(QDir(dir.path()).entryList({"index.db.corrupt.*"}, QDir::Files).size(), 1);
    {
        QSqlQuery q(CacheDb::instance().db());
        QVERIFY(q.exec("PRAGMA user_version") && q.next());
        QCOMPARE(q.value(0).toInt(), CacheDb::schemaVersion());
    }

    CacheDb::instance().closeThisThread();
    CacheDb::instance().setPath(prev);
}

void tst_catalog::aNewerIndexIsLeftInPlace()
{
/*
    AN OLDER WINNOW MUST NOT DESTROY A NEWER INDEX. v3_beta3 (schema 23) opened an index
    a schema 28 build had written, counted it unusable and moved it aside: a full rescan
    of 155,000 images and the loss of every thumbnail, History snapshot and keyword-audit
    vector in it. A newer file is now left exactly where it is, like userdata.db, and
    this build runs without an index.
*/
    const QString prev = CacheDb::instance().path();
    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    const QString dbPath = QDir(dir.path()).absoluteFilePath("index.db");

    const QString maker = "tst_catalog_newer_maker";
    {
        QSqlDatabase h = QSqlDatabase::addDatabase("QSQLITE", maker);
        h.setDatabaseName(dbPath);
        QVERIFY(h.open());
        QSqlQuery q(h);
        QVERIFY(q.exec("CREATE TABLE mine (x INTEGER)"));
        QVERIFY(q.exec("INSERT INTO mine VALUES (42)"));
        QVERIFY(q.exec(QString("PRAGMA user_version = %1")
                       .arg(CacheDb::schemaVersion() + 1)));
        h.close();
    }
    QSqlDatabase::removeDatabase(maker);

    CacheDb::instance().setPath(dbPath);
    QVERIFY2(!CacheDb::instance().db().isOpen(), "a newer index must not be used");
    QVERIFY(CacheDb::instance().isNewerThanThisBuild());
    QVERIFY2(!CacheDb::instance().db().isOpen(), "and must not be retried into a new one");
    QVERIFY2(QDir(dir.path()).entryList({"*.corrupt.*"}, QDir::Files).isEmpty(),
             "a newer index must not be moved aside");

    const QString checker = "tst_catalog_newer_checker";
    {
        QSqlDatabase h = QSqlDatabase::addDatabase("QSQLITE", checker);
        h.setDatabaseName(dbPath);
        QVERIFY(h.open());
        QSqlQuery q(h);
        QVERIFY(q.exec("PRAGMA user_version") && q.next());
        QCOMPARE(q.value(0).toInt(), CacheDb::schemaVersion() + 1);
        QVERIFY2(q.exec("SELECT x FROM mine") && q.next(), "the same file, untouched");
        QCOMPARE(q.value(0).toInt(), 42);
        h.close();
    }
    QSqlDatabase::removeDatabase(checker);

    CacheDb::instance().closeThisThread();
    CacheDb::instance().setPath(prev);
    QVERIFY(!CacheDb::instance().isNewerThanThisBuild());
}

QTEST_MAIN(tst_catalog)
#include "tst_catalog.moc"
