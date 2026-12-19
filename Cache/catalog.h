#ifndef CATALOG_H
#define CATALOG_H

#include <QDateTime>
#include <QHash>
#include <QMap>
#include <QList>
#include <QMutex>
#include <QSet>
#include <QSqlDatabase>
#include <QString>
#include <QStringList>
#include <QVariant>
#include <QWaitCondition>
#include <QVector>
#include <functional>
#include "Metadata/versions.h"      // VersionSummary (QtCore only)

class QSqlQuery;

/*
    Winnow's catalog: what the app has learned about images it has seen, kept so that a
    keyword or title search can answer ACROSS FOLDERS instead of only inside the one
    currently loaded. See notes/Documentation.txt "Keywords and Cataloguing".

    WHY IT EXISTS

    Winnow deliberately kept no catalogue -- "only the images in the datamodel exist as
    far as the app is concerned". That is the right call for EDITS, and it stays: the XMP
    sidecar remains the per-image database and the only source of truth. But it meant
    everything read during a folder load -- keywords, title, creator, camera, date --
    evaporated the moment the user navigated away, so "where are my heron photos?" had no
    answer short of reopening every folder by hand.

    THIS IS AN INDEX, NOT A LIBRARY. Every column is re-readable from the image and its
    sidecar. Losing this file costs a rescan, never data, which is what lets it live in
    the same move-it-aside-and-rebuild database as the preview cache (Cache/cachedb.h).
    Nothing is written back to anyone's photographs from here.

    The one piece of state that is NOT derived -- the folders the user nominated for
    background scanning -- deliberately lives in QSettings instead, because
    CacheDb::moveAside discards this file without asking and user intent is not
    rebuildable.

    HOW ROWS GET HERE

    Two ways, and both go through commit():

      1. OPPORTUNISTICALLY, from MW::folderChangeCompleted: a folder the user opens is
         committed once its metadata has finished loading -- but only if the scope table
         admits it (MW::isCatalogScopeFolder), which is the ONLY door in. Browsing used
         to catalogue unconditionally; that filled the index with folders the user never
         asked for and could not see listed anywhere. Deferred to there, and run off the
         GUI thread, for the same reasons the devPreview sweep is -- the load the user is
         waiting on must not carry it.
      2. From the background scanner over the user's designated roots.

    Commit is NOT called per image from addMetadataForItem. That fires once per image on a
    Reader thread whose backpressure is already tuned, and adding a database write there
    is the per-row signal fan-out that has twice been the cause of folder-load lag.

    FRESHNESS is (srcsize, srcmtime, sidecarmtime). The sidecar stamp is the load-bearing
    one for a raw library: Lightroom edits keywords by rewriting the .xmp and never
    touches the NEF, so a check that looked only at the image would never notice.
    staleOf() answers "which of these do I actually need to re-read", so revisiting an
    unchanged folder costs one stat per file and no parsing at all.

    KEYWORDS ARE NORMALISED into keyword + image_keyword rather than stored as text on the
    image row, because the category list the UI wants ("show me every keyword, with
    counts") is then an index scan instead of a quarter of a million string splits.

    A KEYWORD'S IDENTITY IS ITS FULL PATH (schema 10, reversing schema 4). "Vancouver"
    under Canada and "Vancouver" under USA are two keywords with two counts, which is what
    a real vocabulary needs: one user's 3,975 keywords had 59 names appearing in more than
    one place. The tag Lightroom writes both ways -- leaf in dc:subject, path in
    lr:hierarchicalSubject -- is still ONE row, because keywordEffectivePaths CONSUMES a
    leaf that matches one of the same image's paths rather than admitting it separately.
    That was schema 3's defect and it is fixed here without giving up the hierarchy.

    EVERY ANCESTOR PREFIX IS LINKED, not just the leaf: an image tagged "Fauna|Bird|Heron"
    is linked to "Fauna", to "Fauna|Bird" and to the whole path. So an ancestor query is
    plain equality on pathfold -- no subtree walk, no LIKE, no recursive CTE -- and a
    parent's count is already its subtree total, with nothing to sum. The cost is paid
    once, at write time, by keywordPrefixExpand.

    keyword_context IS RETIRED. It marked a name as ambiguous, and under path identity
    there is nothing to mark.

    THREADING. Commit and Sweep run on pool threads; Search runs on the GUI thread while
    the user types. Each thread has its own connection (CacheDb) and WAL means a search
    never blocks a commit. The mutex here guards only this class's own in-memory state --
    the keyword id cache and the loaded flag -- and is never held across a long pass:
    Sweep works in pages and takes it per page, exactly as DevPreviewCache::sweep does.

    FAILURE. Every method degrades to "no catalog" when the database will not open. A
    search returns nothing, a commit does nothing, and browsing is unaffected.
*/

/*  ONE INDEX ROW, reduced to what the catalog diagnostics compare against the disk. See
    Catalog::allPaths and Main/catalogenumerate.h. */
struct CatalogPathInfo
{
    QString path;
    QString pathKey;
    QString folder;
    bool live = true;
    bool unreadable = false;
    qint64 srcSize = 0;
    qint64 srcMtime = 0;
    qint64 sidecarMtime = 0;
};

/*
    One image's worth of catalog data, read off the DataModel on the GUI thread and then
    handed to a pool thread. A plain value with no Qt model types in it, deliberately: the
    model is not thread-safe and must not be touched from the thread that does the insert.
*/
struct CatalogRow
{
    QString path;               // as the filesystem spelled it
    QString folder;
    QString filename;
    QString ext;
    qint64 srcSize = 0;
    qint64 srcMtime = 0;        // seconds since epoch
    qint64 sidecarMtime = 0;    // 0 when there is no sidecar
    QDateTime captured;
    int rating = 0;
    QString label;
    bool pick = false;
    QString title;
    QString creator;
    QString copyright;
    QString make;
    QString model;
    QString lens;
    int iso = 0;
    double aperture = 0;
    double shutter = 0;
    double focalLength = 0;
    int width = 0;
    int height = 0;
    QString gpsCoord;
    /* The image's keyword PATHS, prefix-expanded and de-duplicated by the caller -- every
       path it carries plus every ancestor of each. This is what gets indexed and
       searched, and the expansion is why an ancestor query needs no subtree walk. */
    /*  --- schema 6: the fields a datamodel ROW displays that a search index
        never needed. Added when serving a row's metadata from the catalog was
        fingerprinted against reading it from the file and these were exactly
        what diverged -- see "Metadata From the Index" in Documentation.txt.

        orientation is the one that mattered: it drives rotation, so a row
        served without it shows the picture on its side. */
    int orientation = 0;
    QString exposureComp;
    double focusX = -1;
    double focusY = -1;
    QString email;
    QString url;
    /*  The ORIGINAL values, as the file had them before the user edited
        anything. They are how an edit is reverted and how a sidecar write
        decides whether anything actually changed, so a row that came back
        without them would make Winnow think every image had been edited. */
    QString _rating;
    QString _label;
    QString _creator;
    QString _title;
    QString _copyright;
    QString _email;
    QString _url;
    /*  schema 39: the capture date as the image records it (ImageMetadata::_createdDate)
        when captured is an edit -- see Metadata/createddate.h. Invalid (NULL) when not
        known: a row indexed before schema 39 reads as unedited. */
    QDateTime _captured;
    /*  Whether the sidecar holds a develop recipe, and its hash. The badge in
        the icon delegate reads the first; the devPreview cache is keyed on the
        second. */
    bool developed = false;
    QString devPreviewKey;
    /*  Composed by the metadata read, and only when it succeeded -- see the
        schema 7 note in cachedb.cpp for why it is stored rather than rebuilt. */
    QString shootingInfo;
    /*  schema 27: a ColorSpaces::Id (Metadata/colorspaces.h); 0 = nothing known. */
    int colorSpace = 0;
    /*  schema 30: the develop geometry as output/source per axis, as
        ImageMetadata::cropFx. Without it a developed row served from the index had no
        cropped size. -1 = NOT KNOWN (a row indexed before schema 30, or a writer that
        did not supply it), which leaves the cropped columns blank rather than claiming
        the file's size. */
    float cropFx = -1.0f;
    float cropFy = -1.0f;
    /*  schema 36: ImageMetadata::previewTurn, the turn Nikon Capture already gave the
        embedded previews (Metadata/previewturn.h). Without it a row served from the
        index would turn its thumbnail a second time. 0 = none. */
    int previewTurn = 0;
    /*  schema 40: the image's stack, as the sidecar's winnow:Stack (Metadata/stacks.h):
        the shared id ("" = in no stack) and the position, 0 = the stack's top. */
    QString stackId;
    int stackPos = 0;

    QStringList keywords;
    /*  dc:subject AS THE FILE SPELLED IT -- not the flattened vocabulary
        above. Only this one may be written back to a file; see the schema 7
        note in cachedb.cpp. */
    QStringList keywordsLiteral;
    /* lr:hierarchicalSubject as the file spelled it, "A|B|C". Kept verbatim because it is
       what a write-back must emit and what the full-text row is tokenised from; the
       INDEXED form is the prefix-expanded list above. */
    QStringList keywordPaths;
    /*  schema 17: the image's VERSIONS (virtual copies) as its sidecar lists them --
        what a row served from the index needs to make each version row (see
        image_version in cachedb.cpp). Empty for an image without versions. */
    QList<VersionSummary> versions;
};

/*
    What to search for. Empty fields are "don't care", so a default-constructed query
    matches everything -- which is what the dock shows before the user types.
*/
struct CatalogQuery
{
    /* Free text, passed to FTS5. Bare words are AND-ed and prefix-matched; the user can
       also write FTS syntax directly (quoted phrases, OR, NOT, keywords:heron). */
    QString text;
    /* Exact keyword names, from the category list. Multiple keywords are OR-ed, matching
       what checking several items in one Filters category does. Because the vocabulary is
       flat, picking an ancestor name already reaches everything that was beneath it --
       there is no subtree walk to ask for. */
    QStringList keywords;
    /* Every one of keywords rather than any of them -- the Keywords header's any/all
       label in the Filter dock. */
    bool keywordsMatchAll = false;
    /* Keyword names to reject. AND-NOT, applied after everything else, and the way an
       ambiguous name is resolved: keywords = {Vancouver}, excludeKeywords = {USA}. */
    QStringList excludeKeywords;
    int minRating = 0;
    QString label;
    QString model;
    QString lens;
    QDateTime from;
    QDateTime to;
    /* Restrict to one folder subtree. Empty means the whole catalog. */
    QString folder;
    /* The generic CATEGORY restriction, keyed by G::dataModelColumns: values within one
       column are OR-ed, columns are AND-ed, and exclude is AND-NOT over everything. This
       is what lets the Filter dock hand the same checked-item structure to either scope
       instead of the query growing a named field per category. Keywords are NOT in here
       -- they need a join rather than a column compare, so they keep the two lists
       above. */
    QMap<int, QStringList> include;
    QMap<int, QStringList> exclude;
    /* Rows whose source file was missing at the last sweep are excluded by default: they
       are usually an ejected card, and offering to load them would fail. */
    bool includeMissing = false;
};

/* A keyword and how many catalogued images carry it -- what the category list renders. */
struct CatalogKeyword
{
    /* The LEAF name, for display, and the full path, which is the identity. A list shows
       name and a tree splits path; nothing may key on name, because two keywords can
       share one -- which is the whole reason identity moved back to the path. */
    QString name;
    QString path;
    int count = 0;
};

/*
    WHAT THE KEYWORD TABLES ACTUALLY HOLD, measured rather than assumed -- the
    catalog half of the Help > Diagnostics > Keywords report.

    ITS REASON FOR EXISTING IS THE DRIFT. An image's keyword LINKS are derived from its
    keyword TEXT (see writeKeywordsLocked), and twice now the two have disagreed on a real
    library: schema 11 and schema 12 are both repairs of exactly that, and the schema 12
    note says plainly that the root cause was never established and that a recurrence is
    worth knowing about. Nothing detected it at the time -- it surfaced as two panels
    quoting different counts for one keyword, months later. This asks the question
    directly, over the rows themselves, whenever the user opens the report.

    SAMPLED, NOT EXHAUSTIVE, because it runs on the GUI thread from a menu item and a
    library is a quarter of a million rows. sampleLimit caps the images whose links are
    recomputed; the summary counts (rows, links, orphans) are whole-table and cheap.
*/
struct KeywordAudit
{
    bool available = false;
    int schemaVersion = 0;

    // Whole-table counts
    int liveImages = 0;
    int imagesWithText = 0;         // live images carrying keyword text
    int imagesWithLinks = 0;        // live images with at least one image_keyword row
    int keywordRows = 0;            // rows in `keyword`, the OBSERVED vocabulary
    int links = 0;                  // rows in image_keyword
    int unlinkedKeywords = 0;       // keyword rows no image links to (prunable)
    int orphanLinksNoKeyword = 0;   // links naming a keyword row that is gone
    int orphanLinksNoImage = 0;     // links naming an image row that is gone
    int linksWithoutText = 0;       // live images with links and no keyword text at all

    // The drift check, over at most sampleLimit images carrying keyword text
    int sampled = 0;
    int drifted = 0;                // images whose links != expansion of their own text
    int missingLinks = 0;           // paths the text carries that the links do not
    int extraLinks = 0;             // paths the links carry that the text does not
    /* Up to a handful of drifted images, spelled out: path, what the text says, what the
       links say. A count says there is a problem; these say what it looks like. */
    QStringList examples;
};

/*  ONE ROW AS THE LIBRARY DUPLICATES CHECK SEES IT (Cache/duplicates.h): the candidate
    key (captured, ext, width, height), the stamps the fingerprint was taken against, and
    the fingerprint itself. pixelHash empty = not computed; durationMs kNoDuration = not
    read, -1 = the video has no readable duration. */
struct DuplicateRow
{
    static constexpr qint64 kNoDuration = -2;
    QString pathkey;
    QString path;
    qint64 captured = 0;      // Catalog::wallClockSecs
    QString ext;              // lower case
    int width = 0;
    int height = 0;
    qint64 srcSize = 0;
    qint64 srcMtime = 0;
    QByteArray pixelHash;
    qint64 durationMs = kNoDuration;
    /*  What a copy carries that the fingerprint ignores -- so the user can tell which
        twin to keep. Read by duplicateFingerprinted only (kDuplicateExtras). */
    bool developed = false;
    int versions = 0;
};

class Catalog
{
public:
    static Catalog &instance();

    /* Whether the catalog is usable at all. False means the database would not open;
       callers grey their controls and say so in the panel rather than failing later. */
    bool isAvailable();

    /* Upsert these rows in ONE transaction. Rows whose freshness stamp already matches
       are skipped without touching the database. Returns how many were actually written.
       Safe to call off the GUI thread. */
    int commit(const QVector<CatalogRow> &rows);

    /* WHAT CHANGED WHILE THE LIBRARY WAS PARKED (MW::restoreParkedLibrary). While on,
       every path whose row commit() or commitUnreadable() actually rewrote is recorded --
       the unchanged rows commit() skips are not, so revisiting a folder records nothing.
       Those two are the only writers of a row's VALUES; rows gained or lost (a scan,
       reconcile, forget, sweep) are found by the Library's own re-run of its search, which
       compares paths. overflow means "too many to name": a clear(), or more than
       kMaxTrackedChanges, and the caller reloads instead. Turning tracking on or off
       empties the set. */
    void trackChangedPaths(bool on);
    QSet<QString> takeChangedPaths(bool *overflow = nullptr);

    /* THE CHANGE SEQUENCE (schema 20), for the library snapshot. changeSeq is the counter
       commit/commitUnreadable stamp each written row with (-1: no index). catalogId is
       this index's identity, created on first use and replaced by clear(). The rows
       whose values changed after seq, at most limit of them -- overflow (and an empty
       list) when there are more, or the index cannot answer. */
    qint64 changeSeq();
    QString catalogId();
    QStringList pathsChangedSince(qint64 seq, int limit, bool *overflow = nullptr);
    /* Every live catalogued JPEG, for the whole-catalog stale-thumbnail check
       (MW::checkCatalogStaleThumbs). */
    QStringList liveJpegPaths();
    /* The index's row for each path, unconditionally (fetchFresh without the stamps). */
    QHash<QString, CatalogRow> rowsForPaths(const QStringList &paths);

    /* Of these paths, which are absent from the catalog or have changed since they were
       indexed. The scanner asks this before parsing anything. */
    QSet<QString> staleOf(const QList<CatalogRow> &candidates);

    /*  THE SAME QUESTION ASKED BY A BROWSER RATHER THAN BY AN INDEXER, and the
        difference is what happens to a path the catalog has never seen.

        staleOf() calls it STALE, because its caller is about to read every file it
        names and an unindexed image is exactly one of the files that must be read.
        This caller is the opposite: it holds rows that were FILLED FROM the index and
        is asking which of them the index can no longer vouch for. A path the catalog
        does not know was never filled from it, so there is nothing to be stale
        against -- reporting it would make the verification pass re-read every
        uncatalogued row in the window, on every scroll, forever.

        So: INDEXED AND NO LONGER CURRENT. Same three stamps, same comparison, and
        the two must agree about what "current" means or a row would be served from
        the index by one and re-read by the other.

        PAGED, taking the lock per page, for the reason availabilityOf states: the
        queries run off the GUI thread, but a lock held for one query per row is what
        every GUI-thread call into the catalog then waits on.

        Safe to call off the GUI thread. */
    QSet<QString> outOfDate(const QList<CatalogRow> &candidates);

    /* THE INDEX AS A METADATA SOURCE, not just a search index.

       Hands back the catalogued row for each candidate whose freshness stamp still
       matches -- so the loader can populate those rows from the database instead of
       opening the file and parsing its metadata. Candidates whose stamp does not match,
       or that were never catalogued, are simply absent from the result: they are the gap
       the file reader still has to fill.

       This is staleOf() read the other way round, and it is deliberately ONE query per
       call rather than one per path. staleOf answers "what must I read?" for the
       scanner, which then reads it; this answers "what need I not read?" for the loader,
       which then skips it. Same stamp, same comparison, opposite consumer -- and the two
       must agree, or a row would be both skipped and unindexed.

       The caller supplies srcSize, srcMtime and sidecarMtime on each candidate (the file
       scan already stats for them) and gets back everything else. Keyed by the
       candidate's path AS SUPPLIED, so the caller can look results up with the spelling
       it passed in rather than a folded key.

       Safe to call off the GUI thread. */
    QHash<QString, CatalogRow> fetchFresh(const QList<CatalogRow> &candidates);

    /* Matching image paths, most recently captured first, at most limit of them. total
       (optional) receives the full match count, so the UI can say "showing 500 of
       3,214". */
    QStringList search(const CatalogQuery &q, int limit = 5000, int *total = nullptr);

    /* The same matches as search(), in the same order, as WHOLE ROWS -- everything a
       datamodel row displays, without opening a single file. This is what lets a catalog
       result be loaded like a folder rather than read like one: the rows come back in the
       query that found them, instead of one indexed lookup per path afterwards.

       It TRUSTS THE INDEX. No file is stat'd, so nothing here can tell whether a row is
       still current; that question needs the file's stamps and belongs to fetchFresh,
       which the caller uses for the rows it is about to show. limit <= 0 means every
       match. total (optional) receives the full count as in search(). */
    QVector<CatalogRow> searchRows(const CatalogQuery &q, int limit = 0,
                                   int *total = nullptr);

    /*  WHY IS THIS IMAGE NOT OPENABLE RIGHT NOW? The catalog can outlive the
        files it indexes, and the two ways that happens are not the same thing:

          Present  the file is where the catalog says it is.
          Offline  its VOLUME is not mounted -- an ejected card, an unplugged
                   drive, a share that is not up. The image is fine; the disk is
                   absent, and plugging it back in restores it.
          Missing  the volume IS mounted and the file is not there. It was
                   deleted or moved by something other than Winnow.

        The sweep already relies on this distinction -- it demotes a row only
        when the volume is mounted and the file is still gone, precisely so that
        ejecting a card is not read as a mass deletion -- but nothing could ASK
        for it, so the catalog's only answer to "can I open this" was to leave
        the row out of the results entirely. That is the wrong answer for
        browsing: with the whole catalog visible, "that disk isn't plugged in" is
        information the user wants, not a row to hide.

        Offline is computed against the mount table AT CALL TIME, not stored: a
        volume's presence changes without anything telling the catalog, so a
        stored answer would be wrong the moment a drive is plugged in. Missing is
        the stored `live` flag, which is what the sweep maintains.

        A FOURTH STATE, added later:

          Unreadable  the file is there and Winnow's parsers cannot read it. It is in
                      the index as a STUB -- path, folder, filename, stamps -- and
                      nothing else, because there was nothing else to record. Without
                      the stub such a file is invisible: absent from the index, present
                      on disk, and the only evidence is a count that never reaches zero.

        Unreadable is STORED (the `unreadable` column, schema 9) rather than inferred:
        only the scanner knows a parse was attempted and failed, and re-deriving it would
        mean re-attempting the parse.

        A FIFTH STATE, for cloud drives (Utilities/cloudroots.h):

          InCloud     the file is listed, with its real size and dates, but its bytes
                      are still in iCloud Drive / OneDrive / Dropbox: a placeholder.
                      Opening it would download it, so nothing reads it in the
                      background; opening it in Loupe or Develop downloads it
                      (File/clouddownload.h) and it becomes Present.

        InCloud is COMPUTED, like Offline: a stat of the file's flags, asked by the
        folder load (DataModel::addFileDataForRow), the Library pass (availabilityOf),
        a reader that meets one (Reader::read) and the scroll verify pass, which also
        notices a file downloaded or evicted elsewhere. Not stored: the provider moves
        files in and out of the cloud without telling anyone. */
    enum class Availability { Present, Offline, Missing, Unreadable, InCloud };

    /*  THE STATES SPELLED ONCE. Three places name them -- the badge tooltip on
        the thumbnail, the Availability column in the table, and the Filters category
        the user checks -- and the filter is the one that makes a shared spelling
        load-bearing rather than tidy: a checked filter item is compared against what
        the MODEL holds, which is the int, so the item has to carry the code and show
        the label. Converting in one place is what keeps "Offline" in the category and
        "Offline" on the badge the same word.

        availabilityCode returns Present for anything it does not recognise, which is
        the same answer an unset cell gives. */
    static QString availabilityLabel(int code);
    static int availabilityCode(const QString &label);

    /*  THE MONTH SPELLED ONCE, for the same reason the availability labels are: the
        datamodel writes G::MonthColumn from this and categorySql produces the same
        text, so a folder and the library cannot disagree about what June is.

        A NUMBER, "1".."12", unpadded like the day (2026-09-29; it was "Jan".."Dec").
        A name cannot be compared -- month:>5 in a query (Utilities/queryexpr.h) needs
        the number -- and a number is not a language, which the name had to be kept
        from becoming (QDate::toString("MMM") follows the system locale). month is 1-12;
        anything else returns an empty string, which is what a row with no capture date
        holds. A saved Library filter that checked a month by NAME no longer restores
        into the category. */
    static QString monthLabel(int month);
    /*  "1".."12" in calendar order -- what Filters uses to insert the items as a
        sequence ("10" would otherwise sort before "2"). */
    static QStringList monthLabels();

    /*  image.captured is the CAMERA'S WALL CLOCK, not an instant: the date and time
        fields as the file records them, encoded as if they were UTC (schema 16). EXIF
        capture times carry no zone, so this is the only value that means the same on
        every Mac and in every timezone, and plain strftime(..., 'unixepoch') then
        yields exactly the Year/Month/Day the datamodel derives from the same fields.
        Every read and write of captured -- and every bind compared against it -- goes
        through these two. */
    static qint64 wallClockSecs(const QDateTime &dt);
    static QDateTime fromWallClockSecs(qint64 secs);

    /*  The availability of each of these paths, in one pass. Paths the catalog
        does not know are absent from the result rather than reported Missing --
        "not indexed" is a different statement from "indexed and gone".

        ONE MOUNT-TABLE WALK for the whole call (see Cache/mountsnapshot.h): it
        is a syscall per volume, and a caller asking about a folder's worth of
        rows should not pay it per row. */
    QHash<QString, Availability> availabilityOf(const QStringList &paths);

    /*  The path the index holds for each of these keys (Cache/pathkey.h), for keys it
        knows; unknown keys are absent. The spelling returned is the one a Library row
        was loaded with (image.path), so it can key a lookup by row path -- which is
        what the Filters Collections category needs (MW::refreshCollectionMembership).
        Paged, one statement per page. */
    QHash<QString, QString> pathsForKeys(const QStringList &keys);

    /* Every keyword in the catalog with its image count, for the category list and the
       vocabulary tree's counts. */
    QList<CatalogKeyword> keywords();

    /*  The keyword tables audited -- see KeywordAudit. GUI thread, on demand, never on a
        load path. sampleLimit caps the DRIFT check only. */
    KeywordAudit keywordAudit(int sampleLimit = 20000);

    /*  How many live images carry this keyword path OR anything beneath it, optionally
        restricted to one folder. What the retag confirmation reports before a rename or a
        re-parent rewrites files -- so the number the user is shown is the number the
        operation will actually touch.

        THE ONLY PREFIX RANGE IN THE CODEBASE. Everywhere else a keyword query is plain
        equality on pathfold, because every image is linked to every ancestor. A subtree
        COUNT is the one question that equality cannot answer, and it is asked once per
        dialog rather than per row, so it is affordable here and far from the filter. */
    int imagesUnderKeyword(const QString &path, const QString &folder = QString());

    /*  THE FLAT KEYWORDS: every depth-1 path an image actually carries, with how many
        images carry it. This is NOT "the keyword rows with no separator" -- the keyword
        table holds a row for every ancestor PREFIX, so "Location" sits there as the
        parent of Location|Canada whether or not any file ever said "Location" on its own.
        A flat keyword is one an image carries AS A ROOT after leaf consumption: a
        dc:subject entry naming nothing in that image's own hierarchy.

        SCANNED, NOT JOINED, for that reason. The question is about each image's own two
        verbatim lists, so the answer comes from keywordEffectivePaths over
        (keywords_literal, keywordpaths) exactly as the indexer computes it -- one pass
        over the images, no keyword join at all. At 43,000 rows it is two columns and a
        string split, and it is asked once when the tidy dialog opens.

        Grouped case-insensitively, reported with the spelling first seen, and sorted by
        count descending: the biggest legacy tags are what the user wants to deal with
        first. folder restricts to one folder, as everywhere else here. */
    QList<CatalogKeyword> flatKeywords(const QString &folder = QString());

    /*  The whole rows of every image carrying at least one flat keyword -- what the tidy
        operation rewrites. Same scan and same test as flatKeywords(), so the count the
        dialog showed and the set the apply touches cannot disagree. */
    QVector<CatalogRow> flatKeywordRows(const QString &folder = QString());

    /*  WHAT "TIDY KEYWORDS" REVIEWS: the flat keywords above, PLUS every hierarchical
        path an image carries that the authored vocabulary (vocabFold: folded paths) does
        not hold -- "Birds|Robin" where the list has "Fauna|Bird|Robin". Same scan, same
        counting, same row test for both halves, so the dialog's numbers and the apply's
        set cannot disagree. An empty vocabFold reduces both to the flat versions. */
    QList<CatalogKeyword> tidyKeywords(const QSet<QString> &vocabFold,
                                       const QString &folder = QString());
    QVector<CatalogRow> tidyKeywordRows(const QSet<QString> &vocabFold,
                                        const QString &folder = QString());

    /*  Delete every keyword row no live image links to any more, and report how many
        went. An emptied keyword is DERIVED rubbish, not a decision: the `keyword` table
        is the OBSERVED vocabulary, so a row whose last image was retagged or deleted is
        a name nothing in the library says. It would otherwise sit in the Find panel's
        keyword list forever, offering a filter that matches nothing.

        THE AUTHORED TREE IS UNTOUCHED. A `vocab` node with no images is legitimate -- an
        empty branch the user made room for -- and only an explicit delete removes one.
        The two tables mean different things and this is the one that is a side effect.

        Called after a tidy rather than on every commit: a folder change routinely leaves
        a keyword momentarily unlinked while rows are being rewritten. */
    int pruneUnusedKeywords();

    /* Every distinct value of one CATEGORY, with how many live images carry it -- the
       catalog's half of the shared category vocabulary the Filter dock renders in
       Catalog scope. dmColumn is a G::dataModelColumns value, so the panel asks the
       index and the datamodel the same question in the same terms; a column the catalog
       cannot answer (duplicates, the search flag) returns empty and the panel hides that
       category. Strings are formatted to match EXACTLY what DataModel writes into the
       same column, because the user checks one category item and both scopes must agree
       what it means. */
    QMap<QString, int> categoryItems(int dmColumn);
    /* The capture date of the newest live image, on the camera's wall clock like
       categorySql's strftime, so it matches the items categoryItems offers. Invalid if
       none. */
    QDate mostRecentCaptureDate();

    /*  QUEUED COMMITS, so a read can see Winnow's own writes. An edit commits its row
        on a pool thread (MW::restampCatalogAfterOwnWrite), and a caller that then asks
        the catalog a question -- the keyword counts after a rename -- would otherwise
        race that commit and read the old value. The poster calls beginQueuedCommit
        BEFORE it queues the task, the task calls endQueuedCommit after commit(), and
        waitQueuedCommits blocks until none are outstanding. Taking the catalog mutex is
        NOT a drain: a task the pool has not started yet is not waiting on it.
        waitQueuedCommits gives up after timeoutMs and returns false. */
    void beginQueuedCommit();
    void endQueuedCommit();
    bool waitQueuedCommits(int timeoutMs = 10000);

    /* How many images the catalog holds, and how many folders they came from. */
    int count();
    int folderCount();

    /*  HOW MANY CATALOGUED IMAGES LIE UNDER THIS FOLDER, and forget them. recurse tells
        the two apart: the folder alone, or the folder and everything below it.

        FORGET IS A DELETE, NOT A DEMOTE, and it is the one place that is right. sweep and
        reconcileFolder demote because they INFER that a file is gone and can be wrong (an
        ejected card, a folder briefly unreadable), so the row must be able to come back.
        This is not an inference: the user has said they do not want these folders indexed,
        the files are still there, and a demoted row would sit in the database forever
        being neither findable nor reclaimable. Nothing is lost that a scan cannot rebuild
        -- the images themselves are untouched.

        countUnder EXISTS SO THE DELETE CAN BE SHOWN BEFORE IT HAPPENS. Forgetting tens of
        thousands of rows is not something to discover afterwards from a changed number.
        Returns the number of rows counted / deleted. */
    int countUnder(const QString &folder, bool recurse);
    int forgetUnder(const QString &folder, bool recurse);

    /*  EVERY CATALOGUED FOLDER AND HOW MANY IMAGES IT HOLDS, in one GROUP BY over the
        image_folder index. The caller that reconciles the catalog to the scope table
        needs both facts about every folder at once -- which folders exist, so it can ask
        the scope about each, and what forgetting one would cost, so the total can be put
        in front of the user before anything is deleted. Asking countUnder per folder
        would be the same answer for one query per folder. The vocabulary is folders, not
        images, so this stays cheap at the 250,000 rows the database is sized for. */
    QMap<QString, int> folderCounts();
    /*  The same, LIVE ROWS ONLY -- what browsing the Library shows. folderCounts counts
        demoted rows too, because reconciling has to know they exist; a tree the user
        reads must not offer a folder whose images are all gone. What LibTree is built
        from. Thread-safe like every call here, so it can run off the GUI thread. */
    QMap<QString, int> liveFolderCounts();

    /*  FORGET THESE FOLDERS EXACTLY -- no prefix test, because the caller has already
        decided folder by folder (see MW::reconcileCatalogToScope). forgetUnder answers
        "this folder and what is under it"; this answers "these folders", which is what
        a scope reconcile has to say and what a prefix cannot express: an included branch
        may sit inside an excluded one. Returns rows deleted.

        THE KEYWORD VOCABULARY IS NOT TOUCHED, and that is the whole reason this is not
        clear(). image_keyword goes by cascade with the images, but keyword and
        keyword_context have no foreign key onto image and survive: the vocabulary is
        USER INTENT, like the scope table itself, where the images are a rebuildable
        index. Emptying the catalog by removing every scope row therefore leaves the
        keywords the user has accumulated intact. */
    int forgetFolders(const QStringList &folders);

    /*  Record files the scanner could not parse, as stub rows flagged unreadable. They
        carry the freshness stamp like any other row, so a rescan does not re-attempt them
        until the file itself changes -- and a file that later parses normally has the
        flag cleared by the ordinary commit. Returns rows written.

        WHY THEY ARE IN THE INDEX AT ALL. Left out, they are the difference between what
        the folders hold and what the catalog holds that nothing can explain and no scan
        can close. In, they are one Availability value the user can filter on and see. */
    int commitUnreadable(const QVector<CatalogRow> &rows);
    /* How many rows are flagged unreadable. */
    int unreadableCount();
    /*  EVERY ROW, reduced to its path, key and freshness stamps -- what the Catalog
        Diagnostics report compares with the disk. Paged by id, taking the lock per page
        (the staleOf convention), so a 250k-row read never holds the catalog for long.
        Thread-safe; meant to run off the GUI thread. */
    QVector<CatalogPathInfo> allPaths();

    /* Demote rows whose source file is gone, skipping unmounted volumes so an ejected
       card never reads as a mass deletion. Returns the number demoted. */
    int sweep();

    /*  RECONCILE ONE FOLDER AGAINST WHAT WAS ACTUALLY THERE. Given the paths a folder
        enumeration just found, demote every live row this folder holds that is not among
        them: those files are gone.

        WHY THIS IS NOT sweep(). sweep stats one file per row over the WHOLE catalog, so
        it can only run as a rare one-shot; this answers the same question for one folder
        with NO stat at all, because the caller has just listed the directory and that
        listing IS the truth. It is the write-back half of a folder scope -- the load
        reconciles the index against the filesystem, and this is where the index learns
        what the reconcile found.

        THE CALLER MUST HAVE ENUMERATED THE WHOLE FOLDER. A partial listing -- a load the
        user aborted, or one the memory cap cut short -- would demote everything it did
        not reach, so present must be complete or this must not be called. Demoting is
        recoverable (the next commit that sees the file promotes it again), but a search
        that silently stops finding half a folder is not a good way to find that out.

        caller names the call site for the "[Catalog] reconcile demoted" log line, which
        is written whenever anything is demoted: a wrong demotion has to be traceable to
        the code that asked for it.

        Returns the number demoted. */
    int reconcileFolder(const QString &folder, const QSet<QString> &present,
                        const QString &caller = QString());
    /* The per-folder SELECT reconcileFolder runs, exposed so tst_catalog can pin its
       query plan to image_folder (see the definition for what the wrong plan cost). */
    static const char *reconcileSelectSql();

    /* Clear the freshness stamp of these rows, so the index no longer answers for them
       and the next read goes to the file (MW::regenerateThumbnails). The rows stay
       catalogued; the re-read commits them fresh. Returns the number marked. */
    int markStale(const QStringList &paths);

    /* File-operation sync. Call via Utilities/fileops.h, not directly. */
    void onMoved(const QString &srcPath, const QString &dstPath);
    void onDeleted(const QString &fPath);
    /* A folder Winnow renamed or moved: every row under from, at any depth, re-keyed
       under to. Returns the rows carried. */
    int onFolderMoved(const QString &from, const QString &to);

    /* Drop every catalogued row. Does NOT touch the devPreview tables in the same
       file. */
    void clear();

    /*  LIBRARY DUPLICATES (Cache/duplicates.h, schema 32). Only live, readable rows
        with a capture time take part; a version is not a row here, so it never does.

        duplicateCandidates: every row whose candidate key (captured, ext, width, height)
        another row shares -- what a full check has to fingerprint.
        duplicateCandidatesFor: the same for the rows these pathkeys name -- the given
        rows AND the rows they share a key with, or nothing for a key nobody shares.
        duplicateFingerprinted: every row holding a fingerprint, which is what the status
        is derived from (a partial index keeps this a probe, not a table scan).
        setDuplicateFingerprints: store pixelHash / durationMs, in one transaction, ONLY
        where the row's stamps still match the ones it was read with -- a file that
        changed while it was being decoded keeps its NULL and is checked again. */
    QVector<DuplicateRow> duplicateCandidates();
    QVector<DuplicateRow> duplicateCandidatesFor(const QStringList &pathkeys);
    QVector<DuplicateRow> duplicateFingerprinted();
    int setDuplicateFingerprints(const QVector<DuplicateRow> &rows);

    /*  VERSION DISPLAY NUMBERS (Metadata/versions.h, schema 33). unnumberedVersionImages:
        image id -> path of every image with a version row whose number is still 0 (a
        row from before display numbers), for MW::storeVersionNumbers.
        setVersionNumbers: store each version's number on that image's rows. */
    QHash<qint64, QString> unnumberedVersionImages();
    void setVersionNumbers(qint64 imageId, const QList<VersionSummary> &versions);

    /*  WHO HEARS ABOUT A CHANGE TO THE ROWS, for the duplicates check. Both are called
        with the catalog mutex RELEASED (a hook may call back in), on whatever thread made
        the change, so a hook must only queue work.

        contentChanged: the pathkeys commit() INSERTED, or rewrote with new content stamps
        (its fingerprint was cleared), or brought back from Missing -- what has to be
        checked again. membershipChanged: rows left the live set or changed path
        (delete, forget, demote, move, clear) -- the status has to be re-derived, nothing
        has to be decoded. */
    void setContentChangedHook(std::function<void(const QStringList &pathkeys)> hook);
    void setMembershipChangedHook(std::function<void()> hook);

    /* catalog_meta, for state that belongs to the index (e.g. "duplicates_checked"). */
    QString metaValue(const QString &key);
    void setMetaValue(const QString &key, const QString &value);

private:
    Catalog() = default;
    Q_DISABLE_COPY(Catalog)

    /* The calling thread's connection, with the catalog's own lazy init done. May be
       closed -- every caller checks isOpen() and degrades to "no catalog". */
    QSqlDatabase dbLocked();
    /* The WHERE/FROM/binds a CatalogQuery compiles to, shared by search() and
       searchRows() so the two cannot disagree about what a query matches. Caller holds
       the mutex. */
    void buildQueryLocked(const CatalogQuery &cq, QString &from,
                          QStringList &where, QVariantList &binds);
    void ensureLoadedLocked();

    /* Id for a keyword PATH, inserting it if new. Memoised, so a folder commit costs one
       round trip per DISTINCT keyword rather than one per image. */
    qint64 keywordIdLocked(QSqlDatabase &db, const QString &path);
    /* Write one row's keyword links, replacing whatever it had. */
    void writeKeywordsLocked(QSqlDatabase &db, qint64 imageId, const CatalogRow &r);
    void writeFtsLocked(QSqlDatabase &db, qint64 imageId, const CatalogRow &r);
    void writeVersionsLocked(QSqlDatabase &db, qint64 imageId, const CatalogRow &r);
    // image id -> its versions, for the ids given (one query)
    QHash<qint64, QList<VersionSummary>> readVersionsLocked(QSqlDatabase &db,
                                                            const QList<qint64> &ids);

    mutable QMutex mutex;
    /* See beginQueuedCommit. Its own lock, never held with mutex. */
    QMutex queuedMutex;
    QWaitCondition queuedDone;
    int queuedCommits = 0;
    /* pathfold -> keyword.id, keyed on what the unique index is keyed on so the memo and
       the table cannot disagree about what identifies a keyword. Cleared by clear();
       otherwise it only grows, and a keyword id is stable for the life of the db. */
    QHash<QString, qint64> keywordIds;
    /* Which database the memo above describes, so pointing CacheDb at a different file
       invalidates it rather than mixing two files' primary keys. */
    QString loadedPath;

    /* See trackChangedPaths. Under mutex, like everything above. */
    void noteChangedLocked(const QString &path);
    qint64 changeSeqLocked(QSqlDatabase &db);
    QString metaLocked(QSqlDatabase &db, const QString &key);
    void setMetaLocked(QSqlDatabase &db, const QString &key, const QString &value);
    QHash<QString, CatalogRow> fetchRows(const QList<CatalogRow> &candidates,
                                         bool requireFresh);
    /* See setContentChangedHook. Set once at startup, read on any thread. */
    std::function<void(const QStringList &)> contentChangedHook;
    std::function<void()> membershipChangedHook;
    void notifyMembershipChanged() const { if (membershipChangedHook) membershipChangedHook(); }
    QVector<DuplicateRow> readDuplicateRowsLocked(QSqlQuery &q);
    bool trackingChanges = false;
    bool changedOverflow = false;
    QSet<QString> changedPaths;
    static constexpr int kMaxTrackedChanges = 20000;
};

#endif // CATALOG_H
