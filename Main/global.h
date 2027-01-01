#ifndef GLOBAL_H
#define GLOBAL_H

// --- Qt core + widgets (base includes) ------------------------
#include <QtCore>
#include <QtWidgets>
#include <QtConcurrent/QtConcurrent>

// --- Standard + Qt utilities ---------------------------------
#include <QColor>
#include <QModelIndexList>
#include <QStringList>
#include <QElapsedTimer>
#include <QAccessible>
#include <QMetaEnum>
#include <QMetaType>
#include <QMutex>
#include <type_traits>
#include <iostream>
#include <iomanip>

// --- Project headers ------------------------------------------
#include "popup.h"
#include "Utilities/utilities.h"
#include "Log/issue.h"
#include "Log/log.h"

// Before precompile header
// #include <QtWidgets>
// #include <QtConcurrent/QtConcurrent>
// #include <QColor>
// #include <QModelIndexList>
// #include <QStringList>
// #include <QElapsedTimer>
// #include <QtCore/QMetaType>
// #include <type_traits>
// #include <QMetaEnum>
// #include <QtCore/qobjectdefs.h> //
// #include <iostream>
// #include <iomanip>
// #include <QMutex>
// #include "popup.h"
// #include "Utilities/utilities.h"
// #include "Log/issue.h"
// #include "Log/log.h"

#define ICON_MIN	60
#define ICON_MAX	480  // 256 is default
#define EXISTS if (p.file.exists())

//#define "CLASSFUNCTION" QString::fromUtf8(metaObject()->className()) + "::" + __func__

namespace G
{
Q_NAMESPACE

    enum UserRoles {
        /* Row identity: the file path, or a version key (path + "/#v" + id) for a
           virtual copy. NOT a file path in general -- use SourcePathRole for file
           I/O. See Utilities/versionkey.h. */
        KeyRole = Qt::UserRole + 1,
        IconRectRole,                   // used in IconView
        // CachedRole,                     // used in ImageView, IconViewDelegate
        DupIsJpgRole,                   // manage raw/jpg pairs
        DupOtherIdxRole,                // manage raw/jpg pairs
        DupHideRawRole,                 // manage raw/jpg pairs
        DupRawTypeRole,                 // manage raw/jpg pairs
        ColumnRole,                     // used by Filters
        GeekRole,                       // used in TableView display of columns
        SourcePathRole,                 // read-only: the file on disk behind KeyRole
        /* Versions (virtual copies), column 0 -- see Utilities/versionkey.h */
        VersionIdRole,                  // read-only: 0 for a master, else the version id
        VersionCountRole,               // a master: how many versions it has
        VersionNameRole                 // a version: its name, else "v<number>"
        /* An AmbiguousKeywordRole lived here, marking a keyword the catalog had seen
           under more than one parent. Catalog schema 10 made a keyword's identity its
           full path, so the two Vancouvers are two items with two counts and there is
           nothing left to mark. */
    };

    // Per-row metadata read outcome, stored in MetadataStatusColumn.
    // NotAttempted -> MetaRead has not yet tried this row.
    // Failed       -> read was attempted but did not succeed (terminal).
    // Loaded       -> metadata successfully read into the model.
    enum MetaStatus {
        MetaNotAttempted = 0,
        MetaFailed       = 1,
        MetaLoaded       = 2
    };

    /* What ImageCache holds for a row, stored in IsCachedColumn (non-zero = cached, so
       a toBool() read still answers "is it cached"). Drawn as the thumbnail cache badge.
       Original  -> the file's own pixels: a raw's embedded JPG, or an unedited JPG/TIFF.
       Developed -> the recipe is in the pixels: a devPreview, a sensor-decoded raw, or a
                    non-raw the decoder developed. */
    enum CacheSource {
        CacheNone      = 0,
        CacheOriginal  = 1,
        CacheDeveloped = 2
    };

    /*
    dataModel setHorizontalHeaderItem in DataModel::DataModel must include all prior enum but
    not in the same order!
    */
    enum dataModelColumns {
        // items available for TableView in order
        // items read when new folder (core fields)
        PathColumn,
        RowNumberColumn,
        NameColumn,
        FolderNameColumn,
        NSThumbColumn,
        NSImageColumn,
        PickColumn,
        IngestedColumn,
        LabelColumn,
        RatingColumn,
        SearchColumn,
        TypeColumn,
        VideoColumn,
        SidecarColumn,
        ApertureColumn,
        ShutterspeedColumn,
        ISOColumn,
        ExposureCompensationColumn,
        DurationColumn,
        CameraMakeColumn,
        CameraModelColumn,
        LensColumn,
        FocalLengthColumn,
        FocusXColumn,
        FocusYColumn,
        GPSCoordColumn,
        ByteSizeColumn,
        WidthColumn,
        HeightColumn,
        ModifiedColumn,
        CreatedColumn,
        /* The capture DATE, "yyyy-MM-dd". READ-ONLY -- derived from Year, Month and Day
           by the row store, never written, so it costs a row nothing. INSERTED, not
           appended (2026-11-03), so it sits beside Created in the table: every column
           after it moved up one, and MW::migrateSortColumnLayout shifts the saved
           sortColumn indices to match. */
        DateColumn,
        // items read on demand (secondary metadata fields)
        YearColumn,
        /*  Month is the month NAME ("Jan".."Dec"), derived from Created beside Year
            and Day so the Filters panel can group on it -- see Datamodel/rowfields.h.
            Filter items are shown in calendar order, not alphabetically. */
        MonthColumn,
        DayColumn,
        CreatorColumn,
        MegaPixelsColumn,
        LoadMsecPerMpColumn,
        DimensionsColumn,
        AspectRatioColumn,
        IconAspectRatioColumn,
        OrientationColumn,
        RotationColumn,

        CopyrightColumn,
        TitleColumn,
        EmailColumn,
        UrlColumn,
        KeywordsColumn,
        MetadataReadingColumn,
        MetadataStatusColumn,       // tri-state G::MetaStatus: NotAttempted/Failed/Loaded
        IconLoadedColumn,
        RawRenderColumn,
        CompareColumn,
        // original values
        _RatingColumn,
        _LabelColumn,
        _CreatorColumn,
        _TitleColumn,
        _CopyrightColumn,
        _EmailColumn,
        _UrlColumn,
//        _OrientationColumn,
//        _RotationColumn,
        PermissionsColumn,
        ReadWriteColumn,

        // binary helpers
        OffsetFullColumn,
        LengthFullColumn,
        WidthOrigPreviewColumn,
        HeightOrigPreviewColumn,
        OffsetThumbColumn,
        LengthThumbColumn,
        samplesPerPixelColumn,
        isBigEndianColumn,
        ifd0OffsetColumn,
        ifdOffsetsColumn,
        XmpSegmentOffsetColumn,
        XmpSegmentLengthColumn,
        IsXMPColumn,
        ICCSegmentOffsetColumn,
        ICCSegmentLengthColumn,
        ICCBufColumn,
        ICCSpaceColumn,

        // image cache helpers
        CacheSizeColumn,
        IsCachingColumn,
        IsCachedColumn,
        AttemptsColumn,
        DecoderIdColumn,
        DecoderReturnStatusColumn,
        DecoderErrMsgColumn,

        OrientationOffsetColumn,
        RotationDegreesColumn,
        ShootingInfoColumn,
        SearchTextColumn,
        ErrColumn,
        /* True when the image has a non-identity Develop recipe in its sidecar. Drives the
           develop badge in the icon delegate. Appended (not inserted) so saved table
           column order/width settings, which are keyed by index, still line up. */
        DevelopColumn,
        /* Hash of that recipe, so a decoder thread can look this image's devPreview up in
           the devPreview cache. Appended for the same reason as DevelopColumn. */
        DevPreviewKeyColumn,
        /* Whether this image can be opened right now, as Catalog::Availability:
           Present, Offline (its volume is not mounted) or Missing (the volume is
           there and the file is not). Only meaningful in Catalog scope, where a
           row can outlive its file; a folder load leaves it Present because the
           filesystem just listed the file.

           Appended, not inserted, for the same reason as DevelopColumn: saved
           table column order and widths are keyed by index. */
        AvailabilityColumn,
        /* Hierarchical keyword paths from lr:hierarchicalSubject ie "Wildlife|Birds|
           Heron", parallel to KeywordsColumn's flat leaf names. Appended for the same
           reason as DevelopColumn. */
        KeywordPathsColumn,
        /* The keyword PATHS this image is filtered and searched on: every path it
           actually carries, plus every ANCESTOR PREFIX of each, de-duplicated
           (Metadata/keywordpaths.h -- keywordEffectivePaths then keywordPrefixExpand).
           So "Fauna|Bird|Heron" contributes three entries: "Fauna", "Fauna|Bird" and the
           whole path. This is what the Filters Keywords category and the catalog category
           both read.

           THE EXPANSION IS WHY FILTERING STAYS CHEAP. Because an ancestor is present on
           the row in its own right, filtering on it is QStringList::contains -- an exact,
           whole-element match -- with no separator awareness and no subtree walk in the
           per-row predicate, which runs on every row on every filter change.

           KeywordsColumn deliberately keeps the LITERAL dc:subject list rather than being
           replaced by this one, and that separation matters MORE under path identity, not
           less. The two are different facts and only one of them may ever be written back
           to a file: emitting this column as dc:subject would put every ancestor PATH
           ("Fauna", "Fauna|Bird") into a property that never held them.

           Appended for the same reason as DevelopColumn. */
        KeywordsAllColumn,
        /* The FULL PATH of the folder the image is in. FolderNameColumn is only the
           folder's NAME, and names repeat -- a library of 1,599 folders held 22 names
           used more than once -- so anything that must tell two folders apart reads
           this. Appended for the same reason as DevelopColumn. */
        FolderPathColumn,
        /* FolderPathColumn and every folder ABOVE it (FolderTree::ancestry), which is
           what the Filters Folders category filters on: "this folder and everything
           beneath it" becomes an exact QStringList::contains, the same move
           KeywordsAllColumn makes for keyword paths. READ-ONLY -- derived from
           FolderPathColumn by the row store, never written. */
        FolderPathsAllColumn,
        /* "True" when the image carries GPS coordinates (GPSCoordColumn is not empty),
           else "False" -- what the Filters GPS category groups on. READ-ONLY, derived
           from GPSCoordColumn by the row store and never written, like
           FolderPathsAllColumn. Text rather than bool so the filter item's label and
           the value it matches are the same string. */
        HasGPSColumn,
        /* The image's size and aspect AFTER its develop geometry (crop, straighten,
           perspective) -- what it looks like, where Width/Height/Dimensions/AspectRatio
           describe the FILE, and are read as the file's geometry by the zoom frame and
           the icon black-border code. A version has its own. Equal to the file's when
           there is no crop; BLANK when the image is developed but its recipe has not
           been read (a row from the catalog index). See DataModel::setCroppedGeometry.
           Appended for the same reason as DevelopColumn. */
        CroppedDimensionsColumn,
        CroppedAspectRatioColumn,
        /* The ids (as text) of the Collections the image is in, directly or through a
           child collection -- what the Filters Collections category filters on.
           NOT STORED IN THE ROW: collections
           are the user's, held in userdata.db, and change without the row changing,
           so DataModel::data answers it from a side table keyed by source path
           (DataModel::setCollectionMembership). READ-ONLY. Appended for the same reason
           as DevelopColumn. */
        CollectionsColumn,
        /* True for the images in the map pin the user clicked in the Map module -- what
           the Filters "Map pin" category filters on. NOT STORED IN THE ROW: a pin is a
           session-only choice, so DataModel::data answers it from a side table of row
           keys (DataModel::setMapPinKeys). READ-ONLY. Appended for the same reason as
           DevelopColumn. */
        MapPinColumn,
        /* The ids (as text) of the Places (Main/mwplaces.cpp) -- areas drawn on the map
           -- the image was taken inside: what the Filters "Places" category filters on.
           NOT STORED IN THE ROW: places are the user's, held in userdata.db, and an
           edit to one changes the answer without the row changing, so DataModel::data
           answers it from a side table keyed by source path
           (DataModel::setPlaceMembership). READ-ONLY. Appended for the same reason as
           DevelopColumn. */
        PlacesColumn,
        /* The Library duplicates status (Cache/duplicates.h): Duplicate, Okayed or none.
           NOT STORED IN THE ROW, like PlacesColumn: DataModel::data answers it from a
           side table keyed by row key (DataModel::setDuplicateStatus), because a check
           finishing, an okay or a trash elsewhere changes the answer without the row
           changing. READ-ONLY. EditRole the code, DisplayRole the word. The red ones
           are mirrored into CompareColumn, the "Duplicates found" filter. Appended for
           the same reason as DevelopColumn. */
        DuplicateColumn,
        /* True for the images "Show Duplicates of This Image" chose -- the selected
           duplicates and their twins: what the Filters "Duplicates of" category filters
           on. A session-only key set, like MapPinColumn (DataModel::setDuplicateTwinKeys).
           READ-ONLY. Appended for the same reason as DevelopColumn. */
        DuplicateTwinsColumn,
        /* Degrees a NEF's embedded previews are ALREADY turned by Nikon Capture,
           included in OrientationColumn (ImageMetadata::previewTurn,
           Metadata/previewturn.h). Appended for the same reason as DevelopColumn. */
        PreviewTurnColumn,
        /* The ORIGINAL capture date, as the image itself records it (EXIF, MakerNote,
           QuickTime) -- ImageMetadata::_createdDate. CreatedColumn differing from it is
           an edited capture date: the red '*' on Created* in the Metadata panel. Same
           text form as CreatedColumn. Appended for the same reason as DevelopColumn. */
        _CreatedColumn,
        /* True when CreatedColumn holds a CAPTURE date (from the image, the index or a
           Created* edit) rather than the file's birth time, which stands in for it until
           the metadata is read and stays for an image that records no date. Bursts are
           found only among these (DataModel::rebuildBursts). Appended for the same
           reason as DevelopColumn. */
        CaptureKnownColumn,
        /* BURSTS (Utilities/burstgroups.h): the burst an image is in, numbered 1..N in
           time order over what is loaded, 0 for none; and how many frames that burst
           has, 0 for none. A raw+JPG pair or a version is one frame with its file.
           Written whole by DataModel::rebuildBursts, never by anything else. */
        BurstColumn,
        BurstSizeColumn,
        /* True when BurstSizeColumn is not 0 -- what the Filters "Bursts" category and
           the query field burst:yes filter on. READ-ONLY, derived by the row store
           from BurstSizeColumn, like HasGPSColumn. */
        InBurstColumn,
        /* STACKS (Metadata/stacks.h): the stack's shared id ("" = in no stack) and the
           image's position in it, 0 = the stack's top. From the sidecar's winnow:Stack
           (or the catalog's mirror of it). The proxy sorts a stack together on its
           top's value (SortFilter::lessThan) and the delegate joins its cells with the
           stack rail. Appended for the same reason as DevelopColumn. */
        StackColumn,
        StackPosColumn,
        TotalColumns    // insert additional columns before this
    };

    // Errors
    extern QStringList issueList;

    enum ImageFormat {
        UseQt,
        Jpg,
        Tif,
        Heic
    };

    // used to pass externalApps from MW to AppDlg
    struct App {
        QString name;
        QString path;
        QString args;
    };

    // FolderOp used by MW, FSTree and DataModel
    enum class FolderOp : quint8 { Add, Remove, Toggle };
    Q_ENUM_NS(FolderOp)    // optional, enables nice string conversion via QMetaEnum

    /* Which engine decodes a RAW file to the shared WorkingImage (demosaic + global color /
       baseline luminance NR + start WB / black / white). Both converge on WorkingImage, so
       everything downstream (Develop, masked luminance NR, OutputTransform) is engine-agnostic.

         winnowDecodeRawEngine  in-house decoder (RawFormat::UnpackCfa -> Demosaic -> RawColor).
                                The portable baseline -- the ONLY engine on Windows, and the
                                canonical engine for focus stacking (cross-platform-deterministic,
                                CFA-level control).
         appleDecodeRawEngine   macOS Core Image (CIRAWFilter) front-end. High-quality GPU
                                demosaic + NR. macOS-ONLY: callers MUST fall back to
                                winnowDecodeRawEngine on non-mac (see G::decodeRawEngine). */
    enum class DecodeRawEngine : quint8 { winnowDecodeRawEngine, appleDecodeRawEngine };
    Q_ENUM_NS(DecodeRawEngine)

    /* Winnow's top-level operation mode (more may follow).
         Preview  fast image review: uses the embedded preview JPGs and keeps a large forward
                  cache of upcoming images.
         Develop  view/edit a SINGLE image at best quality (scene-linear raw decode); maintaining
                  a large forward cache is a low priority here.
       Entered with D; the status-bar dropdown at the extreme left switches either way
       (see PreviewSource below -- one control covers both). */
    enum class OperationMode : quint8 { Preview, Develop };
    Q_ENUM_NS(OperationMode)

    /*  WHICH SET OF IMAGES THE USER IS LOOKING AT.

        Folders = whatever the Folders/Bookmarks selection loaded. Catalog = the
        whole Library (every catalog; the local index today), searched across
        folders. It is ONE fact with its views -- the Source panel's Folders |
        Library toggle and the tree it shows, and the Filters title -- so it lives
        here and MW::setScope is the only thing that changes it. Before this the
        Filter dock owned the scope privately and the trees knew nothing about it,
        which is why selecting a folder and searching the catalog felt like two
        different applications. */
    enum class Scope : quint8 { Folders, Catalog };
    Q_ENUM_NS(Scope)

    /* Which of an image's two pictures the grid and the loupe show when NOT in Develop
       mode (in Develop the developed picture is the only sensible answer):

         Original   the camera's embedded preview / the plain decode -- as shot.
         Developed  the image rendered through its saved develop recipe (the devPreview),
                    falling back to Original when no devPreview exists.

       Persisted, unlike operationMode. Set through MW::setPreviewSource, which rebuilds
       the icons and the image cache because it changes what a cached decode MEANS. */
    enum class PreviewSource : quint8 { Original, Developed };
    Q_ENUM_NS(PreviewSource)

    /* Long-edge cap, in pixels, for the devPreview written to the devPreview cache.
       kDevPreviewSizeFull (0) means no cap -- encode at full sensor resolution, which is
       what makes a developed image browsable and zoomable without a raw decode. */
    constexpr int kDevPreviewSizeFull = 0;
    constexpr int kDevPreviewSizeLarge = 4096;
    constexpr int kDevPreviewSizeScreen = 2560;

    /* JPEG quality for the devPreview tier, entered as a number. 90 is the default and
       Qt's JPEG handler disables chroma subsampling only ABOVE it, so 91+ writes 4:4:4 at
       roughly double the size. The floor is 40 rather than 1 because below it JPEG starts
       showing blocking on smooth tone at any zoom, which defeats a preview meant to be
       looked at. The sidecar THUMBNAIL tier is not covered by this -- it is a 256 px grid
       icon and stays at its own fixed quality. */
    constexpr int kDevPreviewQualityDefault = 90;
    constexpr int kDevPreviewQualityMin = 40;
    constexpr int kDevPreviewQualityMax = 100;

    // Generic stringify function
    template <typename Enum>
    inline QString enumClassToString(Enum value)
    {
        static_assert(std::is_enum_v<Enum>, "enumToString requires an enum type");
        const QMetaEnum me = QMetaEnum::fromType<Enum>();
        if (!me.isValid()) return {};
        if (const char* key = me.valueToKey(static_cast<int>(value)))
            return QString::fromLatin1(key);
        return {};
    }

    /* Return and Enter are the same command key everywhere in Winnow: every operation
       bound to one must also fire on the other.  The Enter key (numeric keypad Enter,
       or Fn+Return on a MacBook) reports Qt::Key_Enter and ALSO sets
       Qt::KeypadModifier, so a "bare key" test written as
       `e->modifiers() == Qt::NoModifier` silently rejects it -- use bareModifiers()
       for those gates.  See notes/Documentation.txt "Return and Enter". */
    inline bool isEnterKey(int key) {
        return key == Qt::Key_Return || key == Qt::Key_Enter;
    }
    inline bool isEnterKey(const QKeyEvent *e) {
        return e && isEnterKey(e->key());
    }

    // Modifiers with KeypadModifier removed, for `== Qt::NoModifier` style gates.
    inline Qt::KeyboardModifiers bareModifiers(const QKeyEvent *e) {
        return e->modifiers() & ~Qt::KeypadModifier;
    }

    // mutex
    extern QWaitCondition waitCondition;
    extern QMutex gMutex;

    extern QThread* guiThread;

    // flow
    // extern bool stop;
    // extern bool removingFolderFromDM;
    // extern bool removingRowsFromDM;
    extern std::atomic<bool> stop;
    extern std::atomic<bool> removingFolderFromDM;
    extern std::atomic<bool> removingRowsFromDM;
    extern bool isInitializing;

    // datamodel
    // extern bool iconChunkLoaded;
    // extern int dmInstance;
    /*  TWO DIFFERENT QUESTIONS, two flags.
        isModifyingDatamodel: MW is TEARING DOWN / STARTING a load -- set by
        folderSelectionChange and loadCatalogScope, cleared by MW::stop (which a replacing
        load calls at once) or at MW::metadataComplete. Gates folder and bookmark clicks,
        which is why a replacing load can still be interrupted by the next click.
        isLoadRunning: a load's fill or metadata read is IN PROGRESS -- the model is not
        yet complete. Set by the same two paths (after their stop()), cleared at the top
        of MW::metadataComplete or by MW::stop. Gates work that must wait for the whole
        model: filters, version rows, the catalog scanner, the scroll-in sweep. */
    extern std::atomic<bool> isModifyingDatamodel;
    extern std::atomic<bool> isLoadRunning;
    // "Has MetaRead finished?" — true when every row has been attempted (== model
    // ready). A LIVE value: republished on every DataModel::addMetadataForItem as
    // isMetaReadFinished(), and reset false the instant a row is inserted or a new
    // folder loads, so it self-corrects (a fresh insert makes it false at once).
    // Read by the app-wide gates (sort/filter/status/cache) and polled by
    // MetaRead::allMetaIconLoaded. Prefer dm->isMetaReadFinished() where a
    // race-free point-in-time check is needed (e.g. MW::refresh).
    extern std::atomic<bool> allMetadataAttempted;
    extern std::atomic<bool> iconChunkLoaded;
    extern std::atomic<int> dmInstance;

    extern bool useMyTiff;
    extern bool useMissingThumbs;
    extern bool suppressTiffWarnings;   // silence libtiff warning messages to the console

    // limit functionality for testing
    extern bool useApplicationStateChanged;
    extern bool useZoomWindow;
    extern bool useImageCache;
    extern bool useImageView;
    extern bool useInfoView;
    extern bool useDWCollapse;   // master switch for dock collapse/expand/solo mode
    extern bool useDockTitleGraphic;   // master switch: show a graphic instead of text on dock tabs
    extern bool useMultimedia;
    extern bool useLamaSpotFill;   // spot tool heals with LaMa (GPU) instead of MI-GAN
    /* The unified Filter dock: one panel with a Folders/Catalog scope switch over one
       category vocabulary, replacing the separate Filters and Catalog panels. False
       restores both panels exactly as they were -- an escape hatch while this proves out,
       not a shelved feature. It is read at dock-creation time, so it takes a restart to
       change. */
    extern bool useFilterPanel;
    extern bool useBrushEraseStroke;   // false = Opt always means Subtract, never erase
    extern int  spotFillCorrectMode;   // model-path heal correction 0-3, see global.cpp
    extern bool spotFillGrain;         // match surround grain into the heal (N toggles)
    extern bool useUpdateStatus ;
    extern bool useFilterView;      // not finished
    extern bool useReadIcons;
    extern bool useReadMeta;
    extern bool useFSTreeCount;
    extern bool useProcessEvents;

    extern QSettings *settings;

    extern bool isLogger;
    extern bool isFlowLogger;
    extern bool sendLogToFile;
    extern bool isRunByExtern;
    extern QFile logFile;

    extern bool isIssueLogger;
    extern bool showIssueInConsole;
    extern QFile issueLogFile;

    extern bool sendLogToConsole;
    extern bool FSLog;              // Focus Stack remote log
    extern bool embelLog;           // Embellish remote

    extern bool showAllEvents;
    extern bool isDev;
    extern bool isRemote;

    // Rory version
    extern bool isRory;


    extern bool loadOnlyVisibleIcons;
    extern std::atomic<quint64> availableMemoryMB;
    extern int winnowMemoryBeforeCacheMB;
    extern int metaCacheMB;

    /* Memory-overrun guardrail.
       memoryAbortMB: hard cap on the process's resident footprint (MB).
                      When MetaRead's periodic check sees the footprint
                      exceed this, it aborts the load and surfaces a
                      dialog. Tunable; default 6000.
       memoryOverrunFlag: latched true when the cap is breached so other
                          subsystems (MetaRead readers, ImageCache,
                          DataModel slots) can short-circuit cheaply
                          without re-probing the OS. */
    extern quint64 memoryAbortMB;
    extern std::atomic<bool> memoryOverrunFlag;
    quint64 processFootprintMB();
    quint64 computeMemoryAbortMB(quint64 totalRamMB);

    struct WinScreen {
        QString adaptor;
        QString device;
        QString profile;
    };
    extern QHash<QString, WinScreen> winScreenHash;
    extern QString winOutProfilePath;
    extern int displayPhysicalHorizontalPixels; // current monitor
    extern int displayPhysicalVerticalPixels;   // current monitor
    extern int displayVirtualHorizontalPixels;  // current monitor
    extern int displayVirtualVerticalPixels;    // current monitor
    extern qreal actDevicePixelRatio;           // current monitor
    extern qreal sysDevicePixelRatio;           // current monitor

    extern QString trash;

    extern int maxIconSize;
    extern int minIconSize;
    extern int maxIconChunk;

    /* Just-in-time thumbnail caching -- a user preference ("Cache thumbs just in time"),
       not a testing flag. When false, icons are cached brute-force for the whole folder if
       they fit the memory budget, and otherwise in a window the size of the user's
       thumbnail ceiling. When true, the window is THE SCREENS AROUND THE VISIBLE PAGE
       (iconChunkFloor: 3x the visible icons, minimum 256) and memory does not enter into
       it -- the point is a small read-ahead, not a large one that happens to fit.
       jitIconCacheMemFraction still sizes the brute-force budget.
       See DataModel::resolveIconChunkSize. */
    extern bool   useJitIconCache;
    extern double jitIconCacheMemFraction;

    /* Single flag gating both ImageCache and MetaRead caching progress. When false,
       progress is neither calculated nor displayed (see ImageCache::updateStatus,
       MetaRead::dispatch and the Progress widget). */
    extern bool   showCacheProgress;

    /* Published by ImageCache::memChk = the memory (MB) the image cache still intends to
       claim on top of what it already holds (maxMBCeiling - current). DataModel subtracts
       this from the thumbnail budget so the two caches don't fight over the same memory.
       0 = not yet known (e.g. before the image cache has run). */
    extern std::atomic<qint64> imageCacheHeadroomMB;

    /* Test override for Scope 3, so the shrink / evict / hysteresis path can be validated
       deterministically without starving the machine. See DataModel::memoryPressureLevel
       and applyIconCachePressure.
         -1 = use the real signal (availableMemoryMB)
          0 = normal AND memory recovered     -> latch releases after cooldown
          1 = warn                            -> window halved, latched
          2 = critical                        -> window clamped to visible page, latched
          3 = normal BUT memory not recovered -> reaches release branch, held by high-water
       (3 reports level 0 but forces the release path's roomy check false, so the
        "stays latched because memory hasn't recovered" branch is testable.) */
    extern int iconPressureTestLevel;

    /* When true, DataModel::setIcon1 / setValDm emit dataChanged to the views only when the
       affected row is currently visible. Off-screen rows are stored without notification and
       paint correctly when scrolled into view — avoiding the per-icon dataChanged -> proxy
       + 3-view slot propagations during a bulk load. Set false to restore always-emit. */
    extern bool useVisibleOnlyIconEmit;

    /* When true, DataModel::addFolder adds a folder's rows with a single setRowCount insert
       and fills their data with the model's signals blocked, emitting one dataChanged for
       the range — instead of one rowsInserted + ~20 dataChanged per file.

       DEFAULT OFF: that single wide dataChanged over the whole inserted block makes the
       sorting-enabled proxy/tableView re-sort the block descending (folders loaded Z-A
       instead of A-Z). The per-row loop preserves A-Z, and measured load latency is
       unchanged — the per-icon win comes from useVisibleOnlyIconEmit, not from this.
       Leave false unless the reordering is fixed first. */
    extern bool useBatchedFolderInsert;

    /*  PROBE SWITCHES ------------------------------------------------------------------
        EVERY probe's on/off flag lives here, and nowhere else. A probe is diagnostic
        tracing left in the code after the investigation that needed it: the flags are
        defined together in global.cpp so "is anything instrumenting the build?" is one
        place to look, and so a probe cannot be shipped on by accident because its switch
        was a file-static three directories away. All default false.

        They stay SEPARATE flags rather than one master switch because each probe answers
        a different question -- a load, a cull, a context menu -- and arming everything at
        once buries the thing being looked for.

        Arming: Help > Diagnostics, a --flag at startup (see main.cpp), or edit the
        default in global.cpp and rebuild for the ones with no UI. The counters these
        probes accumulate are further down; only the switches belong in this block.
    */

    /* When true, DataModel emits concise [PERF] timing lines for the Phase 1 folder
       load (enumerate+sort vs model/proxy/view insert, plus total wall time). Used to
       A/B load-pipeline changes against the recursive pictures tree. */
    extern bool isPerfProbe;

    /* When true the ingest probe (Utilities/ingestprobe.h) records the selection ->
       loupe path and the classification keys, and prints [INGEST] lines for anything
       abnormal. Armed and read from Help > Diagnostics; off in production, where the
       cost is one relaxed atomic load at each hook site. */
    extern std::atomic<bool> isIngestProbe;

    /* When true the panel probe (Utilities/panelprobe.h) records the dock-geometry
       negotiation -- marks, resizes, sizing requests and min/max pins -- so a panel
       that comes up narrow, or a thumbDock shorter than one icon cell, can be traced to
       the step that wrote the bad number. Armed from Help > Diagnostics (persisted, so
       it also arms the NEXT launch) or with --panelprobe; off in production, where the
       cost is one relaxed atomic load at each hook site. */
    extern std::atomic<bool> isPanelProbe;

    /* Develop slider-drag latency probe. When true, MW::developParamsChange logs per-stage
       timings (copy / Apply / ToImage / rotate / preview) for each re-render so the dominant
       cost can be measured before optimising. */
    extern bool isReportDevelopTime;

    /* Context-menu "Copy path" probe: MW's event filter, the action's hovered/changed
       state and the slot itself print [COPYPATH] lines. For the intermittent dead first
       right-click in Folders / Bookmarks -- the tell is no popup. Fix parked; the tracing
       is left in because reproducing it takes a session. */
    extern bool isCopyPathProbe;

    /* IconView wheel probe: logs each wheel/trackpad event's phase, delta and the scroll
       it produced. Only phase() == NoScrollPhase distinguishes a mouse wheel from a
       trackpad, and delta size cannot count clicks, so wheel work is measured, not
       reasoned about. */
    extern bool isWheelProbe;
    /*  --------------------------------------------------------------------------------- */

    /* When true, DataModel::addFolder throttles its "Searching for images…" progress
       message (emit centralMsg) to ~50 ms. Each emit drives MW::setCentralMessage, which
       does a synchronous repaint(); firing it once per folder cost ~1.3 s over a 1333-folder
       recursive tree. Set false to restore the per-folder emit (A/B baseline). */
    extern bool throttleFolderLoadMsg;

    /* Selects the RAW decode engine (see DecodeRawEngine). Defaults to the portable in-house
       engine; appleDecodeRawEngine is honoured only on macOS and otherwise falls back to
       winnowDecodeRawEngine. A/B knob for the Core Image vs in-house decode paths. */
    extern DecodeRawEngine decodeRawEngine;
    extern OperationMode operationMode;     // Preview (fast review) vs Develop (best-quality single image)
    extern Scope scope;                     // Folders (loaded set) vs Catalog (whole index)
    /*  Cache the browsing thumbnail in the local index (Cache/thumbcache.h) as
        each icon is decoded, so scrolling a large catalog later is a database
        read rather than a file open per row. The write costs a JPEG encode on
        the loader thread, once per image ever, and is skipped when the index
        already holds a current thumbnail. */
    /*  Populate a row's metadata from the local index when the catalog already
        holds it and the file has not changed, instead of opening the file and
        walking its header (~20 ms for a raw). DEFAULT OFF: it changes the
        contract between the loader and the decoder -- see "Metadata From the
        Index" in Documentation.txt -- and wants real-app use before it becomes
        the default. */
    /*  How many images a single catalog search will return and load. It used to
        be a constant in two panels; it is a setting because it is the same trade
        the thumbnail ceiling is -- how much of a large library to bring in at
        once -- and only the person looking at the screen can weigh it.

        The count REPORTED is always the true total, so a user seeing a subset is
        told so. Zero means no limit. */
    extern int maxSearchResults;
    extern bool useIndexMetadata;
    /*  Stat the rows that scroll into view and re-read any the catalog can no longer
        vouch for -- see Cache/scrollverify.h. A row filled from the index is otherwise
        trusted until something else happens to revisit it, so keywords edited in
        Lightroom (which rewrites the sidecar and never touches the raw) go on showing
        their old value in Catalog scope. DEFAULT ON: it corrects wrong data, and the
        cost was measured before it was written -- a stat is ~137x cheaper than a read,
        and only the visible window is asked. */
    extern bool useScrollInVerify;
    /*  RESCAN THE CATALOG SCOPE WHEN THE USER SELECTS THE LIBRARY. The index goes stale
        the moment somebody adds or deletes a folder outside Winnow, and the only cure
        today is remembering to press Scan. Selecting the Library says "show me all of
        it", so it is where the check belongs. DEFAULT ON, because the scan skips
        unchanged folders for one stat per file, yields to browsing, and reports only when
        it found something. See MW::maybeAutoScanCatalog. */
    extern bool autoScanCatalog;
    /*  The floor between two AUTOMATIC scans, in minutes -- selecting the Library more
        often than this does nothing. The Scan button ignores it. */
    extern int autoScanCatalogMinutes;
    extern bool cacheThumbnails;
    extern qint64 thumbCacheMaxBytes;
    extern PreviewSource previewSource;     // Original (as shot) vs Developed (devPreview)
    /* Long-edge cap for a written devPreview; one of the kDevPreviewSize* values. */
    extern int devPreviewMaxEdge;
    /* JPEG quality for a written devPreview; one of the kDevPreviewQuality* values. */
    extern int devPreviewQuality;
    /* LRU byte cap for the on-disk devPreview cache. Applied to DevPreviewCache at
       startup and whenever the preference changes. */
    extern qint64 devPreviewCacheMaxBytes;
    /* When true, a folder load queues a background devPreview build for every edited
       image that has no current devPreview. OFF by default: building one means decoding
       and rendering the image, which is exactly the work the byproduct rule avoids. */
    extern bool buildDevPreviewsInBackground;
    /* autoDevPreviews (Main/autodevpreviews.cpp): build devPreviews for the THUMBNAILS ON
       SCREEN, nearest the current image first, whenever the user pauses, and harvest
       slow non-raw decodes. ON by default: the scope is what is on screen, it waits for
       the read-ahead, and it gives way to any input. Read on decoder threads
       (ImageDecoder::offerHarvest) as a plain flag, like the other preferences. */
    extern bool autoDevPreviews;
    /* Run mode for the heavy PMRID raw denoise (the Develop dock's "Auto run" checkbox).
       true: run automatically on select / entering Develop / a denoise-param settle.
       false: only when "Denoise" is ticked by hand. Persisted to QSettings
       Develop/autoRunDenoise.

       Global rather than an MW member because it is part of the RENDER IDENTITY: it decides
       whether PMRID is baked into a default-render devPreview, so Metadata::defaultRenderKey
       must hash it, and that runs on ImageCache decoder threads which cannot reach MW. */
    extern bool autoRunDenoise;
    /* "Auto-remove chromatic aberration on raw files": an UNSET EditParams::removeCA
       follows it for a raw (off for anything else). Persisted to QSettings
       Develop/autoRemoveCA, default off. Global for autoRunDenoise's reason: it changes
       the default render, so Metadata::defaultRenderKey / devPreviewKey must hash it. */
    extern bool autoRemoveCA;
    /* "Lens profile on raw files": an UNSET EditParams::lensProfile follows it for a raw.
       Develop/autoLensProfile, default off; hashed by defaultRenderKey / devPreviewKey
       for autoRemoveCA's reason. */
    extern bool autoLensProfile;
    /* The REMEMBERED "Denoise raw" amounts (0..1): the last Lum / Color the user set,
       which an image with UNSET amounts (EditParams::denoiseLuma == -1) renders with.
       Persisted to QSettings Develop/denoiseLumaDefault / denoiseChromaDefault, seeded
       from EditParams::kDefaultDenoise*. Global for autoRunDenoise's reason: they change
       the render of untouched images, so defaultRenderKey / devPreviewKey hash them. */
    extern float denoiseLumaDefault;
    extern float denoiseChromaDefault;

    /* Gate for the OPTIONAL debounce-while-editing write of per-image Develop settings to the XMP
       sidecar (a short time after edits settle). Navigate-away / quit / pre-op flushes always run
       regardless of this flag. Default true; turn off to avoid mid-edit disk writes. */
    extern bool isDevelopDebounceWrite;

    /* Phase-2 probe: count of Thumb::loadThumb 100ms retry waits (file-open contention with
       ImageCache) across all reader threads. Reset in MetaRead::initialize, reported in
       MetaRead::allFinished. High count => the retry loop is a real staller. */
    extern std::atomic<int> probeThumbRetryCount;
    /* Phase-2 probe: how many rows the local index answered, and how many it could not.
       Without these an A/B of G::useIndexMetadata cannot tell "the index made no
       difference" from "the index was never consulted", which are opposite conclusions. */
    extern std::atomic<int> probeIndexMetaHits;
    extern std::atomic<int> probeIndexMetaMisses;
    /* Phase-2 probe: WHERE the ~20 ms of an icon goes. Icons are ~95% of phase 2 (see
       Documentation.txt > Caching > "What Phase 2 Actually Costs"), and the 20 ms had
       never been decomposed -- file read, JPEG decode, scale, rotate and the thumbnail
       cache write were all one number. Accumulated in nanoseconds across the Reader
       threads, so they sum to more than the wall clock. */
    extern std::atomic<qint64> probeIconDevThumbNs;   // loadDevThumb (sidecar preview)
    extern std::atomic<qint64> probeIconLoadNs;       // the loader loop: read + decode
    extern std::atomic<qint64> probeIconScaleNs;      // scaled() + convertTo()
    extern std::atomic<qint64> probeIconOrientNs;     // checkOrientation
    extern std::atomic<qint64> probeIconCacheNs;      // ThumbCache::putImage
    extern std::atomic<qint64> probeIconCacheGetNs;   // ThumbCache::getImage (before any decode)
    extern std::atomic<int>    probeIconCacheHits;    // getImage returned an image
    extern std::atomic<int>    probeIconCacheMisses;
    /*  INSIDE A CACHE HIT. cacheGet is 4-5 ms per hit with the LRU write already off the
        read path, which is far too much for one indexed SELECT, and the total cannot say
        which part it is. All four are summed across the Reader threads, so lock time is
        real contention between them rather than time anything spent working. */
    extern std::atomic<qint64> probeThumbStatNs;      // QFileInfo exists/size/lastModified
    extern std::atomic<qint64> probeThumbLockNs;      // waiting for ThumbCache::mMutex
    extern std::atomic<qint64> probeThumbSqlNs;       // prepare + exec + next + read blob
    extern std::atomic<qint64> probeThumbDecodeNs;    // loadFromData + scale + convertTo
    extern std::atomic<int>    probeThumbStamps;      // LRU stamps queued to the writer
    /*  THE OTHER SIDE OF THE SAME MUTEX: how long the WRITER thread holds it, and how
        many stamp transactions it opened to do so. A reader's lockWait can only be
        explained by a holder, and these name it -- the read path itself now takes the
        lock for a pointer, so anything left is the writer. */
    extern std::atomic<qint64> probeThumbWriterHoldNs;   // mMutex held: the transactions
    extern std::atomic<qint64> probeThumbWriterPrepNs;   // stat + skip-check + JPEG encode
    extern std::atomic<qint64> probeThumbEvictNs;        // mMutex held: evictLocked
    extern std::atomic<int>    probeThumbEvicts;
    extern std::atomic<int>    probeThumbStampBatches;
    extern std::atomic<int>    probeIconCount;
    /*  HOW MANY PER-ROW dataChanged NOTIFICATIONS ACTUALLY REACH THE VIEWS, and how many
        the visible-row throttle suppressed. On macOS each one that gets through makes the
        Cocoa accessibility bridge rebuild its element array for every row in the model,
        so this is the count that decides whether a large load stalls. Printed on the GUI
        stall line, because the question it answers -- "is the throttle actually
        throttling?" -- is exactly the question a stall raises. */
    extern std::atomic<int>    probeEmitVisible;
    extern std::atomic<int>    probeEmitSuppressed;

    extern QColor textColor;
    extern QColor darktextColor;
    extern QColor backgroundColor;
    extern QColor disabledColor;
    extern QColor header1Color;
    extern QColor header2Color;
    extern QColor header3Color;
    /*  Caption color for the subpanel headers inside a Develop scope (Basic, Color,
        Mask, Submasks, ...). Not the Scope or Raw bands, which sit above the scope and
        keep header2Color. Separate from header2Color so these can differ from the rest
        of the app's property editors (Preferences, Embellish). */
    extern QColor scopeSubheaderColor;
    extern QColor borderColor;
    extern QColor tabWidgetBorderColor;
    /*  A keyword an image carries that is NOT in the keyword list. One color so the
        Filters Keywords items and the Keywords dock tags read as the same thing. */
    extern QColor unfiledKeywordColor;
    /*  A Keywords dock keyword-list row the current image carries (dull yellow). */
    extern QColor appliedKeywordColor;
    /*  THE FRAMELINE: the 1px line in color mb (backgroundShade + 15) that borders every
        panel and the central widget. Set by WidgetCSS::css(); WidgetCSS::frameLine() is
        the same line as a stylesheet border value. See FrameLineBox (dockwidget.h).
        frameLineRadius rounds the panel corners and is the button radius too: WidgetCSS
        builds brInteractive from it, so panels and buttons cannot drift apart. */
    extern QColor frameLineColor;
    extern int frameLineWidth;
    extern int frameLineRadius;
    extern QColor pushButtonBackgroundColor;
    extern QColor scrollBarHandleBackgroundColor;
    extern QColor helpColor;
    extern QColor selectionColor;
    extern QColor mouseOverColor;
    extern QColor appleBlue;
    /*  Shared semantic colors. Values in WidgetCSS::styleGlobals. */
    extern QColor developColor;         // amber: image has develop edits
    extern QColor excludedColor;        // red: excluded filter item, invalid query value
    extern QColor overLimitColor;       // orange: folder over the subfolder limit
    extern QColor selectedOptionColor;  // yellow: the selected option in "A | B" choices
    extern QColor attentionColor;       // yellow: "look here" (filtering, scope caption)
    extern QColor mostSelectedColor;    // light grey: the current (most selected) thumb border
    extern QColor accentTealColor;      // Develop accent: curve points, region handles
    extern QColor glyphColor;           // the grey drawn into toolbar glyph pngs
    extern QColor resetGlyphColor;      // the red drawn into reset.png
    extern QColor popupKeyColor;        // red: key names in popup messages
    extern QColor secondaryTextColor;   // grey: notes and labels beside the main text
    extern QColor darkRed;              // dark red: an edited value's marker (Created*)
    extern QColor findMatchColor;       // dull amber: every find-bar hit in a help page
    extern QColor findCurrentColor;     // bright amber: the current find-bar hit
    /*  text in popupKeyColor, bold unless bold is false: "Press " + keyHtml("Esc") */
    QString keyHtml(const QString &text, bool bold = true);
    /*  text in secondaryTextColor, as a rich-text span */
    QString secondaryHtml(const QString &text);
    /*  c with its alpha replaced */
    QColor withAlpha(const QColor &c, int alpha);
    /*  c as a stylesheet "rgba(r, g, b, a)", alpha 0-255 */
    QString cssRgba(const QColor &c);
    /*  Status, alert and error colors. Values in WidgetCSS::styleGlobals. */
    extern QColor errorColor;                       // red: error text (cssError), input errors
    extern QColor warningColor;                     // yellow: warning text (cssWarning), token warning
    extern QColor okColor;                          // green: ok status (cssOk)
    extern QColor iconCachePressureColor;           // orange: status dot, icon cache under test pressure
    extern QColor iconCacheJitColor;                // blue: status dot, JIT icon caching
    extern QColor alertShowStopperColor;            // Develop alert: show stopper
    extern QColor alertWarningColor;                // Develop alert: warning
    extern QColor catalogOwedColor;                 // catalog editor: the clause that asks for an action
    extern QColor folderNotFoundColor;              // Find Duplicates: folder that does not exist
    extern QColor appMissingColor;                  // External apps: program not found
    extern QColor maskOverlayDefaultColor;          // Develop mask overlay until the user picks one
    /*  Indicator palettes (thumbnails, trees, dialogs, progress, map). Values in
        WidgetCSS::styleGlobals. */
    extern QColor pickColor;                        // thumb + loupe badge: picked
    extern QColor rejectColor;                      // thumb + loupe badge: rejected
    extern QColor ingestedColor;                    // thumb: ingested
    extern QColor thumbSelectedColor;               // thumb: selected border
    extern QColor thumbUncachedColor;               // thumb: not in ImageCache
    extern QColor thumbPartialPreviewColor;         // thumb: reduced or embedded preview
    extern QColor thumbDevPreviewColor;             // thumb: full-size preview
    extern QColor sidecarColor;                     // thumb: has a sidecar
    extern QColor stackRailColor;                   // thumb: the rail joining a stack
    extern QColor stackRailEndColor;                // thumb: a stack's first and last dash
    extern QColor stackCollapsedColor;              // thumb: stacks badge, stack collapsed
    extern QColor offlineColor;                     // thumb: volume not mounted
    extern QColor missingColor;                     // thumb: file gone
    extern QColor cloudColor;                       // thumb + Folders: in a cloud drive
    extern QColor duplicateColor;                   // thumb number badge: duplicate
    extern QColor duplicateOkColor;                 // thumb number badge: okayed
    extern QColor viewportLightColor;               // thumb: zoom viewport rectangle, outer
    extern QColor viewportDarkColor;                // thumb: zoom viewport rectangle, inner
    extern QColor classificationTextColor;          // loupe rating text
    extern QColor classificationOnYellowTextColor;  // loupe rating text on the yellow label
    extern QColor libraryColor;                     // LibTree: Library row
    extern QColor collectionColor;                  // Collections
    extern QColor queryColor;                       // Queries
    extern QColor targetCollectionColor;            // the target collection
    extern QColor propertySelectedTextColor;        // property editor: selected item text
    extern QColor auditSuspectColor;                // Keyword Audit: suspect
    extern QColor auditSuggestedColor;              // Keyword Audit: suggested
    extern QColor auditMissingColor;                // Keyword Audit: missing
    extern QColor auditCorrectColor;                // Keyword Audit: keywords right
    extern QColor auditDecidedColor;                // Keyword Audit: replace/remove/add/applied
    extern QColor auditNoThumbColor;                // Keyword Audit: no thumbnail
    extern QColor progressFocusStackColor;          // status bar progress: Focus Stack
    extern QColor progressDemosaicColor;            // status bar progress: Demosaic
    extern QColor progressDevPreviewColor;          // status bar progress: Dev Previews
    extern QColor progressPresetAutoColor;          // status bar progress: Auto Settings
    extern QColor progressCatalogColor;             // status bar progress: catalog scan
    extern QColor progressCatalogLoadColor;         // status bar progress: catalog load
    extern QColor progressExportColor;              // status bar progress: Export
    extern QColor progressDuplicatesColor;          // progress row: duplicates check
    extern QColor progressEditColor;                // progress row: metadata edit writes
    extern QColor mapPinColor;                      // Map: pin
    extern QColor mapPlaceColor;                    // Map: place outline
    extern QColor mapAxisHandleColor;               // Map: place axis handles
    extern QColor mapRotateHandleColor;             // Map: place rotate handle
    extern QColor mapOverlayBgColor;                // Map: control/banner/preview background
    extern QColor mapOverlayTextColor;              // Map: control/banner/preview text
    extern QColor mapOverlayBorderColor;            // Map: preview border
    extern QString lightgray;
    extern QString darkgray;
    extern QString lightpurple;
    extern QString darkpurple;
    extern QString lightblue;
    extern QString darkblue;
    extern QString lightyellow;
    extern QString darkyellow;
    extern QString lightorange;
    extern QString darkorange;
    extern QString lightred;
    extern QString darkred;
    extern QString lightcyan;
    extern QString darkcyan;
    extern QString lightgreen;
    extern QString darkgreen;
    extern QString lightteal;
    extern QString darkteal;
    extern QString lightmaroon;
    extern QString darkmaroon;
    extern QString lightpink;
    extern QString darkpink;
    extern QString lightmagenta;
    extern QString darkmagenta;

    /* The ONE color the Develop mask overlay is painted in (veil + per-submask
       preview). User-pickable from the Mask panel's swatch row; persisted as
       "Develop/maskOverlayColor" and seeded by the DevelopProperties ctor. */
    extern QColor maskOverlayColor;

    /* Show the image desaturated while the mask overlay is painted, so the colored
       veil separates from the picture (a red veil over a red subject reads as noise).
       Toggled from the Mask panel's swatch row, persisted as
       "Develop/maskOverlayGrayscale" and seeded by the DevelopProperties ctor. It is a
       VIEW effect only (ImageView::drawForeground) -- the render and the export are
       untouched. */
    extern bool maskOverlayGrayscale;

    extern QColor labelNoneColor;
    extern QColor labelRedColor;
    extern QColor labelYellowColor;
    extern QColor labelGreenColor;
    extern QColor labelBlueColor;
    extern QColor labelPurpleColor;

    extern QStringList ratings;
    extern QStringList labelColors;

    extern double iconOpacity;

    /* Mouse wheel / trackpad sensitivity, 1 - 100 = percent of maximum sensitivity
       (100 = most sensitive).  IconView uses it directly (distance and damping per
       wheel click); ImageView and VideoView, where the preference is the amount of
       spinning required before the next image, use wheelSpinThreshold(). */
    extern int wheelSensitivity;
    extern bool wheelSpinning;
    int wheelSpinThreshold();

    extern QString mode;
    extern QString fileSelectionChangeSource;
    extern bool autoAdvance;

    extern int fontSize;                        // in pixels
    extern QString strFontSize;                 // in pixels
    /*  The smaller font the Folders and Filters trees share. As a stylesheet rule for
        SELECTOR, appended to G::css, so the two panels cannot drift apart. */
    int panelFontSize();
    QString panelFontCss(const QString &selector);
    extern qreal dpi;                           // current screen dots per inch
    extern qreal ptToPx;
    extern int textShade;
    extern int backgroundShade;
    extern QString css;
    // Semantic state stylesheets (not theme-bound). Set via setStyleSheet to
    // signal widget state; for size-sensitive widgets use setFont() so size
    // persists when the stylesheet is replaced.
    extern QString cssError;        // red foreground - error / running / out-of-range
    extern QString cssWarning;      // yellow foreground - warning
    extern QString cssOk;           // green foreground - idle / success
    extern QString cssInactive;     // gray foreground - inactive

    // extern bool isModifyingDatamodel;
    extern bool isFirstImageNewInstance;
    extern bool ignoreScrollSignal;
    extern bool resizingIcons;
    extern bool isSlideShow;
    extern bool isRunningColorAnalysis;
    extern bool isRunningStackOperation;
    extern bool isProcessingExportedImages;
    extern bool isEmbellish;
    extern bool modifySourceFiles;
    extern bool backupBeforeModifying;
    extern bool autoAddMissingThumbnails;
    extern bool renderVideoThumb;
    extern bool combineRawJpg;
    extern bool useRaw;         // decode raw sensor data (true) vs embedded preview/jpg (false)
    extern bool isFilter;

    // focus stack
    extern QStringList fsFusedPaths;

    // training
    extern bool isTraining;

    extern bool isRunningBackgroundIngest;
    extern int ingestCount;
    extern QDate ingestLastSeqDate;

    // copying files
    extern bool isCopyingFiles;
    extern bool stopCopyingFiles;

    extern bool isThreadTrackingOn;
    extern bool showAllTableColumns;

    extern int scrollBarThickness;
    extern int propertyWidgetMarginLeft;
    extern int propertyWidgetMarginRight;
    extern int decorationTitleGap;
    extern int headerBtnGap;            // Develop headers: gap between [eye] and [:]
    extern int headerBtnRightInset;     // ditto: inset from the panel's right edge
    extern int subHeaderIndent;         // ditto: sub-header offset under the Edits header
    extern int headerLeftInset;         // ditto: panel edge -> header collapse arrow
    extern int panelBorderHeight;       // Develop panel bottom separator rule height
    extern int headerCaptionTrim;       // ditto: bottom trim the header caption centres on
    /* Preferences > User Interface > Controls > Above/Below sliders: every property-tree
       slider puts Name and Value on one line with the slider full width BELOW them,
       instead of Name ---o--- Value on a single line. sliderBandHeight is the slider's
       band under the Name/Value line in that layout. */
    extern bool sliderAboveBelow;
    extern int sliderBandHeight;

    /* PROPERTY ROW HEIGHT: the height PropertyDelegate::sizeHint gives every row in a
       property tree (1.7 * the text height). Widget-built header bands in the Develop
       dock (RawPanel's "Raw", MaskPanel's "Mask", SubmaskList's "Submasks") fix their
       band to it so they are the same height as the tree's own section headers (Basic,
       Color, Effects ...) sitting right below them. */
    inline int propertyRowHeight() {
        return static_cast<int>(strFontSize.toInt() * 1.7 * ptToPx);
    }

    /* Above/below slider rows (G::sliderAboveBelow): extra space above the Name / Value
       line, 50% of the font size, so stacked rows do not crowd the row above. */
    inline int sliderTopGap() {
        return static_cast<int>(strFontSize.toInt() * 0.5 * ptToPx);
    }

    /* Stylesheet for a label that needs an EXPLICIT color (panel captions, scope names,
       hints ...). Use this instead of a bare "color: x" string: a per-widget stylesheet
       OVERRIDES the app stylesheet, including its "QLabel:disabled" rule, so a hand-
       rolled "color: x" leaves the text at full strength when its panel is greyed -- the
       "disabled panel with live-looking captions". This emits both states, so every
       explicitly colored label greys with its panel (Develop greys wholesale on a video
       selection; see MW::setDevelopPanelEnabled).
       ptSize 0 leaves the font size to the widget. The background is transparent so the
       label sits on whatever its panel paints (gradient band, selection fill, rail). */
    inline QString labelCss(const QColor &color, int ptSize = 0) {
        QString css = "QLabel { color: " + color.name() + "; background: transparent;";
        if (ptSize > 0) css += " font-size: " + QString::number(ptSize) + "pt;";
        css += " } QLabel:disabled { color: " + disabledColor.name() + "; }";
        return css;
    }

    /* Develop panel surfaces and separators. Values and their rationale live in
       WidgetCSS::styleGlobals (Main/widgetcss.cpp). */
    extern QColor panelContentBg;       // subpanel content surface
    extern QColor groupSeparatorColor;  // rule between control groups inside a panel
    extern int groupSeparatorWidth;     // ditto: line thickness (px)
    extern int groupSeparatorHeight;    // ditto: vertical space the separator occupies
    extern int groupSeparatorInset;     // ditto: horizontal inset from each panel edge
    extern QColor panelSeparatorColor;  // rule along each panel's bottom edge
    extern QColor headerGradientTop;    // section header band gradient, top
    extern QColor headerGradientBottom; // ditto, bottom

    /* A color blended halfway into the panel background: he DISABLED form of anything
       that carries meaning through color rather than text (a selection band, a hue
       chip, the scope rail). Still identifiable, visibly dead. Text does not use this --
       it has disabledColor. */
    inline QColor dimmed(const QColor &c) {
        return QColor((c.red()   + backgroundShade) / 2,
                      (c.green() + backgroundShade) / 2,
                      (c.blue()  + backgroundShade) / 2);
    }

    /* Panel captions that ACCENT their shortcut letter ("Crop", "Spot") do it with inline
       HTML, and an inline color is not a stylesheet: ":disabled" cannot reach it, so the
       letter stays bright on a greyed panel while the rest of the caption dims. The pair
       below fixes that. setAccentCaption remembers the two halves on the label, and
       restyleAccentLabels re-renders every such label in a panel for its CURRENT enabled
       state -- call it from the panel's changeEvent on QEvent::EnabledChange. */
    inline QString accentHtml(const QString &letter, const QString &rest,
                              const QColor &accent) {
        return "<span style=\"color:" + accent.name() + "; font-weight:bold;\">" +
               letter.toHtmlEscaped() + "</span>" + rest.toHtmlEscaped();
    }
    inline void setAccentCaption(QLabel *label, const QString &letter, const QString &rest,
                                 const QColor &accent) {
        if (!label) return;
        label->setProperty("accentLetter", letter);
        label->setProperty("accentRest", rest);
        label->setProperty("accentColor", accent);
        label->setText(accentHtml(letter, rest,
                                  label->isEnabled() ? accent : disabledColor));
    }
    inline void restyleAccentLabels(QWidget *panel) {
        if (!panel) return;
        const QList<QLabel *> labels = panel->findChildren<QLabel *>();
        for (QLabel *l : labels) {
            const QVariant letter = l->property("accentLetter");
            if (!letter.isValid()) continue;
            const QColor accent = l->property("accentColor").value<QColor>();
            l->setText(accentHtml(letter.toString(), l->property("accentRest").toString(),
                                  l->isEnabled() ? accent : disabledColor));
        }
    }

    extern QModelIndexList copyCutIdxList;  // req'd?
    extern QStringList copyCutFileList;     // req'd?

    extern QString tiffData;

    extern QElapsedTimer t;
    extern QElapsedTimer t1;
    extern bool isTimer;
    extern bool isTest;
    extern bool isStressTest;
    /*  Launched by one of the automated harnesses (--selftest, --metatest, --soaktest,
        --devtest), which drive a specific folder and assert on what loads.  Startup
        behaviour that would take the app somewhere else has to stand aside. */
    extern bool isAutomatedRun;

    // Signal relay class for global communication
    class SignalRelay : public QObject {
        Q_OBJECT
    public:
        explicit SignalRelay(QObject *parent = nullptr) : QObject(parent) {}

    signals:
        void updateStatus(bool keepBase, QString s, QString source);
        void showPopUp(QString msg, int duration, bool isAutosize,
                       float opacity, Qt::Alignment alignment);
    };

    extern SignalRelay *relay;

    void setDM(QObject *dm);

    extern Logger logger;
    extern void track(QString functionName = "", QString comment = "", bool hideTime = false);
    extern void log(QString functionName = "",
                    QString comment = "",
                    bool zeroElapsedTime = false);
    extern IssueLog *issueLog;
    extern void newIssueLog();
    /* Stop + destroy the issue log, nulling G::issueLog under issueListMutex first
       so late queued calls into G::issue() cannot touch a freed IssueLog. */
    extern void deleteIssueLog();
    extern QMutex issueListMutex;

    // Severity threshold — issues at or below this level are dropped before
    // any allocation. Defaults to Info: Debug + Comment are filtered.
    // Bumped temporarily via G::isVerboseIssues for diagnostic sessions.
    extern int issueThreshold;
    extern bool isVerboseIssues;

    // Cap on G::issueList growth (ring buffer). The full record still goes
    // to IssueLog::log() on disk; issueList is the in-memory tail.
    extern int issueListMaxSize;

    extern void issue(QString type, QString msg = "", QString src = "",
                      int sfRow = -1, QString fPath = "");

    // Coalesce duplicate issues per (src, type, msg) — caller passes a
    // hint, the function counts repeats and logs only first + summary.
    extern void issueDedup(QString type, QString msg, QString src,
                           int sfRow = -1, QString fPath = "");
    extern QStringList issueDedupReport();
    extern void issueDedupReset();
    extern void issueBeginSession(const QString &info = QString());

    /*  SUSPEND THE macOS ACCESSIBILITY BRIDGE FOR THE LENGTH OF A BULK MODEL CHANGE.

        Every structural or data notification a view receives makes it tell Cocoa
        accessibility, which rebuilds its element array for EVERY row in the model -- the
        path a sample caught during the 42-second Catalog freeze (see WINNOW_NO_A11Y in
        main.cpp). One filter change at 43,000 rows emits 348 row-insertion blocks and
        then, because QAbstractItemView defers its layout, pays the rest of the rebuilds
        on the next turn of the event loop. Measured at 4.2 s of an 8.7 s filter change.

        THE WHOLE OPERATION, INCLUDING ITS DEFERRED WORK, must be inside the guard:
        bracketing only the invalidate recovered 0.8 s of that 4.2 s and left the rest to
        land in the nested event loop that follows it.

        SUSPENDING IS NOT DISABLING. The bridge is restored to exactly what it was found
        as -- including left OFF for a session run with WINNOW_NO_A11Y=1, or one where the
        platform never turned it on -- and VoiceOver reads the finished model normally.
        What it loses is per-block notification of a change it would have had to re-read
        wholesale in any case. RAII so that an early return cannot leave it off. */
    class A11ySuspend
    {
    public:
        A11ySuspend() : wasActive(QAccessible::isActive())
            { if (wasActive) QAccessible::setActive(false); }
        ~A11ySuspend() { if (wasActive) QAccessible::setActive(true); }
        A11ySuspend(const A11ySuspend &) = delete;
        A11ySuspend &operator=(const A11ySuspend &) = delete;
        bool suspended() const { return wasActive; }
    private:
        const bool wasActive;
    };

    /*  SUPPRESS THE SCROLL HANDLERS FOR THE LENGTH OF A SCROLL WE CAUSED OURSELVES.

        ignoreScrollSignal exists so that a scrollTo made to SYNC one view with another
        does not come back through thumbHasScrolled/gridHasScrolled/tableHasScrolled and
        start the sync over. It was set by hand at six sites and cleared at the tail of
        the three handlers -- so the clearing belonged to a different function from the
        setting, and any path that set it without producing a scroll signal left it ON.

        That is the ordinary case, not a corner: MW::fileSelectionChange calls
        scrollToCurrent on all three views in turn, and in Loupe the last two are hidden,
        so the flag was routinely left latched TRUE and swallowed the user's NEXT genuine
        scroll (that handler cleared the flag and did nothing else).

        RAII restores what it found rather than forcing false, so nesting -- a handler's
        own sync scrolls inside an outer guard -- keeps working. */
    class ScrollSignalGuard
    {
    public:
        ScrollSignalGuard() : prev(ignoreScrollSignal) { ignoreScrollSignal = true; }
        ~ScrollSignalGuard() { ignoreScrollSignal = prev; }
        ScrollSignalGuard(const ScrollSignalGuard &) = delete;
        ScrollSignalGuard &operator=(const ScrollSignalGuard &) = delete;
    private:
        const bool prev;
    };

    extern void wait(int ms);
    extern QString s(QVariant x);
    extern QString sj(QString s, int x);
    extern bool instanceClash(int instance, QString src);

    extern bool isGuiThread();

    extern int popUpProgressCount;
    extern int popUpLoadFolderStep;
    extern Popup *popup;
    extern void newPopUp(QWidget *widget, QWidget *centralWidget);

    /* Problems found while READING SETTINGS AT STARTUP -- e.g. a saved value that no
       longer names anything this build understands. MW::loadSettings runs long before
       G::newPopUp creates the popup, so these cannot be shown when they are detected:
       append the message here and MW::whenActivated shows them once the window is up.
       See notes/Documentation.txt "Corrupted or changed develop settings". */
    extern QStringList startupWarnings;
}
#endif // GLOBAL_H

