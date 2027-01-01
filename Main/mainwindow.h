#ifndef MAINWINDOW_H
#define MAINWINDOW_H

#include "Develop/rawrender.h"
#include <QtWidgets>
#include <QtConcurrent>
#include <QJsonObject>
#include <memory>
#include <atomic>
#include <QJsonArray>
#include <QJsonDocument>
// #include <QThread>
//#include <QDesktopWidget>         // qt6.2
#include "sstream"
#include "stresstest.h"
#include <iostream>
#include <iomanip>
#include <algorithm>

#if defined(Q_OS_MAC)
#include <ApplicationServices/ApplicationServices.h>
#include <CoreServices/CoreServices.h>
#include "CoreGraphics/CoreGraphics.h"
//#include "AppKit/NSSharingService.h"
#endif

#include "Main/widgetcss.h"
#include "Main/winnow_version.h"   // generated from CMake project(VERSION ...) into build/<preset>/Main

#include "appdlg.h"
#include "addthumbnailsdlg.h"
#include "Datamodel/datamodel.h"
#include "Datamodel/selection.h"
#include "Datamodel/filters.h"
#include "Datamodel/buildfilters.h"
#include "File/bookmarks.h"
#include "File/fstree.h"
#include "PropertyEditor/propertyeditor.h"
#include "PropertyEditor/preferences.h"
#include "Views/compareImages.h"
#include "Views/iconview.h"
#include "Views/tableview.h"
#include "Views/imageview.h"
#include "Views/videoview.h"
#include "Views/Map/mapview.h"
#include "Views/infoview.h"
#include "Views/catalogview.h"
#include "Views/filterpanel.h"
#include "Views/keywordtree.h"
#include "Views/keywordtags.h"
#include "Datamodel/keywordvocab.h"
#include "Views/libtree.h"
#include "Views/collectiontree.h"
#include "Utilities/queryexpr.h"
#include "Views/loadcurtain.h"
#include "Main/catalogscanner.h"
#include "Main/keywordauditjob.h"
#include "Dialogs/keywordauditdlg.h"
class KeywordSuggester;
class VolumeMonitor;
class DecodeCompare;          // Raw panel Assess (Develop/decodecompare.h)
struct InferenceNotice;       // Utilities/inference/inferencebackend.h
class RawPanel;
#include "Cache/cachedb.h"
#include "Dialogs/catalogrootsdlg.h"
#include "Views/infostring.h"
#include "Metadata/metadata.h"
#include "Main/dockwidget.h"
#include "Main/showhidebar.h"

class QToolBar;
class ScreenSampler;
class ColorSamples;
class SampleDetails;
class TitleBarStrip;
#include "Embellish/Properties/embelproperties.h"
#include "Develop/Properties/developproperties.h"
#include "Undo/undocommands.h"
#include "Develop/workingimage.h"
#include "Develop/softproof.h"               // MW::developProof
#include "Develop/developstackcache.h"   // MW::developStackCache (interactive proxy)
#include "Develop/Scopes/scopesview.h"
#include "Develop/Transform/transformpanel.h"
#include "Develop/Replace/replacepanel.h"
#include "Develop/fillspot.h"           // FillSpotGeom::Kind (the Replace menu tools)
#include "Develop/History/historyview.h"
#include "Develop/Presets/presetsview.h"
#include "Develop/History/historypanel.h"
#include "Develop/Properties/scopeheader.h"
#include "Develop/Properties/rawpanel.h"          // lab UI raw-decode strip
#include "Develop/Properties/maskpanel.h"         // lab UI mask-editing strip
#include "Develop/Layers/layerpanel.h"            // the same for a pixel layer
#include "Develop/Layers/layernotice.h"           // a line about a baked layer
#include "Develop/Layers/pixellayer.h"
#include "Embellish/embelexport.h"
#include "Embellish/embelcompose.h"
#include "Embellish/embel.h"
#include "Export/imageexporter.h"
#include "ImageMerge/hdrmergejob.h"
#include "ImageMerge/panomergejob.h"
#include "Export/exportpresets.h"

#include "Cache/cachedata.h"
#include "Cache/metaread.h"
#include "Cache/scrollverify.h"
#include "Cache/imagecache.h"
#include "Cache/framedecoder.h"

#ifdef Q_OS_WIN
#endif

#include "File/ingest.h"
#include "ingestdlg.h"
#include "exportdlg.h"
#include "aboutdlg.h"
#include "findduplicatesdlg.h"
//#include "selectionorpicksdlg.h"
#include "Image/thumb.h"
#include "preferencesdlg.h"
#include "updateAppDlg.h"
#include "workspacedlg.h"
#include "zoomdlg.h"
#include "loadusbdlg.h"
#include "erasememcardimagesdlg.h"
#include "Utilities/utilities.h"
#include "Utilities/ingestprobe.h"
#include "Utilities/renamefile.h"
#include "Utilities/usbutil.h"
#include "Utilities/inputdlg.h"
#include "Utilities/htmlwindow.h"
#include "Utilities/reportdialog.h"
#include "progress.h"

#include "Utilities/coloranalysis.h"
#include "Utilities/dirwatcher.h"
#include "Image/stack.h"        // used by meanStack
// #include "ImageStack/stackcontroller.h"

// #include "FocusStack/fsrunner.h"    // temp class
#include "FocusStack/fs.h"

#include <QSoundEffect>

#include "Utilities/performance.h"
#include "ui_shortcutsform.h"
#include "ui_welcome.h"
#include "ui_message.h"
#include "ui_test12.h"

#include "Metadata/ExifTool.h"

#include "Utilities/focuspointtrainer.h"
// #include "Utilities/focuspredictor.h"

//#include "Image/tiffhandler.h";
//#include "Lib/zlib/zlib.h"

// #include "Log/log.h"

#ifdef Q_OS_WIN
#include "Utilities/win.h"
#include "Main/winnativeeventfilter.h"
#endif

#ifdef Q_OS_MAC
//#include "Utilities/mac.h"
#endif

struct KeywordTidyAction;
struct KeywordMove;

class PlaceList;
class PlaceDlg;
class UndoManager;
class ThumbSizeControl;
struct VersionSnapshot;
struct TrashedImage;
struct KeywordRewrite;
struct ModelMaskCache;         // model mask sessions (mainwindow.cpp)
class QNetworkAccessManager;
namespace LensDb { struct Shot; }
namespace SkyPaint { struct Session; }   // Develop/skypaint.h
namespace LightVariants { struct Variant; }   // Develop/lightvariants.h
namespace Segmenter { class Job; struct Segmentation; }
struct EdgeMatteRequest;                // Refine Edge; defined in mainwindow.cpp
class QNetworkReply;

class MW : public QMainWindow
{
    Q_OBJECT

    friend class Preferences;       // mw;
    friend class PropertyEditor;    // mw;
    friend class IconView;          // mw2
    friend class EmbelProperties;   // mw3
    friend class DevelopProperties;
    friend class InfoString;        // mw4
    friend class TableView;         // mw5

public:
    MW(const QString args, QWidget *parent = nullptr);

    // Headless self-test used by the smoke test layer (tests/). Opens folderPath,
    // lets it load for settleMs, then exits the app 0 if images loaded, else 2.
    void runSelfTest(const QString &folderPath, int settleMs);
    /* WINNOW_SELFTEST_MUTATION=1: insert/replace/delete/refresh on the loaded copy of the
       fixture folder, checking the model after each (Main/selftestmutation.cpp). */
    void selfTestModelMutation(const QString &folder);
    /* WINNOW_SELFTEST_PARK=1: Library -> Folders -> Library must restore the parked
       model, not reload it (Main/selftestpark.cpp, ctest park_restore). */
    void selfTestParkLibrary(const QString &folder);
    bool selfTestCatalogueFolder(const QString &folder);   // Main/selftestpark.cpp
    /* WINNOW_SELFTEST_SNAPSHOT=1: the Library restored from its snapshot file, with an
       index change made after it was written (Main/selftestpark.cpp, ctest
       library_snapshot). */
    void selfTestLibrarySnapshot(const QString &folder);
    /* WINNOW_SELFTEST_ROTATE=1: rotating in the Library leaves the catalog current, so
       ScrollVerify finds nothing stale (Main/selftestpark.cpp, ctest rotate_stamp). */
    void selfTestRotateStamp(const QString &folder);

    // End-to-end metadata read used by the metadata test layer (tests/). Reads
    // filePath through the full Metadata pipeline and exits 0 if make/model and
    // dimensions parsed (and match WINNOW_METATEST_MAKE/MODEL if set), else 2.
    /* Headless DEVELOP stress driver for ThreadSanitizer: simulates a brush drag on a
       multi-submask scope while switching images, toggling the veil and re-selecting the
       folder, so the worker-thread proxy render collides with the GUI thread's use of the
       same caches. See tests/tsan/run_tsan_develop.sh. */
    void runDevelopStressTest(const QString &folderPath, int durationMs);
    void runMetaTest(const QString &filePath);

    // Headless soak used by the soak test layer (tests/soak). Bounces between
    // folders (reloading each and ping-ponging through its images) for
    // durationMs, seeded for reproducibility, then drives an orderly teardown so
    // AddressSanitizer/LeakSanitizer can report at exit. Probes footprint each
    // bounce. Run under mac-asan (leaks) or mac-tsan (races).
    void runSoakTest(const QStringList &folders, int durationMs,
                     int msPerImage, uint seed);

    /*
    alpha, beta, gamma, delta, epsilon, zeta, eta, theta, iota, kappa, lambda, mu, nu,
    xi, omicron, pi, rho, sigma, tau, upsilon, phi, chi, psi, and omega.
    */
    QString versionNumber = WINNOW_VERSION ;   // single-sourced from CMakeLists project(VERSION ...)
    QString compileDate = "Compiled: " + QDateTime::currentDateTime().toString("yyyy-MM-dd hh:mm:ss ");
    QString version = "Version: " + versionNumber;
    QString winnowWithVersion = "Winnow " + versionNumber;
    QString website = "Website: "
//            "<a href=\"http://165.227.46.158/winnow/winnow.html\">"
            "<a href=\"winnow.ca\">"
            "<span style=\" text-decoration: underline; color:#e5e5e5;\">"
            "Winnow main page</span></a>.  "
            "Includes links to download and video tutorials.</p></body></html>";

    bool isShiftOnOpen;               // used when opening if shift key pressed
    QString args;                     // opening args

    /* Version tag for saveState()/restoreState(). BUMP whenever the set of docks changes,
       and add the new dock to the table in MW::placeDocksAddedSince. The version is what
       tells a restore which docks did not exist when the state was saved: those docks are
       missing from it, and left to Qt they are dumped loose into whatever area they happen
       to be in (which is how developDock once ended up as orphaned, flickering empty tab
       bars). MW::restoreWindowState restores the state at its own version and then places
       the newer docks, so a dock addition MIGRATES the user's layout rather than discarding
       it. v1: added developDock. v2: added historyDock. v3: added presetsDock.
       v4: added catalogDock. v5: added keywordsDock.
       v6: presetsDock retired -- the History panel hosts the History and Presets
       sections. Nothing is ADDED at v6, so placeDocksAddedSince has no row for it; the
       bump is what stops a v5 restore hunting for a "PresetsDock" that no longer
       exists.
       v7: the three show/hide bars. They are TOOLBARS, not docks (see leftBarDock), so
       they add no rows to placeDocksAddedSince -- and would not want any in any case,
       since MW::placeShowHideBars() re-asserts their positions after EVERY layout path,
       restored or not, because they are not user-movable and so there is never a user
       choice to preserve. The bump is still needed: saveState covers toolbars as well as
       docks, so a v6 blob has no record of them and Qt hides anything it cannot find.
       v8: moduleDock (top area) and the fourth, top, show/hide bar. placeDocksAddedSince
       only restores the Module dock's visibility (no tab group); MW::placeShowHideBars
       pins its position, since it is not movable and where it lives is never a user
       choice to migrate.
       v9: collectionsDock, tabbed with the Bookmarks panel (favDock).
       v10: queriesDock, tabbed with collectionsDock.
       v11: placesDock (the Map module's saved areas), tabbed with queriesDock. */
    static constexpr int winnowStateVersion = 11;

    // debugging flags
    bool ignoreSelectionChange = false;
    bool isStartupArgs = false;
    bool hideEmbellish = false;

    QTextStream rpt;

    // QSettings
    QSettings *settings;
    QString iniPath;
    QMap<QString, QAction *> actionKeys;
    /* Develop mode local shortcuts: key + modifiers (developKeyId, a
       QKeyCombination::toCombined) -> the action to run instead of whatever the global
       shortcut table binds that key to. See loadDevelopShortcuts. */
    QHash<int, QAction *> developShortcuts;

    QMap<QString, QString> pathTemplates;
    QMap<QString, QString> filenameTemplates;

    QStringList *subfolders;
    QStringList *recentFolders;
    QStringList *ingestHistoryFolders;
    QStringList ingestDescriptionCompleter;

    G::App externalApp;                  // external application name / executable path
    QList<G::App> externalApps;          // list of external apps
    QVector<QString> xAppShortcut = {"1", "2", "3", "4", "5", "6", "7", "8", "9", "0"};

    /* One window side's show/hide bar state in a form that can be saved: whether the
       bar holds that side collapsed, plus what is needed to put it back as it was --
       the side's extent and the panels that were the front tab of their groups. A side
       restored already collapsed has nothing on screen to measure those from, so they
       travel with the flag. Saved for the session (MW::writeSettings) and in every
       workspace. See MW::areaCollapseState / MW::applyAreaCollapse. */
    struct AreaCollapse {
        bool collapsed = false;
        int extent = 0;             // width (left/right) or height (top/bottom)
        QStringList front;          // objectNames of the docks that were the front tab
    };
    static constexpr int kCollapsibleAreas = 4;     // left, right, bottom, top

    struct WorkspaceData {
        QString name;           // used for menu
        // State
        QByteArray geometry;
        QByteArray state;
        /* Which dock set the state above was saved with (MW::winnowStateVersion). The
           blob itself is written unversioned so an older workspace still restores; this
           says which docks did not exist when it was saved, so MW::placeDocksAddedSince
           can put the newer ones where they belong instead of leaving them stranded. */
        int stateVersion = 0;
        int screenNumber;
        QScreen *screen;
        QRect geometryRect;
        bool isFullScreen;
        bool isMaximised;
        /* Does this workspace own the window position/size (and maximised/fullscreen)?
           When false only the dock layout and the view settings are restored and the
           window is left exactly where the user put it.  A workspace saved before this
           flag existed reads as true, ie the original behaviour.  The Workspace menu
           appends " *" to the name of a workspace with it on. */
        bool isGeometryIncluded = true;
        /* A CUSTOM workspace's workflow (a Workflow), which it enters when invoked; -1
           for a workflow layout, which belongs to its slot instead.  Serialised as a
           key ("workflow"), see MW::workflowKeyFor. */
        int workflow = -1;
        // Visibility
        bool isWindowTitleBarVisible;
        bool isMenuBarVisible;
        bool isStatusBarVisible;
        bool isFolderDockVisible;
        bool isFavDockVisible;
        bool isFilterDockVisible;
        bool isCatalogDockVisible;
        bool isKeywordsDockVisible;
        bool isCollectionsDockVisible = false;  // absent from older workspaces: hidden
        bool isQueriesDockVisible = false;      // likewise
        bool isPlacesDockVisible = false;       // likewise
        bool isModuleDockVisible = true;    // absent from older workspaces: shown
        bool isMetadataDockVisible;
        bool isEmbelDockVisible;
        bool isDevelopDockVisible;
        bool isHistoryDockVisible;
        bool isPresetsDockVisible;
        bool isThumbDockVisible;
        bool isImageDockVisible;
        /* Which sides the show/hide bars hold collapsed, indexed as MW::collapsibleAreas.
           Absent from older workspaces: every side expanded, as they always applied. */
        AreaCollapse areaCollapse[kCollapsibleAreas];
        // View
        bool isLoupeDisplay;
        bool isGridDisplay;
        bool isTableDisplay;
        bool isCompareDisplay;
        // Thumbview
        int thumbSpacing;
        int thumbPadding;
        int thumbWidth;
        int thumbHeight;
        int labelFontSize;
        bool showThumbLabels;
        // GridView
        int thumbSpacingGrid;
        int thumbPaddingGrid;
        int thumbWidthGrid;
        int thumbHeightGrid;
        int labelFontSizeGrid;
        bool showThumbLabelsGrid;
        QString labelChoice;
        /* RUNTIME ONLY, never serialised: set on the copy MW::invokeWorkflowLayout
           applies.  A workflow layout does not own the grid thumbnail size (see
           MW::invokeWorkspace), and the flag travels with ws so re-applying the current
           layout (leaving full screen, Reset Layout) skips it too. */
        bool isWorkflowLayout = false;
        // ImageView
        bool isImageInfoVisible;
        bool isEmbelDisplay;
        // Processes
        int sortColumn;
        bool isReverseSort;
    };
    WorkspaceData ws;   // hold values for workspace n, current workspace
    WorkspaceData *w;
    QList<WorkspaceData> *workspaces;

    /*  WORKFLOW WORKSPACES

        A layout per workflow, invoked by the workflow's key or its button in the
        Module dock: E / G / T / C (Browse), D (Develop) and K (Keywords).  Embellish, Slide Show and Map have switcher
        buttons but no key yet.  The Slide Show button applies its layout AND starts the
        show, and stopping the show goes back to the workflow it came from; S starts and
        stops the show in whatever layout is up.  Map also owns a central page, the map
        (MW::showMapPage).

        THE UI MODEL.  Three settings, each changed only by its own controls: the SOURCE
        (Library | Folders, the left end of the Module dock), the WORKFLOW (the Module
        dock's centred modes and the workflow keys) and the VIEW (Loupe, Grid, Table,
        Compare).  The view keys always mean Browse -- see MW::requestView.

        BROWSE HAS TWO LAYOUTS, one per source: Library and Folders.  Every other
        workflow has one.  So the workspaces are indexed by LAYOUT, not by Workflow:
        layouts 0 .. WfCount-1 are the workflows' own (WfSource's being the Folders
        layout) and WsLibrary is Browse's Library layout.  MW::workflowLayout picks
        Browse's by G::scope.

        Each layout slot resolves as USER LAYOUT ?? WINNOW DEFAULT ?? BUILT-IN.  The
        Winnow default ships in the resource ":/Workspaces/defaults.json"
        (MW::loadWorkflowDefaults); the user layout is saved by Window > Workspace >
        Modify Default with Current Layout in the QSettings group
        "WorkflowWorkspaces/<key>".  A CUSTOM workspace (Ctrl+0..9) belongs to a
        workflow and stands in for its layout (activeCustomWs).  See
        MW::invokeWorkflowLayout.

        To add a workflow: append to the enum before WfCount, add a row to
        MW::workflowKeys / MW::workflowNames, and capture a default layout. */
    enum Workflow {WfSource, WfDevelop, WfKeywords, WfEmbellish, WfSlideShow, WfMap,
                   WfCount};
    /*  The layouts: one per Workflow (WfSource's is Browse's Folders layout), then
        Browse's Library layout. */
    enum WorkflowLayout {WsLibrary = WfCount, WsCount};
    /*  The layout workflow `wf` uses now: its own, except Browse, whose layout follows
        the source. */
    int workflowLayout(int wf) const;
    /*  The default workspaces -- Browse Library, Browse Folders, Develop, Keywords,
        Embellish, Map, Slide Show -- in the order the Workspace submenus and the
        diagnostics list them. */
    static const QList<int> &workflowLayoutOrder();
    /* Stable keys for JSON and QSettings (never translated) and the menu names
       (translated).  Both are indexed by WorkflowLayout.  The keys are not renamed
       lightly -- an existing profile and every committed defaults.json are keyed on
       them; a rename carries a migration (see MW::migrateWorkflowKey). */
    static const QStringList &workflowKeys();
    static QStringList workflowNames();
    /*  One per WorkflowLayout.  The slot has a user layout when user.state is not
        empty (hasUserLayout). */
    struct LayoutSlot {
        WorkspaceData shipped;      // the Winnow default, from defaults.json
        bool hasShipped = false;
        WorkspaceData user;         // the user's saved layout
    };
    QVector<LayoutSlot> layoutSlots;
    /*  The custom workspace (index into workspaces) whose layout stands in for its
        workflow's, or -1.  Cleared when another workflow is entered. */
    int activeCustomWs = -1;
    /*  The workflow showing its Winnow default by choice (the Module dock context menu)
        although it has a user layout, or -1.  Kept and cleared like activeCustomWs. */
    int winnowDefaultWf = -1;
    /*  Set around the calls that keep the custom workspace (invoking it, Reset Layout,
        returning from a slide show).  Any other workflow switch, its own button or key
        included, goes back to the workflow's layout. */
    bool keepCustomWs = false;
    /*  Set while MW::invokeWorkspace runs.  The layout's own central view comes up
        through loupeDisplay / gridDisplay ..., which must not treat it as a request to
        leave the Map module. */
    bool isApplyingWorkspace = false;
    /*  The Browse layout last applied (WfSource or WsLibrary), so a source change
        inside Browse knows whether the layout has to follow it. */
    int browseLayoutApplied = WfSource;
    /*  WORKSPACE HISTORY: each workspace entered -- a workflow with the layout it
        resolved to (its own, its Winnow default, or a custom workspace) -- oldest first,
        with workspaceHistoryPos the one showing.  Recorded by the one resolver,
        MW::invokeWorkflowLayout, so every route in (Module dock, keys, menus, Ctrl+0..9)
        lands here.  Previous / Next (Window > Workspace, Opt/Alt+W, Shift+Opt/Alt+W,
        the status bar arrows) re-enter an entry through MW::enterWorkflowLayout.  A new
        entry after a step back drops the entries ahead of it, as a browser does.  Slide
        Show is not recorded (entering it starts a show).  Session only. */
    /*  A window placement: Window > Restore Previous Size and Position
        (MW::noteWindowPlacement) and the workspace history.  Read and applied by
        MW::CurrentWindowPlacement / MW::ApplyWindowPlacement. */
    struct WindowPlacement {
        QRect geometry;             // unused when maximised
        bool isMaximised = false;
        int screenNumber = -1;      // -1 = nothing recorded
        bool isValid() const { return screenNumber >= 0; }
        bool sameAs(const WindowPlacement &o) const {
            if (isMaximised || o.isMaximised)
                return isMaximised == o.isMaximised && screenNumber == o.screenNumber;
            return geometry == o.geometry;
        }
    };
    /*  EACH ENTRY ALSO KEEPS THE WINDOW'S PLACEMENT (position and size, or maximised on
        screen N), written when the entry is LEFT -- a new workspace entered, or a
        Previous / Next step -- and put back after a step re-enters it.  Not written in
        full screen, and not applied in full screen. */
    struct WorkspaceHistoryEntry {
        int workflow = -1;
        int customWs = -1;              // index into workspaces, or -1
        bool isWinnowDefault = false;   // chosen from the Module dock context menu
        WindowPlacement placement;      // where the window was when the entry was left
        bool sameWorkspace(const WorkspaceHistoryEntry &o) const {
            return workflow == o.workflow && customWs == o.customWs
                   && isWinnowDefault == o.isWinnowDefault;
        }
    };
    QList<WorkspaceHistoryEntry> workspaceHistory;
    int workspaceHistoryPos = -1;
    bool workspaceHistoryStepping = false;  // a Previous/Next is entering: do not record
    static constexpr int kWorkspaceHistoryMax = 50;
    void RecordWorkspaceHistory(const WorkspaceHistoryEntry &e,
                                const WindowPlacement &leftAt);
    WindowPlacement CurrentWindowPlacement() const;     // invalid in full screen
    void ApplyWindowPlacement(const WindowPlacement &p);
    void StepWorkspaceHistory(int delta);
    void SyncWorkspaceHistory();
    void DropCustomWorkspaceFromHistory(int n);
    QString WorkspaceHistoryName(const WorkspaceHistoryEntry &e) const;
    /*  The left/right arrow drawn for the Filters panel nav rows, and the status bar's
        workspace history arrows. */
    static QIcon NavArrowIcon(bool forward, int size);
    /*  The workflow the session is in.  Persisted ("currentWorkflow") because the
        layout a session is LEFT in is not always a layout the next session can start
        in -- see MW::showEvent. */
    int currentWorkflow = WfSource;
    /*  The central views, in the order of the View menu.  browseView is the one Browse
        was last shown in, which is where the switcher's Browse button goes back to. */
    enum CentralView {CvLoupe, CvGrid, CvTable, CvCompare};
    int browseView = CvGrid;

    // recoverGeometry info
    struct RecoverGeometry {
        QRect frameGeometry;
        QRect normalGeometry;
        qint32 screenNumber;
        quint8 maximized;
        quint8 fullScreen;
    } recover;

    // full screen behavior
    struct FullScreenDocks {
        bool isFolders = false;
        bool isFavs = false;
        bool isFilters = false;
        bool isCatalog = false;
        bool isKeywords = false;
        bool isCollections = false;
        bool isQueries = false;
        bool isPlaces = false;
        bool isModule = false;
        bool isMetadata = false;
        bool isDevelop = false;
        bool isHistory = false;
        bool isEmbellish = false;
        bool isThumbs = true;
        bool isStatusBar = true;
    } fullScreenDocks;

    bool wasFullSpaceOnDiffScreen = false;

    // persistant data

    /*
    Some persistent values are required for class creation and for actions
    that are mutually dependent - so which one do we do first?  Save the
    values in struct mwd and use later.
     */
    WorkspaceData mwd;  // hold the persistent start values from QSettings


    // general
    int lastPrefPage;
    // bool mouseClickScroll;       // positionAtCenter scrolling when mouse click?
    // int displayHorizontalPixels; // move to global
    // int displayVerticalPixels;   // move to global
    bool checkIfUpdate = true;          // automatic check for a newer Winnow at startup
    /*  "Reopen as it was left". Winnow ALWAYS starts in the source that was active at
        the last close (lastScopeWasLibrary): the Library loads the Library, Folders
        comes up waiting for a folder. With this on, what was loaded comes back too --
        the Library's filters (saveLibraryState / queueLibraryStateRestore), or the
        folders that were selected and their filters (saveFoldersState /
        restoreFoldersState). The sort always comes back, preference or not: see
        applySortAfterLoad. Settings key still
        "restoreLibraryState". */
    bool restoreLibraryState = false;
    /*  Was the Library (Catalog scope) the active source when Winnow last closed?
        Captured in closeEvent before any teardown, written by writeSettings. */
    bool lastScopeWasLibrary = false;
    /*  THE FOLDERS THE USER SELECTED, as selected: each root and whether its subtree
        came with it. dm->folderList cannot answer this -- a recursive load lists every
        subfolder. Maintained by MW::folderSelectionChange; saved by saveFoldersState. */
    struct FolderRoot { QString path; bool recurse = false; };
    QVector<FolderRoot> folderRoots;
    /*  A Folders filter restore queued at start for the load it begins: exempt from
        MW::reset like libraryFilterRestorePending, cancelled by entering the Library. */
    bool foldersFilterRestorePending = false;
    void saveFoldersState();
    void restoreFoldersState();
    /*  The pending filter restore is the LIBRARY's (not a folder change's), so leaving
        the Library before it lands must cancel it -- see setScope. */
    bool libraryFilterRestorePending = false;
    /*  The next replacing catalog load is the WHOLE Library the user just asked for
        (MW::setCatalogScopeWhole): the picks question has been answered and "Loading the
        library." is on screen, so MW::loadCatalogScope neither asks again nor replaces
        the message with "Loading search results." Consumed there; cleared on leaving
        the Library, so an agreement cannot outlive the request it was given for. */
    bool pendingWholeLibrary = false;
    /*  THE PARKED LIBRARY -- see DataModel::parkScope and "The Parked Library" in
        notes/Documentation.txt. setScope, leaving a settled Library, sets
        parkLibraryOnReset and captures how the Library looked; the folder load's
        MW::reset then parks the model instead of clearing it. setScope, entering the
        Library with one parked, restores it (restoreParkedLibrary) instead of loading. */
    struct ParkedLibraryView {
        QVariantMap filters;            // Filters::persistableState
        bool filtered = false;          // Filters::isAnyFilter when parked
        QString currentKey;
    };
    ParkedLibraryView parkedLibraryView;
    bool parkLibraryOnReset = false;
    int libraryRestoreCount = 0;          // restores completed (self-test)
    bool libraryParkable(QString *why = nullptr) const;
    void restoreParkedLibrary(const QSet<QString> &changed);
    void dropParkedLibrary(const QString &why);
    void prepareLibraryPark(const QString &src);
    void enterLibraryPanel(bool restoreParked, const QSet<QString> &changed);
    void repairRowsWhenSettled(const QStringList &paths);
    /*  THE LIBRARY SNAPSHOT -- the parked Library on disk (Datamodel/librarysnapshot.cpp):
        written at quit, read on the first Library entry of a session that has nothing
        parked. More than kMaxSnapshotChanges rows rewritten since means a full load. */
    QString librarySnapshotPath() const;
    void saveLibrarySnapshot();
    void startLibrarySnapshotRestore();
    void finishLibrarySnapshotRestore(
        quint64 gen, std::shared_ptr<std::unique_ptr<DataModel::ParkedScope>> holder,
        std::shared_ptr<DataModel::LibrarySnapshotMeta> meta, const QStringList &changed,
        const QString &why, qint64 readMs);
    quint64 librarySnapshotGen = 0;
    int lastSnapshotChanged = -1;        // rows re-read after the last snapshot restore
    int settledRepairs = 0;              // repairRowsWhenSettled hand-offs (self-test)
    quint64 modelResetGen = 0;           // MW::reset count: "is it the same model?"
    static constexpr int kMaxSnapshotChanges = 20000;
    /*  THE VIEWS STAY COVERED UNTIL THE LIBRARY IS READY TO SHOW. Every replacing
        Library load raises it (loadCatalogScope), so the rows streaming in, the restored
        sort and a restored filter are never seen as three successive pictures. Lifted by
        metadataComplete once sorted (no filter restore pending), by
        restoreFiltersAfterFolderChange when the restored filter lands, and on every path
        on which that restore is abandoned or can no longer come. See "REOPEN LIBRARY AS
        IT WAS LEFT" in notes/Documentation.txt. */
    void raiseLoadCurtain();
    /*  revealView: put the mode's page (prevCentralView) in place BEFORE the cover
        comes off, so the reveal is the finished view rather than the message pane
        underneath. For the "ready" lifts; not for Esc or leaving the Library. */
    void lowerLoadCurtain(QString src, bool revealView = false);
    void centerViewsOnCurrent(const QString &src);
    bool isLoadCurtainUp() const { return loadCurtainUp; }
    bool loadCurtainUp = false;
    LoadCurtain *centralCurtain = nullptr;
    LoadCurtain *thumbCurtain = nullptr;
    /*  THE MODULE BUTTONS ARE GREYED UNTIL THE MODEL HAS ROWS (from launch, and after
        any clear) AND WHILE A CATALOG FILL RUNS: from loadCatalogScope until
        folderChanged (or a stop). A workflow switch mid-fill would rebuild the layout
        under a model that is still arriving. See MW::syncWorkflowButtonEnabled. */
    void setCatalogLoading(bool loading);
    void syncWorkflowButtonEnabled(int wf);
    void syncWorkflowButtonsEnabled();
    QAction *workflowAction(int wf) const;
    bool isCatalogLoading = false;
    void applySortAfterLoad();          // the user's sort, put back by metadataComplete
    void saveLibraryState();
    void queueLibraryStateRestore();
    /*  THE SELECTION, part of "Reopen as it was left": saved with the Library and
        Folders states (current image first), put back once the load has sorted --
        see queueSelectionRestore. Pending until metadataLoaded; cancelled by a scope
        change, like the filter restore. */
    QStringList selectionKeysToSave() const;
    void queueSelectionRestore(const QStringList &keys, G::Scope scope, int loads = 1);
    void applySelectionRestore();
    void cancelSelectionRestore();
    QStringList pendingSelectionKeys;
    G::Scope pendingSelectionScope = G::Scope::Folders;
    int pendingSelectionLoads = 0;          // metadataLoaded events still to wait for
    QMetaObject::Connection selectionRestoreConn;
    QString updateSkipVersion;          // version the user chose to skip (suppresses startup dialog)
    bool turnOffEmbellish = true;
    bool deleteWarning = true;
    /*  Remind at close that picks have not been ingested, with the option to clear
        them. See MW::okToCloseWithPicks. */
    bool pickLossWarning = true;
    bool isFirstImageSelected = true;
    bool isLogAllToFileForDebugging = false;

    // appearance
    bool isImageInfoVisible;
    bool isRatingBadgeVisible;
    bool isIconNumberVisible;
    int infoOverlayFontSize = 20;
    int classificationBadgeInImageDiameter;
    int classificationBadgeSizeFactor;
    int iconNumberSize;

    // files
    QString folderAndFileChangePath = "";
    bool rememberLastDir;
    QString lastDir;
    QString lastFileIfCrash;
//    bool inclSubfolders;
    int maxRecentFolders = 20;
    int maxIngestHistoryFolders = 20;

    // ingest
    QString ingestRootFolder;
    QString ingestRootFolder2;
    int pathTemplateSelected;
    int pathTemplateSelected2;
    int filenameTemplateSelected;
    QString manualFolderPath;
    QString manualFolderPath2;
    bool combineRawJpg;
    bool autoIngestFolderPath;
    bool autoEjectUsb;
    bool integrityCheck;

    bool isBackgroundIngest;
    bool isBackgroundIngestBeep;
    bool ingestIncludeXmpSidecar;
    bool backupIngest;
    bool gotoIngestFolder;
    QString lastIngestLocation;     // used when exit ingest to show is gotoIngestFolder == true

    // preference dialog
    bool isSoloPrefDlg;

    // preferences: slideshow
    int slideShowDelay;
    bool isSlideShowRandom;
    bool isSlideShowWrap = true;
    QStack<QString> *slideshowRandomHistoryStack;
    /*  The workflow the Slide Show module was entered from, put back when that show
        stops, with the custom workspace that was standing in for it (-1 for none).
        kNoSlideShowReturn when the show was started by S, which does not change the
        layout. See MW::invokeSlideShowWorkflow. */
    static constexpr int kNoSlideShowReturn = -2;
    int slideShowReturnWorkflow = kNoSlideShowReturn;
    int slideShowReturnCustomWs = -1;
    bool slideShowReturnWinnowDefault = false;

    /* preferences: map. An OPTIONAL tile provider for the Map module: with mapTileUrl
       empty the map uses OpenStreetMap's own tiles, which need no key (see
       MapTileSource). The attribution is drawn on the map, as providers require. */
    QString mapStyle = "standard";      // standard | cyclosm | opentopo | custom
    QString mapTileUrl;
    QString mapTileKey;
    QString mapAttribution;
    int mapMaxZoom = 19;

    // preferences: cache
    int cacheBarProgressWidth;

    // first use
    bool isFirstTimeTableViewVisible = true;

    /*  A quit asked for while a background ingest runs: MW::closeEvent declines it and
        MW::ingestFinished closes the window when the copy is done.  See closeEvent. */
    bool quitWhenIngestDone = false;

    // tooltip for tabs in docked and tabified panels
    // int prevTabIndex= -1;

    QDir currRootDir;
    int instance;

    enum centralWidgetTabs {
        LoupeTab,       // 0
        VideoTab,       // 1
        CompareTab,     // 2
        TableTab,       // 3
        GridTab,        // 4
        StartTab,       // 5
        MessageTab,     // 6
        BlankTab,       // 7
        MapTab,         // 8    the Map module (MW::showMapPage)
        EmbelTab        // 9    rgh req'd? for coord help?
    };

    enum Tog {
        toggle,
        off,
        on
    };

    // mode change
    QString prevMode;
    int scrollRow;              // the row to scroll to when change mode
//    QModelIndex currDmIdx;   // the datamodel index for the current proxy index
    bool modeChangeJustHappened;
    bool gridDisplayFirstOpen = true;
    bool justUpdatedBestFit;
    /*  THE SORT THE USER CHOSE. Only a user's choice (menu, direction button, table
        header) changes these two; a load, a filter, a workspace or a source change
        never does. Saved in settings ("Sort" group). */
    int sortColumn = G::NameColumn;
    bool isReverseSort = false;
    bool prevIsReverseSort = false;
    bool preferencesHasFocus = false;
    bool workspaceChanged = false;

    bool remoteAccess = false;
    bool showImageCount = true;
    bool copyOp;
    bool isDragDrop;
    QString dragDropFilePath;
    QString dragDropFolderPath;
    int maxThumbSpaceHeight;
    QString pickMemSize;
    bool isVisiblePick = false;     // a picked row passes the filter (updatePickDependentActions)
    WidgetCSS widgetCSS;

    void test();                // for debugging
    void mergeProjectFiles();   // to send to Gemini

protected:
    bool eventFilter(QObject *obj, QEvent *event) override;
    void moveEvent(QMoveEvent *event) override;
    void resizeEvent(QResizeEvent *event) override;
    void closeEvent(QCloseEvent *event) override;
    void showEvent(QShowEvent *event) override;
    void keyPressEvent(QKeyEvent *event) override;
    void keyReleaseEvent(QKeyEvent *event) override;
    void dropEvent(QDropEvent *event) override;
    void dragEnterEvent(QDragEnterEvent *event) override;
    void dragLeaveEvent(QDragLeaveEvent *event) override;
    void dragMoveEvent(QDragMoveEvent *event) override;
    void changeEvent(QEvent *event) override;

signals:
    void updateCurrent(QModelIndex sfIdx, int instance);
    void setValDm(int dmRow, int dmCol, QVariant value, int instance, QString src = "MW",
                    int role = Qt::EditRole);
    void setValSf(int sfRow, int sfCol, QVariant value, int instance, QString src = "MW",
                    int role = Qt::EditRole);
    void setValuePath(QString fPath, int col, QVariant value, int instance, int role);
    void initializeImageCache();
    void setAutoMaxMB(bool autoSize, ImageCache::AutoStrategy strategy);
    void setMaxMB(quint64 mb);
    void setImageCachePosition(QString, QString);
    void imageCacheFilterChange(QString, QString);
    void imageCacheColorManageChange();
    void imageCacheReloadSeeded(QString fPath, QImage image, bool colorManage);
    void resizeMW(QRect mainWindowRect, QRect centralWidgetRect);
    // void closeZoomDlg();        // not being used
    void metadataLoaded();
    void aSyncGo(int);          // rgh req'd?
    void needToShow();          // not being used
    void abortMDCache();        // not being used
    void abortMetaRead();
    void abortImageCache();
    void abortBuildFilters();   // not being used
    void abortFrameDecoder();   // not being used
    void abortEmbelExport();
    void abortHueReport();
    void abortStackOperation();
    void abortFocusStack();
    void fusionFinished(bool ok, const QString &outputImagePath,
                        const QString &depthMapPath);

public:
    /*  How many loaded rows are In cloud (a placeholder, not downloaded), for the status
        bar. Counted after a load (countInCloudRows) and by every applyAvailability. */
    int inCloudRows = 0;

public slots:
//    void prevSessionWindowLocation(QWindow::Visibility visibility);
    void showMouseCursor();
    void hideMouseCursor();
    void whenActivated(Qt::ApplicationState state);
    void appStateChange(Qt::ApplicationState state);
    void handleStartupArgs(const QString &msg);
    /* Load a catalog search result -- images from any number of folders as one set.
       append = false REPLACES what is loaded (the same reset as a folder change);
       append = true adds to it, the way ctrl-clicking a second folder does. */
    void loadCatalogResults(const QStringList &paths, bool append = false,
                            const CatalogQuery &query = CatalogQuery());
    /*  The same load from whole index ROWS rather than paths -- what the Filter dock now
        hands over. Nothing is read from disk to fill the model; see
        DataModel::addCatalogRows. */
    void loadCatalogRows(const QVector<CatalogRow> &rows, bool append = false,
                         const CatalogQuery &query = CatalogQuery());
    /*  FilterPanel::resultsDelta: splice a few catalog paths in / out of the loaded
        Library without reloading it, so filters and place survive a scan or an export. */
    void applyCatalogDelta(const QVector<CatalogRow> &rows, const QStringList &added,
                           const QStringList &removed, const CatalogQuery &query);
    /*  What the two above share: the teardown a replace needs, the queued fill, and the
        one availability pass over the set. Only the ScopeRequest differs between them. */
    void loadCatalogScope(const ScopeRequest &req, const QStringList &paths);
    /*  Mark the rows the catalog can no longer open: one database pass and one mount-table
        walk for the whole set, off the GUI thread. Run when the fill is COMPLETE. */
    void queueAvailabilityPass(const QStringList &paths);
    /*  Write an availability pass's answers (row key -> state) into the model, and bring
        the Filters category, icons and LibTree along. GUI thread. */
    void applyAvailability(const QHash<QString, Catalog::Availability> &avail);
    /*  Recount inCloudRows (below, in a plain public: section -- moc refuses data under
        slots:) and refresh the status bar if it changed. */
    void countInCloudRows();
    /*  The image the loupe shows is the one network read that goes first (File/
        netfetch.h); selecting an image, or opening the loupe on it, is asking for it
        after a stop or a failure. */
    void updateNetForeground();
    /*  VolumeMonitor: drives were plugged in / pulled. Re-marks the loaded rows on them,
        tells the user about drives the Library uses, and scans a returning drive's part
        of the catalog scope. See Utilities/volumemonitor.h. */
    void onVolumesChanged(const QStringList &mounted, const QStringList &unmounted);
    void scanReturnedVolume(const QString &root, int attempt);
    /*  Can the file behind this row key be written right now? False when its row is
        Offline, Missing or In cloud, or the file is not there (a folder row whose drive went before
        VolumeMonitor noticed). Edits that write a sidecar or the file skip such an image
        and say so, rather than changing the model and the catalog for a write that
        failed. */
    bool isFileReachable(const QString &key) const;
    /*  isFileReachable for an edit that writes ONLY THE SIDECAR (rating, color label,
        keywords). An In cloud row passes too -- the image's bytes are not needed -- when
        its metadata was read (from the index: the edit must start from the image's real
        keywords, or the sidecar would hide them) and its sidecar is not itself a
        placeholder (opening one would download it, on the GUI thread). */
    bool isSidecarWritable(const QString &key) const;
    /*  The standard wording for "n images were skipped because their files are offline
        or missing", for an edit to show after it ran. Empty when n is 0. */
    static QString unreachableEditText(int n);
    /*  A scroll-in verification pass found these rows out of date with their files:
        clear the row so MetaRead reads it again, and remember it so the corrected row
        is committed back to the catalog when the read lands. See Cache/scrollverify.h. */
    void refreshStaleRows(const QStringList &paths);
    /*  Thumbnail context menu "Regenerate thumbnails": drop the cached thumbnail and
        index row of each selected file and read it again (Main/mwstalethumbs.cpp). */
    void regenerateThumbnails();
    /*  Quit gave up on a reader that would not stop (MetaRead::readersStuck): explain,
        before closeEvent ends with std::_Exit. */
    void showReadersStuckDialog(const QStringList &files);
    /*  STALE EMBEDDED JPEG THUMBNAILS (Image/stalethumb.h, Main/mwstalethumbs.cpp).
        A Reader found one and drew the icon from the image instead; collect it and,
        once the burst settles, offer to repair the files. */
    void noteStaleEmbeddedThumb(QString fPath);
    // a catalog scan's findings (CatalogScanner::staleEmbeddedThumbs)
    void noteStaleEmbeddedThumbs(const QStringList &paths);
    /*  The catalog payload for the rows refreshStaleRows cleared, built once their
        re-read has landed. Rows still unread stay pending for the next completion. */
    QVector<CatalogRow> catalogRowsForStale();
    /*  Commit the rows the verification passes had re-read, whenever they are ready --
        not only when a load completes. See the definition. */
    void drainStaleRecommit();
    /*  DIAGNOSTIC: after a load settles, find visible-range rows that still have no
        thumbnail and write what happened to them (RowTrail + model + MetaRead state) to
        <AppData>/Log/blank_rows.txt. Two-phase: a row must stay blank for 5 s. */
    void checkBlankRows(const QString &why, bool confirm = false,
                        const QStringList &candidates = {}, int attempt = 0);
    /*  checkBlankRows' predicate: no icon, not a video, file present. */
    bool isBlankThumbRow(int sfRow) const;
    /*  Write the candidates that are still blank to blank_rows.txt; returns how many. */
    int writeBlankRowReport(const QString &why, const QStringList &candidates);
    /*  HEADLESS CATALOG LOAD, against the user's real index: what clicking Catalog
        actually costs. --catalogload <optional path filter>. Prints the time to the
        first batch and to the last, then exits. See Cache/catalogprobe.h for why this
        cannot be a unit test. Called from main, like the other test modes. */
    void runCatalogLoadTest(const QString &pathFilter);
    /*  Probe: a 20 ms timeline of the central area. See the definition. */
    void startCentralTimeline(std::shared_ptr<QElapsedTimer> clock);
    void timelineMark(const char *what);
    /*  GUI STALL WATCHDOG. A timer that should fire every 250 ms and reports when it was
        LATE, which is the only direct measurement of a beachball: it says when the event
        loop froze and for how long, so the [PERF] lines either side of the gap say what
        did it. Armed automatically once the model is large (a catalog scope), so a person
        can reproduce a stall without setting an environment variable first. */
    void armGuiStallWatchdog();
    int  guiStallInterval() const;
    /*  THE CURRENT IMAGE ALWAYS WINS, VISIBLY (Documentation 4.4.14). A loupe miss shows
        the thumbnail (showLoupePlaceholder) and arms the watchdog, which re-posts the
        cache position until the real pixels are up and reports one issue if they never
        come. */
    bool showLoupePlaceholder(const QString &fPath);
    void armLoupeWatchdog(const QString &fPath);
    void loupeWatchdog();
    /*  Start / stop the background scan over catalogScope. automatic says the user did
        not press anything -- see maybeAutoScanCatalog -- which is what earns the run a
        popup at the end, since nothing else accounts for it. only, when not empty, is
        the part of the scope to walk -- the include rows an edit just added -- and the
        scope's exclude rows go with it. */
    void startCatalogScan(bool automatic = false, const CatalogScope &only = CatalogScope());
    /*  Manage Catalog's draft, applied: forget what it disowns (asking first; declining
        puts the table back), then scan only what it gained. */
    void applyCatalogScopeAndScan(const CatalogScope &scope);
    /*  SELECTING THE LIBRARY IS ASKING WHETHER IT IS STILL TRUE. A catalog is an index of
        a filesystem that keeps changing underneath it, and the moment the user asks to
        look at the whole library is the moment a stale one matters most -- so the scan
        they would otherwise have to remember to press runs itself.

        THROTTLED, because selecting Library is a cheap gesture and a scope walk is not.
        G::autoScanCatalogMinutes is the floor between automatic runs; the Scan button is
        unaffected and always runs at once. */
    void maybeAutoScanCatalog(const QString &src, bool loadExpected = false);
    /*  Start the automatic scan that maybeAutoScanCatalog deferred, if it is still
        wanted. Called when a load finishes, and by the fallback timer. */
    void runPendingCatalogScan();
    /*  IS THIS FOLDER INSIDE THE CATALOG SCOPE? The scope table is definitive: browsing
        a folder catalogues it only when the table says that folder belongs in the index.
        Empty table = nothing is in scope, which is why the first-run prompt exists. */
    bool isCatalogScopeFolder(const QString &folder) const;
    /* The subset of rows the scope table admits, answered once per folder. */
    QVector<CatalogRow> inCatalogScope(const QVector<CatalogRow> &rows) const;
    /*  NEW FILES JOIN THE CATALOG. The FileOps::onCreated hook: an image Winnow just
        made (export, ingest, stack, embellish, copy, move) in a folder the scope admits
        is indexed now rather than at the next scan. Any thread -- it only queues; the
        paths are batched for a moment on the GUI thread, filtered by scope and
        extension, and handed to CatalogScanner::indexFiles. */
    void catalogCreatedFiles(const QStringList &paths);
    void flushCatalogCreatedFiles();
    /* Redraw what shows the catalog after Winnow changed it outside a scan (files
       indexed as they were made, a deleted folder forgotten): the Filter panel
       re-query, LibTree counts and the Manage Catalog status. The same redraw a
       finished scan does. */
    void refreshLibraryAfterCatalogChange();
    /* Index the created files still waiting on the batch NOW, then refresh the Library
       once the scanner has committed them. A focus stack run in the Library. */
    void catalogCreatedFilesThenRefreshLibrary();
    /*  Ask the user to define a scope, ONCE, the first time browsing would have
        catalogued something and the table is empty. Returns true if it was shown. */
    void promptForCatalogScope();
    /* "84,102 images catalogued in 312 folders", or why there are none. Shown when the
       editor opens and again when a scan ends. */
    QString catalogStatusText() const;
    /*  MAKE THE CATALOG MATCH THE SCOPE TABLE: forget every catalogued folder the table
        no longer admits. The table is not merely a scan list -- it is the statement of
        what the catalog holds -- so a row removed, an exclusion added or a reach turned
        off has to reach the index, or the two drift apart with nothing to reveal it.

        confirm PUTS THE COUNT IN FRONT OF THE USER FIRST and returns -1 if they decline,
        which the caller answers by putting the scope back: cancelling must not leave the
        catalog holding folders the table has disowned. Silent (confirm false) is for the
        scan, where the scope that authorises the deletion was confirmed when it was
        edited. Returns rows forgotten, 0 if there was nothing to do. */
    int reconcileCatalogToScope(bool confirm);
    /*  ASKING FOR AN EMPTY CATALOG OPENS THE PLACE IT IS FILLED. Every user door into
        the catalog scope calls this first; true means it handled the invocation and the
        caller must not switch scope. Returns false when there is something to browse,
        and when the index will not open at all -- that case greys Open Catalog out with
        its own reason and a folder table cannot fix it. */
    bool catalogEmptyOpenManage(const QString &src);
    /* The destructive confirmation itself. whole says the last row is going, which is a
       bigger action than dropping a folder and reads as one. */
    bool confirmCatalogForget(int images, int folders, bool whole);
    /* The include (or exclude) rows that carry the arithmetic: rows nested inside another
       row of the same kind add nothing of their own, and an exclusion outside every
       included tree subtracts folders nothing added. */
    CatalogScope catalogScopeEffective(bool include) const;
    /* Tell the editor what each scope row holds on disk, so the user can see whether
       adding a folder achieved anything. */
    void updateCatalogCounts();
    void stopCatalogScan();
    /*  Help > Diagnostics > Catalog, the Manage Catalog Diagnostics button, and the "see
        which" link in its status line: every file behind the gap between the folders and
        the index, with the reason it is there, plus where the last scan spent its time.
        The walk runs off the GUI thread. */
    void diagnosticsCatalog();
    /*  A SCAN THAT DID NOT FINISH PICKS UP AT THE NEXT LAUNCH. Checked once, after
        start-up has settled; files already indexed are skipped by staleOf, so the run
        resumes near where the last one stopped. A scan the user stopped is not
        resumed. */
    void resumeIncompleteCatalogScan();
    /* Open the Catalogued Folders editor -- which folders are indexed in the background.
       Created on first use and kept, so it can stay open while a scan runs. Reachable
       from the Catalog panel and File > Manage Catalog. */
    void manageCatalogRoots();
    /* Drop the develop caches that belong to the images being replaced. Shared by
       folderSelectionChange and loadCatalogResults. */
    void resetDevelopCachesForNewFolder();
    /* Whether the current image's folder will take a sidecar write (memoised per
       folder in folderWritableCache). Drives the Develop read-only warning. */
    bool currentImageFolderIsWritable();

    void folderSelectionChange(QString folderPath = "",
                               G::FolderOp op = G::FolderOp::Add,
                               bool resetDataModel = true, bool recurse = false);
    // void folderSelectionChange(QString folderPath = "", QString op = "Add",
    //                            bool resetDataModel = true, bool recurse = false);
    void fileSelectionChange(QModelIndex current, QModelIndex, bool clearSelection = true, QString src = "");
    void folderAndFileSelectionChange(QString fPath, QString src = "");
    void currentFolderDeletedExternally(QString path);
    void refresh();
    void refreshAfterRemoval(const QStringList &removed);
    void refreshViews(QString srcFun);
    void updateImageCount();
    void stop(QString src = "");
    bool reset(QString src = "");
    void waitUntilMetadataLoaded(int ms, QString src = "");
    void nullFiltration();
    void updateFilterMenu(QString source = "");
    void filterLastDay();
    void searchTextEdit();
    void handleDrop(QString fPath);
    // void handleDrop(QDropEvent *event);
    // void handleDrop(const QMimeData *mimeData);
    void sortIndicatorChanged(int column, Qt::SortOrder sortOrder);
    void setProgress(int value);
    void setStatus(QString state);
    /*  The live drag message (IconView::startDrag), painted at once: during a macOS drag
        a queued repaint may wait until the drag ends. Empty restores the usual status. */
    void setDragStatus(const QString &msg);
    void updateStatus(bool keepBase = true, QString s = "", QString source = "");
    void updateSidecarStatus(QString fPath);
    void dropOp(Qt::KeyboardModifiers keyMods, bool dirOp, QString cpMvDirPath);
    void setThumbDockHeight();  // signal from thumbView
    void setThumbDockFeatures(Qt::DockWidgetArea area);
    void setThumbDockFloatFeatures(bool isFloat);
    void resortImageCache();
    void setCentralMessage(QString message);
    /*  A progress line for the stages of a load that run AFTER the images have been
        counted into the datamodel -- see MW::folderChangeCompleted and BuildFilters.
        Unlike setCentralMessage it only writes when the central widget is ALREADY
        showing the message pane, so a stage that reports itself after the loupe has
        appeared cannot yank the view back off the picture. */
    void setCentralProgressMessage(QString message);
    /* "43,050 images loaded.\n\n" -- the first line of every stage message above, so the
       count the user was last given does not disappear while the stages tick over. */
    QString loadedMsg() const;
    bool showCentralMessageIfNoImages();
    void slideShow();
    void slideShowResetDelay();
    void slideShowResetSequence();
    void slideshowHelpMsg();
    /*  The in-slideshow keys, one slot each, so MW::keyReleaseEvent and the
        View > Slide Show menu items run the same code.  Every one is a no-op unless a
        slideshow is running. */
    void slideShowNext();
    void slideShowPrevRandom();
    void slideShowPauseOrContinue();
    void slideShowToggleWrap();
    void slideShowToggleRandom();
    void slideShowKeysHelp();
    void slideShowSetDelayFromAction(QAction *action);
    void syncSlideShowMenuEnabled();
    void rptIngestErrors(QStringList failedToCopy, QStringList integrityFailure);
    void invokeCurrentWorkspace();
    void invokeWorkspaceFromAction(QAction *workAction);
    void invokeCustomWorkspace(int i);
    void enterWorkflowLayout(int wf, int customWs, bool isWinnowDefault);
    void showWorkflowContextMenu(int wf, QToolButton *btn, const QPoint &pos);
    void invokeWorkspace(const WorkspaceData &w);
    void invokeRecentFolder(QAction *recentFolderActions);
    void invokeIngestHistoryFolder(QAction *ingestHistoryFolderActions);
    void snapshotWorkspace(WorkspaceData &wsd);
    void manageWorkspaces(int wf = -1);     // wf: list only that workflow's
    void deleteWorkspace(int n);
    /* Restore the main window dock layout, migrating a state saved by a build with fewer
       docks instead of throwing it away.  See MW::winnowStateVersion. */
    bool restoreWindowState(const QByteArray &state);
    void placeDocksAddedSince(int stateVersion);
    void builtInDefaultWorkspace();
    /* Size and centre the window on the primary screen.  Used by the built-in layout and
       on a first run, where a workflow workspace (which does not own the window position
       and size) has nothing to restore. */
    void centreWindowOnPrimaryScreen();

    /*  Workflow workspaces.  See the Workflow enum above. */
    void invokeWorkflowWorkspace(int wf);
    void invokeWorkflowLayout(int wf, int lay);
    /*  Window > Workspace > Modify Default with Current Layout > <layout>, Reset
        Default > <layout> / All, and Update Custom Workspace "x". */
    void saveLayoutAsDefault(int lay);
    void saveLayoutAsWinnowDefault(int lay);
    void resetDefaultLayout(int lay);
    void revertAllLayouts();
    void updateCustomWorkspace();
    /*  Library | Folders: the Module dock's source buttons and View > Library / Folders.
        In Browse the layout follows the source. */
    void chooseSource(bool library, const QString &src, bool restore = false);
    void loadWorkflowDefaults();
    void loadWorkflowLayouts();
    void migrateWorkflowKey(const QString &from, const QString &to);
    void saveWorkflowLayout(int lay);
    bool hasUserLayout(int lay) const;
    /*  The layout slot the current layout belongs to: workflowLayout(currentWorkflow). */
    int currentLayoutSlot() const;
    QString customWorkflowName(int wf) const;
    static QString workflowKeyFor(int wf);
    static int workflowFromKey(const QString &key);
    void syncWorkflowWorkspaceMenus();
    /*  Window > Restore Previous Size and Position (Main/workspaces.cpp). */
    void noteWindowPlacement();
    void restorePreviousWindowPlacement();
    void refreshRestoreWindowAction();
    /*  Window > Resize to Exact Dimensions...: asks for a width and height. */
    void resizeWindowToExact();
    bool writeWorkflowDefaultsJson(QString &path, QString &err) const;
    void requestView(int view);
    void invokeBrowseWorkflow();
    void invokeEmbellishWorkflow();
    void invokeSlideShowWorkflow();
    void leaveSlideShowWorkflow();
    void invokeMapWorkflow();
    void showMapPage();
    bool inMapModule() const;
    void applyMapProvider();
    void resetLayout();
    void syncWorkflowSwitcher();
    void styleWorkflowSwitcher();       // re-applied by setBackgroundShade
    void updateWindowTitle();
    /* One field list for every workspace serialisation (QSettings and JSON).  Add a new
       WorkspaceData field HERE, plus MW::snapshotWorkspace and MW::invokeWorkspace. */
    QVariantMap workspaceToMap(const WorkspaceData &wsd) const;
    void workspaceFromMap(const QVariantMap &m, WorkspaceData &wsd) const;
    QJsonObject workspaceToJson(const WorkspaceData &wsd) const;
    void workspaceFromJson(const QJsonObject &o, WorkspaceData &wsd) const;
    QString reportWorkspaces();
    void reportWorkspaceNum(int n);
    void reportWorkspace(WorkspaceData &ws, QString src = "");
    void loadWorkspaces();
    void saveWorkspaces();
    void readWorkspaceSettings(WorkspaceData &wsd);
    void writeWorkspaceSettings(const WorkspaceData &wsd);

private slots:
    void focusChange(QWidget *previous, QWidget *current);
    void resetFocus();
    /* STARTUP FOCUS: when Winnow opens, the thumbnail strip or the grid gets the keyboard
       focus the moment it becomes visible, so the arrow keys move through the images
       straight away. Armed from launch; disarmed once a view holds the focus AND the
       app has been activated (activation runs resetFocus, which would otherwise take it
       back to the window). See focusStartupView. */
    void focusStartupView();   // flags: startupViewFocusArmed (private: below)
    void onSpotEditBegin();
    void manageModels();
    void checkForUpdate(bool silent = false);
    void showWhatsNew(bool updated = false);
    void onUpdateCheckReply(QNetworkReply *reply);
    void downloadUpdate(const QString &assetUrl, qint64 size, const QByteArray &sha256,
                        bool inPlace);
    void installUpdate(const QString &installerPath);
    void offerUpdate(const QString &version, const QString &notesUrl,
                     const QString &assetUrl, qint64 assetSize, const QByteArray &sha256,
                     const QString &notes);
    void setShowImageCount();
    void about();
    void helpThumbnailSchematic();
    void ingest();
    void exportEmbelFromAction(QAction *embelExportAction);
    void exportEmbel();
    void enableSelectionDependentMenus();
    /* True when any loaded folder is the develop preview cache, which is browsable but
       read-only (see Cache/devpreviewcache.h). Gates every menu action that writes. */
    bool isPreviewCacheFolderLoaded() const;
    void enableStatusBarBtns();
    void renameEjectUsbMenu(QString path);
    void renameAddBookmarkAction(QString path);
    void renameRemoveBookmarkAction(QString path);
    void renamePasteFilesAction(QString folderName);
    void renameDeleteFolderAction(QString folderName);
    void renameCopyFolderPathAction(QString folderName);
    void renameRevealFileAction(QString folderName);
    void renameCreateFolderAction(QString folderName);
    void ejectUsb(QString path);
    void ejectUsbFromContextMenu();
    void renameEraseMemCardFromContextMenu(QString path);
    void refreshViewsOnCacheChange(QString fPath, bool isCached, QString src);
    void searchTextEdit2();
//    void searchTextEdit();

    int ratingLogCount();
    void recoverRatingLog();
    void clearRatingLog();
    void updateRatingLog(QString fPath, QString pickStatus);
    void setRating();

    int colorClassLogCount();
    void recoverColorClassLog();
    void clearColorClassLog();
    void updateColorClassLog(QString fPath, QString pickStatus);
    void setColorClass();
    void setColorClassForRow(int sfRow, QString colorClass);

    /*  KEYWORDS (Main/keywordedit.cpp). Add and/or remove keyword PATHS across the whole
        selection, writing each image's sidecar and updating the model, the filters and
        the catalog. add and remove are full paths ("Fauna|Bird|Heron"), never leaves.
        replace: add only to the images that had something in remove -- a swap, so a
        selected image that never carried the old keyword does not gain the new one. */
    void applyKeywordsToSelection(const QStringList &add, const QStringList &remove,
                                  bool rebuildFilters = true, bool replace = false);
    /*  Rebuild the Keywords filter category after keywords were written. Separate so a
        caller filing several keywords at once pays for one rebuild, not one each. */
    void rebuildKeywordFilters(const QString &src);
    /*  Re-run a full filter build that was aborted after clearing the category tree --
        see the note on the definition. */
    void rebuildAbortedFilters();
    /*  A full build completed: restore the aborted-rebuild retry allowance. */
    void filterBuildCompleted();
    /*  Entering the Keywords workflow: Filters collapsed to its Keywords category, at
        the top. Deferred a tick so the workspace's docks have settled. */
    void focusKeywordsFilters();
    /*  File the CHECKED Filters keywords into the vocabulary node these images were
        dropped on -- one pass per keyword. Returns how many images were filed. */
    int applyKeywordMoves(const QString &targetNodePath, const QStringList &imagePaths);
    /*  Do the datamodel, the Filters item and the catalog agree about each moved keyword?
        Reports the three numbers when they do not -- see the note on the definition. */
    void verifyKeywordMoveCounts(const QList<KeywordMove> &moves);
    /*  Push the authored vocabulary into Filters, so it can mark the keywords that match
        no node in it. */
    void refreshFilterVocabMarking();
    /*  The keyword paths the selection carries, and how many of the selected images carry
        each -- what the Keywords dock's tag zone renders, where a count below the
        selection size is the "* on some" marker. */
    QMap<QString, int> keywordsInSelection() const;

    void setRotation(int degrees);
    void rotateFiles(const QStringList &files, int degrees);   // + Edit > Undo
    /* A Develop dock slider changed: schedule a coalesced proxy re-render now and (re)arm the
       full-resolution settle render. Connected to DevelopProperties::paramsChanged. */
    void developParamsChange();
    /* Re-render the current image through Develop + OutputTransform and push it to the loupe.
       fullRes=false renders the screen-resolution proxy (interactive drag); fullRes=true
       renders the full image (drag settled). The WorkingImage-cache hot path: no decode. */
    void renderDevelopPreview(bool fullRes);

    /* ---- Pixel layers (mwlayers.cpp; "Layers in Develop" in notes/Documentation.md) ---- */
    void createLayerPool();
    void pasteInDevelop();              // Cmd+V: a picture as a layer, files as files
    void pasteLayer();
    void layerFromFile();
    void copyToLayer();                 // Cmd+J: the active mask's pixels, as a layer
    void copyPixels();                  // Cmd+C with a Lasso or Marquee open: for other apps
    bool selectionToolOpen() const;
    void toggleLayerTool(int mode);     // LayerTool::Mode; the same one again puts it away
    bool readyToDraw();                 // can text or a shape go on the photo now?
    void onTextOpened(const QString &layer, int item);      // double-clicked on the photo
    void showDevelopAnnotationMenu();   // the action row's: Paint, Text, Rectangle ...
    void annotate(const QAction *chosen);       // ...or of New Layer > Annotations
    /* New Layer: Masks, Pixels and Annotations, in the Layers bar's [+] and the Develop
       menu. newLayerFrom does what was chosen in either. */
    void showNewLayerMenu();
    void addNewLayerMenus(QMenu *menu);
    void addNewMasks(QMenu *menu);
    void addNewPixels(QMenu *menu);
    void addNewAnnotations(QMenu *menu);
    void newLayerFrom(const QAction *chosen);
    void packStrokes();                 // the active layer's, to the .wlayers file
    void usePackedStrokes(const QString &fPath, const PixelContent &was,
                          const QString &asset);
    /* The layers up to index (-1 = all) to one picture over them; again: that baked
       layer, made anew. DevelopProperties::bakeJob. */
    void bakeLayers(int index = -1, bool again = false);
    void onBakeHidesEdit(const QString &name);
    /* Later, once it has been left, if its stored pixels changed (or edits were cleared). */
    void tidyLayers(const QString &source, bool cleared = false);
    void onLayerToolChanged(int mode, const PixelContent &content);
    void onPaintColorWanted(double xFraction, double yFraction);
    bool shownColorAt(double xFraction, double yFraction, double rgb[3]) const;
    /* The same in sRGB, whatever a soft proof renders into. */
    bool shownColorSrgb(double xFraction, double yFraction, double rgb[3]) const;
    QSizeF layerFrameSize();            // the photo, oriented and uncropped; empty = not yet
    QSizeF photoFrameOf(const QString &fPath);      // any photo's: good for its shape
    /* Launch the full-resolution settle render on developRenderPool (off the GUI thread) so a
       large RAW does not freeze the drag. At most one runs at a time; the result is applied via
       onDevelopFullResReady only if still current. */
    void renderDevelopFullResAsync();
    /* Detail panel 1:1 preview (see the DetailRoiJob note in mainwindow.cpp): the loupe
       picker landed, the point moved / the panel opened, a drag inside the preview, and
       the per-image reset. The point is VIEW state -- no EditParams, no sidecar. */
    void onDetailPointPicked(double nx, double ny);
    /* Lens > Lens Blur: the focus picker landed (a mask-space point -> its depth), and
       the dock's gesture that needs the depth field (DevelopProperties::depthWanted). */
    void onLensFocusPicked(double nx, double ny);
    void onDepthWanted();
    void onDetailRoiNeeded();
    void onDetailPointNudged(int dx, int dy);
    void resetDetailPoint();
    /* After the current image's loupe pixmap is shown, render its saved Develop edits over it (if
       any). No-op for an unedited image. Reuses the coalesced proxy + async settle pipeline. */
    void applyDevelopPreviewIfEdited();
    /* True when the current image has Develop edits that should be shown. A RAW file's edits show
       only in raw mode (useRaw): in preview mode the loupe shows the untouched embedded JPG. A
       non-RAW file (e.g. a JPG) is always the developable image, so its edits show regardless. */
    bool currentDevelopEditsVisible() const;
    /* True if fPath is a raw file (a format that carries an embedded jpg preview). Used by the
       Develop panel to show the raw-only rows (Edit source, Demosaic, Denoise raw). */
    bool isFileRaw(const QString &fPath) const;
    /* The camera model recorded for an image, as the metadata reports it -- the key a
       camera profile is looked up by (CameraProfileStore). Empty when the row is unknown
       or the file carries no model. */
    QString cameraModelFor(const QString &fPath) const;
public:
    /* What the lens profile lookup needs from an image's EXIF (camera, lens, focal
       length, aperture), read from the datamodel row. GUI thread. A plain method, NOT a
       slot: this section is "private slots:", and moc would need LensDb::Shot complete
       to generate an invoker for it (only forward-declared here). */
    LensDb::Shot lensShotFor(const QString &fPath) const;
    /* The RAW RENDERER of an image (Develop/rawrender.h): its recipe's "Render using",
       else the default. Every WorkingImageCache lookup and every Winnow-only gate (PMRID)
       asks this rather than G::decodeRawEngine. GUI thread (it reads the Develop
       panel's recipes); a worker resolves on the GUI thread first and captures it. A
       plain method, NOT a slot, for the reason lensShotFor gives. */
    RawRender::Choice rawRenderFor(const QString &fPath) const;
private slots:
    /* True when the current selection is a video. The Develop module operates on decoded still
       frames, so every Develop entry point (dock load + preview/full-res render) is gated on this to
       avoid trying to develop a video. */
    bool currentIsVideo() const;
    /* GUI-thread completion for a background full-res render: apply the image if its params/image
       are still current, otherwise discard, then re-arm if newer params arrived while it ran.
       out is the sRGB frame (kept, scoped); shown is its display-converted copy (the
       loupe). */
    void onDevelopFullResReady(const QImage &out, const QImage &shown,
                               const QString &fPath, quint64 gen,
                               bool faithful, const QByteArray &recipe,
                               const Geometry &appliedGeom);
    /* The geometry a render started now would apply (stored, crop suppressed while the
       crop tool edits). Full-res completions compare against it. */
    Geometry developRenderGeometry() const;
    /* True when a render must leave the recipe's kaleidoscope off: an input-space overlay
       (mask / tint / spot brush) is up, or the crop tool's level / warp modifier is held. */
    bool developKaleidoSuppressed() const;
    /* While the crop tool shows the uncropped canvas: set g's fold window to the crop the
       image had when the window was captured, so the pattern stays as it was under the
       overlay (Geometry::foldX). Captured lazily per image; resetDevelopCropFold forces a
       fresh capture (session start / end, level, rectify, reset). */
    void developCropFold(Geometry &g) const;
    void resetDevelopCropFold() { developCropFoldPath.clear(); }
    /* Global image the develop render pipeline should start from: the raw-DENOISED WorkingImage when
       the Global scope has "Denoise raw" (denoiseLuma/denoiseChroma) set and it is ready, else the
       clean cached WorkingImage. Pure lookup (no work); the async compute is ensureRawDenoise(). */
    std::shared_ptr<const WorkingImage> developRawDenoisedBase(
        const QString &fPath, const EditParams &base,
        const std::shared_ptr<const WorkingImage> &clean);
    /* May w be the CLEAN side of the "Denoise raw" blend? Only a camera-native,
       scene-linear WorkingImage may: the WorkingImageCache also holds display-referred
       entries under a raw's path (Preview mode), and blending one of those against the
       camera-native PMRID base casts the image magenta/green. See the definition. */
    static bool rawDenoiseCleanBaseOk(const std::shared_ptr<const WorkingImage> &w);
    /* Compute the raw-denoised base for the current Global params OFF the GUI thread (developRenderPool),
       cache it (developDenoised), then repaint. Coalesced (one in flight); no-op if already current or
       already computing this key. Called from the settle path so a drag does not spawn many DNN runs. */
    void ensureRawDenoise(const QString &fPath, const EditParams &base,
                          const std::shared_ptr<const WorkingImage> &clean, int iso);
    /* Dock "auto run denoise" checkbox handler: store G::autoRunDenoise (+ persist);
       turning it ON runs the denoise for the current image immediately. */
    void onAutoRunDenoiseToggled(bool on);
    /* Dock "Denoise" checkbox handlers: runRawDenoiseNow forces ensureRawDenoise for the
       current image + Global params regardless of G::autoRunDenoise; clearRawDenoiseNow
       drops the denoised base and re-renders clean. rawDenoiseReadyForCurrent reports
       whether a denoised base is cached for the current image + params (drives the
       "Denoise"/"Denoised" checkbox state). */
    void runRawDenoiseNow();
    void clearRawDenoiseNow();
    bool rawDenoiseReadyForCurrent();
    /* PMRID ran but changed nothing (no ORT in this build / no pmrid.onnx, a non-Bayer
       sensor, or runFailed: the model failed on a tile). Reset the "Denoise" checkbox +
       amount sliders instead of reporting a "Denoised" state that never happened, tell
       the user once, and remember it so later settles do not re-decode the raw for the
       same null result. */
    void reportRawDenoiseUnavailable(const QString &fPath, bool runFailed = false);
    /* Can "Denoise raw" do anything for fPath (build has an inference backend + pmrid.onnx,
       and this sensor's CFA is one PMRID handles)? Cheap -- for the dock, which greys the
       denoise group and shows *reason in its place. */
    bool rawDenoiseAvailable(const QString &fPath, QString *reason = nullptr) const;
    /* Why raw denoise did not run, and what the user can do, for a popup (HTML) or the
       Raw panel's inline reason (plain): from LastInferenceFailure. */
    QString rawDenoiseFailureAdvice(bool html) const;
    /* An inference model fell back to the CPU, or failed (InferenceNotice), queued here
       from whatever thread ran it: tell the user. Installed in initialize. */
    void onInferenceNotice(const InferenceNotice &n);
    /* Show the status-bar "Demosaic" progress row while the CURRENT image's Winnow raw
       demosaic decodes with Auto-run denoise off (relayed from ImageCache). */
    void onDemosaicProgress(const QString &fPath, int done, int total);
    /* Ensure the current image's scene-linear (pre-develop) WorkingImage is cached, decoding it OFF
       the GUI thread when it is missing (evicted / a display-referred one cached), then re-render.
       Coalesced (one decode in flight). Replaces the old synchronous re-decode inside
       renderDevelopPreview that froze the first slider drag by ~1s on a 50MP RAW. */
    void ensureDevelopWork(const QString &fPath);
    /* On-demand version, for a Develop action that needs the pre-develop
       WorkingImage BEFORE any edit exists (WB dropper / Auto white balance). A
       display-referred file is built here and now -- synchronously, so the caller
       can use it on return; raw falls back to the async ensureDevelopWork. See
       DevelopProperties::ensureWorkingImage. */
    void ensureWorkingImageNow(const QString &fPath);
    /* ISO of the current image (sort/filter model, GUI thread) for the denoise model conditioning. */
    int currentImageIso() const;
    /* EXIF rotation (degrees) to apply to a scene-referred render so it matches the loupe. Reads
       the sort/filter model, so it MUST run on the GUI thread. */
    int developOrientationDegrees(const WorkingImage &work, const QString &fPath) const;
    void invalidateDevelopAfterRotation(const QString &fPath);
    void dropMaskReferences(const QString &fPath);
    /* A renderer-wide setting changed without any recipe changing (Faster / Better):
       drop Develop's in-memory frames and intermediates, then re-render. */
    void invalidateDevelopRenderer(bool keepCompareFrames = false);
    /* J in Develop, a histogram lamp or Develop > Show Clipping toggles painting black
       clipping blue and white clipping red over the loupe; rebuilt from each frame
       shown (updateDevelopScopes calls updateClipOverlay). */
    void toggleClipOverlay();
    /* Shift+J in Develop or Develop > Focus Peaking toggles focus peaking -- the
       sharpest parts of the frame shown, painted green -- in the same overlay image. */
    void togglePeakOverlay();
    void updateClipOverlay(const QImage &shown);
    /* Soft proofing (Develop/softproof.h): S in Develop, the
       Develop > Soft Proof submenu, or a click on the loupe's proof badge (which turns
       it off). setSoftProof applies a whole spec: persists the target, intent and
       warning, updates the badge and re-renders. */
    void toggleSoftProof();
    void setSoftProof(const SoftProof::Spec &spec);
    void buildDevelopSoftProofMenu();
    void chooseSoftProofProfile();
    void updateSoftProofBadge();
    /* The Scopes header's view toggles (Clipping, Focus peaking, Soft proof):
       active border + full opacity while on. Called by the three toggle paths above. */
    void syncDevelopViewToggleBtns();
    /* Refresh the Develop scopes (histogram + vectorscope) from the image currently shown: the
       develop preview after a render, else the decoded image. One strided sample pass feeds both
       scopes; no-op (cheap) while the scopes are hidden. A null image clears the scopes. */
    /* verifyVsPreview=false on an interactive proxy tick: skip the grid-sampled
       "Develop differs from Preview" diagnostic, which the settle render re-measures. */
    void updateDevelopScopes(const QImage &shown, bool verifyVsPreview = true);
    QImage developScopesSource();
    /* Raise/clear the loupe's "still rendering" chip from the two SLOW develop stages
       (the off-thread raw decode and the full-res settle). See the impl for why image
       switch is answered this way rather than with a proxy cache. */
    void updateDevelopRenderingHint();
    /* Tell the loupe which geometry (crop/straighten/warp) the frame it is showing was
       rendered with, so the mask / spot overlays -- whose coordinates are all in the
       geometry stage's INPUT space -- can map onto it. Called with each applied render;
       cheap when nothing changed. */
    void pushDevelopGeometryToView();
    /* Expand/collapse the scopes strip below its "Scopes" header, repopulating the
       scopes when it is shown; persists. */
    void setDevelopScopesVisible(bool isVisible);
    /* Apply a scopes-strip choice picked from the scopes menus or the Develop menu's
       Scopes submenu: `layout` is a ScopesView::ScopeLayout or kDevelopScopesHidden,
       `slot` the ScopesView::ScopeSlot for the right-hand scope (-1 keeps the current
       one). Persists the layout, the slot and the visibility. */
    void setDevelopScopesChoice(int layout, int slot);
    /* Right-click in the scopes strip: `menu` arrives part-built with whatever items the
       scope under the cursor added; append the shared scopes-layout section and show it
       at globalPos. The menu is owned by the emitting scope (stack), so this must not
       keep it. */
    void showDevelopScopesMenu(QMenu *menu, QPoint globalPos);
    /* Tick the Scopes submenu item matching the strip's current state (aboutToShow). */
    void syncDevelopScopesMenu();
    /* Append the shared scopes section (developScopesActions, grouped by separators). */
    void addDevelopScopesItems(QMenu *menu);
    /* Show/hide the Develop Transform panel (action-row toggle / "R"); persists. */
    void toggleDevelopTransform();
    /* Arm/disarm the spot tool on the loupe in developSpotMode (the Replace menu, the
       panel's [X], and Q while armed). */
    void toggleDevelopReplace();
    /* "Q" in Develop mode and Develop > Replace Tool: the Replace menu when the tool is
       off (pick a tool), toggleDevelopReplace when it is on. */
    void developReplaceShortcut();
    /* The action-row Replace button: a menu of the spot tools (Spot, Heal, Clone, Fill,
       Object), Show repairs, Turn off (while armed) and Help, like the New mask button's
       tool menu. Opens at the cursor (also from S). */
    void showDevelopReplaceMenu();
    /* "W" in Develop mode: arm/disarm the Basic panel's white-balance dropper. Transform
       claims W for Warp while it is active (arbiter rule 1a), so this only runs when no
       Transform session is up. */
    void toggleDevelopWbSampler();
    /* The color samples (Main/mwsamples.cpp). toggleColorSampler: C, the action-row
       pipette and Develop > Color Sampler. */
    void toggleColorSampler();
    void cancelColorSampler();
    void onColorSampled(QPointF at);
    void onScreenSampled(float r, float g, float b);
    void showSampleMarks();
    void showSamplerMenu();                 // the action-row pipette
    void toggleMaskOverlay();     // "O": hide/show the active mask overlay tint
    /* "\" in Develop mode: flip the loupe between Before (the first History entry, the
       baseline at the bottom of History) and After (the current state). */
    void toggleDevelopBeforeAfter();
    /* Opt+"\" in every mode: flip between the camera's picture (the embedded preview of a
       raw, the file itself otherwise) and the developed one. Outside Develop that is
       toggleBrowseCompare; in Develop it latches the camera preview over the live render
       (toggleDevelopCameraPreview). */
    void toggleCameraPreview();
    /* "\" outside Develop: the CURRENT image's other picture on the loupe (Developed <->
       Camera / Original), momentary and never persisted -- unlike Y (Show Edits), which
       switches every image. See ImageView::showCompare. */
    void toggleBrowseCompare();
    /* Refresh the status-bar picture chip: its word (getPictureShown), the amber
       "edits hidden" state, the compare state and its tooltip. */
    void syncPictureChip();
    void syncSortChip();
    // Take a Browse compare down, if one is up (navigation, mode or view change).
    void endBrowseCompare();
    void toggleDevelopCameraPreview();
    /* Drop the Develop camera-preview latch WITHOUT re-rendering (the caller is about to
       show something else). Safe to call when it is not up. */
    void clearDevelopCameraPreview();
    /* Repaint the tint swatch (it lives on the Mask band): it is filled with the overlay
       color and it carries the blue active border while the tint is shown. */
    void refreshDevelopMaskTintBtn();
    /* Right-click on that button: pick the overlay color / toggle the grayscale
       background without opening the Mask panel. pos is in button coordinates. */
    void showDevelopMaskTintMenu(const QPoint &pos);
    void developNewScope();       // "N": add a scope to the current image's stack
    void toggleSelectionTool(MaskTool tool);     // L, Shift+L
    void developAddToMask();        // "M": pop the submask type menu
    void developExport();         // "X": export the developed selection (opens ExportDlg)
    /* Develop > Export with Preset > <name>: run the named export preset over the
       selection with no dialog, reporting through G::popup. */
    void developExportWithPreset(const QString &presetName);
    void buildDevelopExportPresetMenu();     // rebuild it from the preset store
    void developSavePreset();     // Cmd+Shift+N: save develop state as a preset
    /* Cmd+Shift+C / Cmd+Shift+V in Develop: copy the ticked develop settings to the
       develop clipboard and merge them onto another image (Lightroom's Copy / Paste
       Settings). */
    void developCopySettings();
    void developPasteSettings();
    /* Cmd+U in Develop: Auto Tone (DevelopProperties::autoToneFromKey). */
    void developAutoTone();
    /* H in Develop: hide / show the open tool's pins and handles
       (ImageView::setToolPinsHidden). */
    void toggleDevelopToolPins();
    /* The Develop dock's bottom row: apply the last edited image's Global settings, or
       its whole recipe with masks, to the selection (Lightroom's Previous). */
    void developLastGlobal();
    void developLastWhole();
    /* Enter/exit the crop editor: enter shows the full frame + overlay (geometry suppressed); exit
       commits the crop into the image's EditStack geometry and re-renders the cropped result. */
    void enterDevelopCrop();
    void exitDevelopCrop();
    /* Write the open overlay's rectangle into the current image's geometry. Runs at the
       end of every crop gesture (ImageView::cropSettled), not only on exit, so the crop is
       stored -- and synced to the selection -- before the user can move to another image. */
    void commitDevelopCrop();
    /* The current image changed with the crop tool open: re-seat the overlay on the new
       image's stored crop and take its Esc snapshot. `left` is the geometry of the image
       just left: an uncropped new image takes its crop (single-image selection only). */
    void developCropImageChanged(const Geometry &left);
    /* Tell the loupe which canvas the crop overlay belongs on (ImageView::setCropCanvas):
       the current image, under the geometry a render would apply now (crop suppressed).
       The overlay stays hidden until that frame is on screen. */
    void setDevelopCropCanvas();
    /* Open (or restart) the crop overlay from `initial`, with the panel's aspect, lock
       and flip, on the canvas setDevelopCropCanvas names. Every start goes through
       here. */
    void beginDevelopCropOverlay(QRectF initial);
    /* Esc while the Transform panel is open: cancel the session -- discard every
       crop/straighten/warp change made since it opened (restore the enter-time geometry
       snapshot), drop the overlay WITHOUT committing, and hide the panel. The counterpart
       to toggleDevelopTransform's commit-on-hide. */
    void cancelDevelopTransform();
    /* Rectify the 4-point warp: store the quad + suggested crop into the image's geometry, then
       re-render so the corrected canvas shows with the crop overlay on it (two-phase warp). */
    void rectifyDevelopCrop();
    /* Apply a drawn level line: add deltaDeg to the straighten, auto-fit the crop to the rotation
       wedges, re-render the straightened canvas and restart the crop overlay. */
    void applyDevelopLevel(double deltaDeg);
    /* Angle field: set the straighten to an absolute angle (typed into the panel). */
    void setDevelopLevelAngle(double degrees);
    /* Per-group Transform reset: clear just the crop / straighten / warp (TransformPanel::Part). */
    void resetDevelopTransformPart(int part);
    /* Show / hide the kaleidoscope's canvas handles for the current state (see .cpp). */
    void syncDevelopKaleidoOverlay();
    /* Loupe cursor moved to a normalized position over the displayed image: sample that pixel and
       drive the scopes' readout marker (no-op while the scopes are hidden). */
    void onImageCursorPos(double xFraction, double yFraction);
    /* A click on the image while the Curves panel's point picker is armed: sample that
       pixel and hand it to the dock, which adds a control point at its tone. */
    void onCurvePointPicked(double xFraction, double yFraction);
    void onPointColorPicked(double xFraction, double yFraction);
    void infoViewChanged(QStandardItem* item);
//    void filterLastDay();
    void filterDockTabMousePress();
    void syncActionsWithFilters();
    void filterChange(QString source = "");
    void filterHistoryBack();
    void filterHistoryForward();
    void quickFilter();
    void quickFilterComplete();
    bool isSortFilter();
    void invertFilters();
    void setFilterSolo();
    void setFilterGroups();
    void toggleReject();
    void uncheckAllFilters();
    void clearAllFilters();
    /*  Clear every filter, then filter on any of these keyword paths. The keyword
        list's Filter button, and Filter in the Keywords dock's tag menu. */
    void filterOnKeywords(const QStringList &paths);
    /*  Clear every filter, then include this one Filters item. Cmd/Ctrl+Opt/Alt+click
        in the Filters panel; with Shift on a Folders row, thisFolderOnly also excludes
        the folders inside it. */
    void filterOnlyItem(QTreeWidgetItem *item, bool thisFolderOnly = false);
    /*  A Map module pin click: the Filters "Map pin" category, set to these datamodel
        rows. See the definition. */
    void applyMapPinFilter(const QList<int> &dmRows, bool add);
    void sortChangeFromAction();
    void sortReverse();
    void sortChange(QString src = "Action");
    void updateSortColumn(int sortColumn);
    /*  The Sort menu action for a column, or nullptr for a column only the table can sort
        by (Orientation, ...). One table for every path that syncs the menu to a sort. */
    QAction *sortActionForColumn(int column) const;
    /*  An edit moved the current image under the active sort (the proxy's dynamic
        re-sort): follow it. A no-op after a sort or filter that already did. */
    void followCurrentAfterReorder();
    void toggleSortDirectionClick();
    void toggleSortDirection(Tog n = toggle);
    void toggleModifyImagesClick();
    void toggleModifyImages();
    void toggleUseRawClick();
    void toggleUseRaw(Tog n = toggle, bool reloadCache = true);
    void togglePanToFocusClick();
    void togglePanToFocus(Tog n = toggle);
    void allPreferences();
    void infoViewPreferences();
    void cachePreferences();
    void preferences(QString text = "");
    void externalAppManager();
    void toggleFullScreen();
    void escapeFullScreen();
    void loupeDisplay(QString src = "");
    void gridDisplay();
    void tableDisplay();
    void compareDisplay();
    void newEmbelTemplate();
    void embelTemplateChange(int id);
    void toggleZoomDlg();
    void zoomOut();
    void zoomIn();
    void zoomToFit();
    void mouseSideKeyPress(int direction);
    void keyRight(/*Qt::KeyboardModifiers modifer = Qt::NoModifier*/);
    void keyLeft();
    void keyUp();
    void keyDown();
    void keyPageUp();
    void keyPageDown();
    void keyHome();
    void keyEnd();
    void keyScrollDown();
    void keyScrollUp();
    void keyScrollPageDown();
    void keyScrollPageUp();
    void keyScrollHome();
    void keyScrollEnd();
    void keyScrollCurrent();
    // holdThumb / holdGrid: that view was kept on its own anchor, leave it there
    void scrollToCurrentRowIfNotVisible(bool holdThumb = false, bool holdGrid = false);
    /*  ONE RE-MEASURE OF THE VISIBLE WINDOW WHEN THE EVENT QUEUE TURNS, coalesced. See
        MW::scheduleIconRangeSettle -- it is what replaced the nested event loop that
        scrollToCurrentRowIfNotVisible used to open. */
    void scheduleIconRangeSettle(const QString &src);
    /*  After the proxy is REORDERED (a sort): the same rows, new positions. Re-centres
        the chunk and restarts the loader for what is now on screen. See the definition. */
    void resyncIconLoaderAfterReorder(const QString &src);
    /*  Start-up Library load, deferred until the window is exposed and the load
        cover has painted. See the definition. */
    void startLibraryWhenExposed(int attempt);
    /*  While the load cover is up the status bar repeats its message (one line). */
    void mirrorLoadMessageToStatus(const QString &message);
    void jump();
    void zoomToggle();
    // status functions
    // void updateStatus(bool keepBase = true, QString s = "", QString source = "");
    void clearStatus();
    void showPopUp(QString msg, int duration, bool isAutosize = false,
                   float opacity = 0.75, Qt::Alignment alignment = Qt::AlignHCenter);
    // caching status functions
    void setThreadRunStatusInactive();
    void setCacheStatusVisibility();
    void setCacheRunningLightsWidth();
    QString getImageCacheRunningTip(bool isAuto, quint64 maxMB);
    void updateMetadataThreadRunStatus(bool isRun, bool success = true);
    void updateImageCachingThreadRunStatus(bool isRun, bool showCacheLabel);
    void updateImageCacheStatus(int instruction, bool isAutoSize,
                                quint64 currMB, quint64 maxMB, int tFirst, int tLast,
                                QString source);
    // caching
    void folderChanged(bool aborted);
    /*  Push one row's edited values back to the catalog, after its sidecar has
        been written. See MW::updateCatalogForRow. */
    void updateCatalogForRow(int dmRow);
    /*  THE ONE COMPLETION STEP FOR A WINNOW WRITE (Documentation 4.4.17): Winnow has
        just written fPath's sidecar or the file itself (ratings, keywords, Develop,
        rotation, versions). Commit the row with the file's and the sidecar's new
        stamps, so ScrollVerify does not take our own write for an outside edit. */
    void restampCatalogAfterOwnWrite(const QString &fPath);

    /*  EVERYTHING THE LOAD CAN FINISH WITHOUT AN ICON -- the filter build, the sort and
        filter controls, the column widths, the catalog commit. Split out of
        folderChangeCompleted so a hydrated catalog scope, whose metadata is complete the
        moment the fill ends, does not wait on the icon pass to reach any of it. Runs at
        most once per load; see the guard. */
    /*  Fill the icon chunk from the thumbnail index in bulk, before the Reader is asked
        for any of it. See the definition for why the per-row path cannot do this. */
    void prefetchIconsFromIndex(QString src);
    void metadataComplete(QString src);
    void folderChangeCompleted();
    void buildFiltersWhenModelReady(int forInstance, int attempt = 0);
    void onMemoryOverrun(quint64 footprintMB, quint64 capMB);
    void updateChange(int sfRow, bool isCurrent = true, QString src = "");

    /*  loadMoved: when the chunk moves, restart the loader there. Pass false only when
        the caller restarts it itself straight after (the *HasScrolled handlers). */
    void updateIconRange(QString src = "", bool loadMoved = true);
    void reloadIconChunk();             // re-dispatch MetaRead after a JIT chunk resize
    /* An image's develop edits were flushed: refresh its grid thumbnail from the new
       cached preview, or forget it so the loader re-reads the camera thumb. */
    void devPreviewUpdated(const QString &fPath, const QImage &thumb);
    /* Cached screen-res develop preview for the loupe placeholder, or null on a miss. */
    QImage devPreview(const QString &fPath);
    /* devPreviewKey of the recipe currently in force for fPath (empty when unedited).
       Captured when a develop render is launched and compared when its frame is about to
       be cached as a preview -- see developFrameRecipe. */
    QByteArray developRecipeKey(const QString &fPath);
    /* The retained develop frame of fPath (full-res settle render, else the proxy) when
       it is exactly what Browse would show for it (its devPreview), else null. Seeds the
       image cache on leaving Develop. */
    QImage developFrameForBrowse(const QString &fPath);
    /* Leaving Develop with the crop tool open: wait (user input excluded) for the
       committed crop's proxy render, so Browse has a cropped frame to show. */
    void waitForDevelopFrame(const QString &fPath, int timeoutMs);
    /* adoptSpotSources, then re-key the retained frames to the adopted recipe. */
    void adoptDevelopSpotSources(const QString &fPath);
    void thumbHasScrolled();
    void gridHasScrolled();
    void tableHasScrolled();
    void loadEntireMetadataCache(QString source);
    void updateAllFilters();
    void addNewBookmarkFromContextMenu();
    void reportMetadata();
    void checkDirState(const QString &dirPath);
    void bookmarkClicked(QTreeWidgetItem *item, int col);
    void setRatingBadgeVisibility();
    void setIconNumberVisibility();
    void setShootingInfoVisibility();
    void revealInfoOverlayOnce();
//    void selectTokenString();
    void changeInfoOverlay();
//    void toggleThumbWrap();
    void setIngested();
//    QStringList getSelectionOrPicks();
    void togglePick();
    void togglePickMouseOverItem(QModelIndex idx);
    void togglePickUnlessRejected();
    void clearPicks();
    void rejectUnpickedClearPicks();
    void loadSavedPicks();
    void restoreSavedPicks();
    /* Edit > Undo for pick edits (Main/pick.cpp); replaced the pick history stack. */
    void recordPickUndo(const QString &what, const PathValues &before,
                        const PathValues &after);
    void applyPickStates(const PathValues &statusByPath);
    /* Rating or color label per image, + filters; shared by the edit and its undo. */
    bool applyClassification(int column, const PathValues &values, const QString &src);
    /* A Metadata panel text field ("Title*" ...) per file: Edit > Undo of InfoView. */
    void applyInfoField(const QString &field, const PathValues &values);
    /* Keywords: one image's write (shared by edit and undo), and undo's restore. */
    bool writeKeywordRow(int dmRow, const QString &fPath, const QStringList &subject,
                         const QStringList &hierarchical, const QString &src);
    void applyKeywordLists(const PathValues &lists);
    void applyDuplicateOk(const PathValues &okByPath);
    /* Geotag (Main/mwgeotag.cpp): undo state, its restore, and the shared refresh. */
    QVariant geotagState(const QString &file) const;
    void applyGeotag(const PathValues &states);
    void refreshAfterGeotag(const QString &src);
    /* Edit > Undo / Redo (Cmd+Z / Cmd+Shift+Z). Routed by mode: Develop steps the
       current image's History (a painting Brush/Object mask takes back a stroke
       first); Preview uses the app-wide undoManager. See Undo/undomanager.h. */
    void undoEdit();
    void redoEdit();
    void refreshUndoActions();
    void updateClassification();
    void refreshFolders();
    void setFontSize(int fontPixelSize);
    void setTextShade(int shade);
    void setBackgroundShade(int shade);
    void setInfoFontSize();
    void setClassificationBadgeImageDiam(int d);
    void setClassificationBadgeSizeFactor(int d);
    void setIconNumberSize(int d);
    void setPrefPage(int page);
    void setDisplayResolution();
    void getDisplayProfile();
    void refreshDisplayColor();
    void updateDisplayResolution();
    void setCombineRawJpg();
    void nextSlide();
    void slideShowSyncFolders();
    void slideShowClearRandomAhead();
    void slideShowTick();
    void slideShowWaitCheck();
    bool slideShowRunning() const;
    QString slideShowNextKey();
    bool slideShowNextReady();
    int slideShowScreenLongEdge() const;
    bool slideShowWantsDevPreview(const QString &key, int screenLong);
    void slideShowFillRandomAhead();
    void slideShowPrefetch(const QString &key);
    void slideShowDevPreviewBuilt(const QString &fPath);
    void slideShowBuildAhead();
    void prevRandomSlide();
    void refreshAfterImageCacheSizeChange();
    void selectAllThumbs();
    void removeBookmark();
    void refreshBookmarks();
    void rotateLeft();
    void rotateRight();
    void showHiddenFiles();
    void thumbsEnlarge();
    void thumbsShrink();
//    void setDockFitThumbs();

    void runExternalApp();
    void cleanupSender();
    void externalAppError(QProcess::ProcessError);

    void addIngestHistoryFolder(QString fPath);
    void ingestFinished();

    void setIgnoreAddThumbnailsDlg(bool ignore);
    void setBackupModifiedFiles(bool isBackup);

    void setCentralView();

    void setThumbDockVisibity();
    void setFolderDockVisibility();
    void setFavDockVisibility();
    void setFilterDockVisibility();
    void setCatalogDockVisibility();
    void setKeywordsDockVisibility();
    void setCollectionsDockVisibility();
    void setModuleDockVisibility();
    void setMetadataDockVisibility();
    void setEmbelDockVisibility();
    void setDevelopDockVisibility();
    void setHistoryDockVisibility();
    void setMetadataDockFixedSize();    // rgh finish or remove

    void focusOnDock(DockWidget *dockWidget);
    void closeThumbDock();
    void closeEmbelDock();
    void closeDevelopDock();
    void closeHistoryDock();
    bool dockIsBehindTab(QDockWidget *dock);
    /* The History dock title bar's second row: the current image's exposure, "f/8,
       1/50 sec, ISO 800". row -1 (or no image) blanks it. */
    void updateExposureSubtitle(int row);
    void closeFolderDock();
    void closeFavDock();
    void closeFilterDock();
    void closeCatalogDock();
    void closeKeywordsDock();
    void closeMetadataDock();
    void showThumbDock();
    void showEmbelDock();
    void showDevelopDock();
    void showHistoryDock();
    void showPresetsDock();
    void showFolderDock();
    void showFavDock();
    void showFilterDock();
    void showCatalogDock();
    void showKeywordsDock();
    /*  THE ONE PLACE G::scope CHANGES. Every entry point -- the Source panel's Folders |
        Library toggle, File > Open Library, and selecting a folder or a bookmark --
        routes here, and this pushes the result back to all of them so they cannot
        disagree. src is for the log only. */
    void setScope(G::Scope s, QString src = "");
    /*  Push the Library's count and folders into LibTree and Open Library's state.
        The folders are read off the GUI thread. */
    void updateLibraryTree();
    /*  The whole Library -- the toggle's Library button and File > Open Library. */
    void setCatalogScopeWhole(QString src = "");
    /*  The toggle's Folders button: back to the folder that was loaded before the
        Library was, or to an empty Folders view when there was none. */
    void showFoldersSource();
    /*  What a LibTree click asks for, applied to the Filters panel's Folders category --
        or, while the Library is still loading, remembered until its filters are built
        (applyPendingLibraryFolderFilter, on BuildFilters::finishedBuildFilters). */
    void applyLibraryFolderFilter(const QStringList &includes, const QStringList &excludes);
    /*  The same, with clearOthers: every other filter is cleared first, as Clear All
        does (a Bookmarks click). */
    void requestLibraryFolderFilter(const QStringList &includes, const QStringList &excludes,
                                    bool clearOthers);
    void applyPendingLibraryFolderFilter();
    /*  A folder opened while in the Library (Go to Folder, Open Folder, Recent Folders)
        FILTERS the Library to it and never switches to Folders. False, with the reason
        in a popup, when the Library holds nothing there. See MW::gotoFolder. */
    bool filterLibraryToFolder(const QString &path, bool recurse);
    /*  Recent Folders' aboutToShow: in the Library, grey the folders it holds nothing
        in, with the reason as the tooltip. */
    void updateRecentFoldersEnabled();
    /*  Mirror the Filters panel's folder filter into LibTree. Emits nothing. */
    void syncLibTreeFromFilters();
    /*  Put back the checks a folder add/remove saved, once the categories have been
        rebuilt for the new set, and re-apply them. */
    void restoreFiltersAfterFolderChange();
    /*  "Filter on..." in the Filters panel: offer the columns that have no category and
        add the one chosen as a session category. See Filters::addSessionCategory. */
    void filterOnColumn();
    void showMetadataDock();

    void setMenuBarVisibility();
    void setStatusBarVisibility();

    void reportWorkspaceState();
    void reportState(QString title);

    void openFolder();
    void gotoFolder();
    void openUsbFolder();
    void saveAsFile();
    void revealWinnets();
    void revealLogFile();
    void revealFile();
    void revealFileFromContext();
    void syncFiltersFolder();
    void createFolderFromContext();
    void addNetworkDrive();
    void removeNetworkDrive();
    void revealInFileBrowser(QString path);
    void openInFinder();
    void openInExplorer();
    void collapseAllFolders();
    void updateCollapseFoldersAction();
    void updatePickDependentActions(bool recomputeVisiblePick = true);
    /*  At close, while picks have not been ingested: keep them (they are saved) or clear
        them all. False = Cancel; clearPicks is set when the user chose to clear them. */
    bool okToCloseWithPicks(bool &clearPicks);
    // Reject unpicked, clear picks: confirm the counts first. False = Cancel.
    void warnHiddenPicks(int hiddenPicks);
    bool okToRejectUnpicked(int toReject, int toUnpick);
    bool ownsShortcut(const QKeySequence &seq);
    QAction *disabledActionForShortcut(const QKeySequence &seq);
    QString actionDisabledReason(QAction *a);

    void newWorkspace();
    QString fixDupWorkspaceName(QString name);

    void help();
    void helpShortcuts();
    void styleShortcutsWindow(QScrollArea *w);  // (re)apply font scaling + fit columns
    void helpWelcome();

private:
    QHash<QString, int> maskFrameMoves;     // times each photo's pixels moved (segmenterKey)
//    QApplication *app;

    /* ---- Sync Browse/Develop (Window > Workspace) -----------------------------------
       Browse and Develop give the left and right dock areas the WIDER of their two
       layouts' widths and the filmstrip the TALLER (the larger thumbnail size), so the
       loupe keeps its size and place across E > D > E.  Plain methods, not slots.  See
       MW::ApplyBrowseDevelopSync. */
    void ApplyBrowseDevelopSync(const WorkspaceData &w, bool sync);
    void SetSideWidth(Qt::DockWidgetArea area, int width);
    void SetFilmstripThumbSize(int width, int height);
    void FitFilmstrip();
    /* Filmstrip fit guard: a top/bottom strip shorter than one thumbnail cell is refit
       on the next event-loop turn, a bounded number of times.  See
       MW::QueueFilmstripFitCheck. */
    void QueueFilmstripFitCheck();
    void CheckFilmstripFit();
    bool filmstripFitCheckQueued = false;
    int filmstripFitRetries = 0;
    /* The layout workflow wf opens with now (user ?? Winnow default), or nullptr for
       the built-in layout, which has no state blob to read. */
    const WorkspaceData *ResolvedWorkflowLayout(int wf) const;

    /* ---- Export helpers ------------------------------------------------------------
       Plain methods, deliberately NOT slots: moc cannot parse a std::function parameter
       (it reads "void(bool, const QImage&)" as a return type) and silently emits a broken
       signature for the whole class.

       prepareExport flushes pending develop edits to the sidecars, builds the selection
       and lazily creates the exporter + preset store; it returns false when there is
       nothing to export. The two *PixelSource methods are the ImageExporter::PixelSource
       implementations -- develop renders the full stored recipe (staged across the GUI
       thread and developRenderPool, like renderDevelopFullResAsync, so a batch never
       freezes the UI), preview hands over the plain browse decode. onExportFinished is
       the shared completion for every export entry point. */
    bool prepareExport(QStringList &targets);
    /* mSnap / degreesSnap: a caller that captured the image's metadata and EXIF rotation
       up front (the focus stacker, whose renders run while the user may have left the
       folder) passes them here so the render does not read the live DataModel. Null / -1
       reads the model as the exporter always has. */
    void developPixelSource(const QString &fPath, bool want16Bit,
                            OutputTransform::Space space,
                            std::function<void(bool, const QImage &)> done,
                            const ImageMetadata *mSnap = nullptr, int degreesSnap = -1,
                            bool requireSensor = false, int maxEdge = 0,
                            bool reportTime = false,
                            std::shared_ptr<std::atomic<bool>> cancel = {});
    /* ...from a recipe other than fPath's stored one, and cut out to a mask. */
    void developRecipePixels(const QString &fPath,
                             const DevelopProperties::StackRenderJob &mj,
                             std::shared_ptr<const DevelopProperties::StackRenderJob::Scope>
                                 cut,
                             bool want16Bit, OutputTransform::Space space,
                             std::function<void(bool, const QImage &)> done,
                             const ImageMetadata *mSnap = nullptr, int degreesSnap = -1,
                             bool requireSensor = false, int maxEdge = 0,
                             bool reportTime = false,
                             std::shared_ptr<std::atomic<bool>> cancel = {});
    /* developPixelSource's pieces, shared with the preset Auto-settings batch:
       developWantsSensor decides (GUI thread) whether the render starts from the sensor
       decode; developBaseFor fetches or decodes that base (WORKER thread). cancel (an
       autoDevPreviews step) aborts the decode at its next tile and returns false. */
    bool developWantsSensor(const ImageMetadata &m, bool requireSensor) const;
    bool developBaseFor(const QString &fPath, ImageMetadata &m,
                        const RawRender::Choice &render, bool sensorRaw,
                        bool requireSensor, std::shared_ptr<const WorkingImage> &work,
                        bool &decodedHere, const std::atomic<bool> *cancel = nullptr);
    /* DevelopProperties' AutoSolver: decode + solve one image of a preset's Auto
       settings off the GUI thread (see developproperties.h). */
    void developPresetAutoSolve(const QString &fPath, const EditParams &base, bool wb,
                                bool tone, DevelopProperties::AutoSolveDone done);
    /* DECODE REUSE (see developPresetAutoSolve): the batch image whose decoded base is
       being held in WorkingImageCache for its devPreview render, the next solve held
       back until that render is done, and a generation for the safety timeout. */
    /* STARTUP FOCUS state (see focusStartupView). Data, so it lives here and not beside
       the slot: a data member under "slots:" is an AUTOMOC parse error. */
    bool startupViewFocusArmed = true;
    bool startupAppActivated = false;
    /* HELD THUMBNAILS. A multi-image edit target's flush has no preview to write, so its
       grid icon used to be CLEARED (the camera thumbnail reloaded) and then replaced by
       the developed one when the background build landed: every thumbnail changed twice,
       flashing back to the undeveloped look in between. When a build follows, the old
       icon is now HELD until the new one replaces it (devPreviewUpdated). A held path
       is still cleared the old way if its build will not come: dropped before or by the
       cache-check hop, finished without a store, or the run ended
       (releaseHeldDevelopIcons). devPreviewHopPaths = sync candidates in that hop. */
    QSet<QString> devPreviewIconHeld;
    QSet<QString> devPreviewHopPaths;
    void clearDevelopIconNow(const QString &fPath);
    /* An unedited raw's default render was stored: show it in the thumbnail too, as the
       loupe does. No-op for an edited image, a non-raw, or a row with no icon loaded. */
    void syncDefaultRenderThumb(const QString &fPath);
    void releaseHeldDevelopIcons();
    QString presetAutoThumbPath;
    /* Between a solve's result landing and the hold starting: the image whose flush may
       ask for its devPreview (buildDevPreviews sets Requested), and whether that request
       is still in the builder's cache-check hop (startDevPreviewBuild clears Hop). */
    QString presetAutoThumbCandidate;
    bool presetAutoThumbRequested = false;
    bool presetAutoThumbHop = false;
    std::function<void()> presetAutoDeferred;
    quint64 presetAutoThumbGen = 0;
    void releasePresetAutoThumb();
    /* The long edge an Auto batch image's devPreview is RENDERED at, when the size
       preference is larger (DevPreviewCache "REDUCED"): the full-resolution render and
       its JPEG were ~0.9 s of every ~2.2 s image on a 50 MP raw. Upgraded to full size
       when the image is viewed in Develop or a build runs. */
    static constexpr int kAutoBatchPreviewEdge = 2560;
    void setEmbelPixelSource(EmbelExport *embelExport, const QStringList &paths);
    EmbelExport *beginEmbelExport();
    void endEmbelExport();
    void setEmbelExportLock(bool locked);
    /* EMBELLISH IN THE EXPORT ENGINE. runExport is every ImageExporter entry point: it
       runs ExportPresets::effective(settings), and with an Embellish template it wraps
       the source in embellishedPixelSource, which composes each image (EmbelCompose, on
       the GUI thread) with that template made current. The template current before the
       first embellished batch is restored, and the editor unlocked, by
       endEmbellishExport once the exporter is idle with nothing queued. cropAspect (the
       Develop export's crop ratios) is dropped for an embellished run: the composed
       picture is not the crop. */
    void runExport(const QStringList &targets, const ExportSettings &settings,
                   ImageExporter::PixelSource source,
                   ImageExporter::CropAspectSource cropAspect = {});
    ImageExporter::CropAspectSource developCropAspectSource();
    ImageExporter::PixelSource embellishedPixelSource(ImageExporter::PixelSource inner,
                                                      const QString &templateName);
    void endEmbellishExport();
    void previewPixelSource(const QString &fPath,
                            std::function<void(bool, const QImage &)> done);
    /* The Develop export's source (dialog and Export with Preset): the develop render,
       or a raw's embedded preview when the active settings ask for CameraPreview. */
    void developExportPixelSource(const QString &fPath,
                                  std::function<void(bool, const QImage &)> done);
    /* The Developed export served from the image's devPreview when that picture can
       honestly be the export (sRGB, 8-bit, big enough, no quality claim it cannot meet).
       False = not eligible, render instead; true = it has taken the image. */
    bool exportFromDevPreview(const QString &fPath, const ExportSettings &es,
                              std::function<void(bool, const QImage &)> done);
    /* The status-bar "Export" row: ImageExporter::stage drives it; endExportProgress
       clears it once the catalog / folder update after the batch is done. */
    void onExportStage(int index, int total, ImageExporter::Stage stage,
                       const QString &fPath);
    void endExportProgress();
    void onExportFinished(const ImageExporter::Result &result);
    void showExportFolder(const ImageExporter::Result &result);
    /*  The second half of showExportFolder: once the folder is on screen and nothing is
        still moving the views, select the first exported image and scroll to it. */
    struct ExportReveal {
        QString image;                      // path of the first image exported
        QString folder;
        QString note;                       // shown when done (several folders written)
        G::Scope scope = G::Scope::Folders;
        bool folderFilterAsked = false;     // Library: the folder filter has been asked for
        bool popupUp = false;               // "Opening ..." is showing
        int checksLeft = 0;                 // > 0: selected, confirming it stays on screen
        QElapsedTimer waited;
    } exportReveal;
    QTimer *exportRevealTimer = nullptr;
    void startExportReveal(const ExportReveal &reveal);
    void stepExportReveal();
    void endExportReveal(const QString &failure = QString());
    /* catalogCreatedFilesThenRefreshLibrary with a completion, run on the GUI thread
       after the Library re-query (a plain method: the slot cannot take a std::function). */
    void catalogCreatedFilesThen(std::function<void()> after);

    QMenuBar *thumbsMenuBar;
    QMenu *fileMenu;
    QMenu *openWithMenu;
    QMenu *recentFoldersMenu;
    QMenu *ingestMenu;
    QMenu *ingestHistoryFoldersMenu;
    QMenu *editMenu;
    QMenu *ratingsMenu;
    QMenu *labelsMenu;
    QMenu *goMenu;
        QMenu *goExtendSelectionMenu;
        QMenu *goScrollMenu;
    QMenu *filterMenu;
    QMenu *sortMenu;

    QMenu *utilMenu;
    QMenu *utilKeywordsMenu;        // Tools > Keywords: the Keyword list's commands
        QMenu *developMenu;
        QMenu *embelMenu;
            QMenu *embelExportMenu;
            QMenu *embelExportOverrideMenu;
        QMenu *focusStackMenu;
    QMenu *viewMenu;
       QMenu *zoomSubMenu;
       QMenu *viewThumbsMenu;
       QMenu *slideShowMenu = nullptr;
       QMenu *slideShowIntervalMenu = nullptr;
    QMenu *windowMenu;
        QMenu *workspaceMenu;
    QMenu *helpMenu;
        QMenu *helpTopicsMenu = nullptr;   // one submenu per general-help Contents group
        QMenu *logMenu;
        QMenu *helpDiagnosticsMenu;
            QMenu *testMenu;
                QMenu *developerTestMenu = nullptr;
                QAction *developerTestMenuAction = nullptr;

    QMenu *viewSubMenu;
    QMenu *imageFileSubMenu;
    QMenu *MirroringSubMenu;
    QMenu *transformSubMenu;

    QList<QAction *> *mainContextActions;

    // File menu
    QAction *openAction;
    QAction *refreshCurrentAction;
    QAction *openUsbAction;
    QAction *revealFileAction;
    QAction *saveAsFileAction;
    QAction *exportDevelopedAction;     // Cmd/Ctrl+Shift+E: File, Develop + thumb context menus
    QAction *revealFileActionFromContext;
    QAction *createFolderFromContextAction;
    QAction *addNetworkDriveAction;
    QAction *removeNetworkDriveAction;
    QString contextNetDrive;            // the network drive right-clicked in Folders
    QAction *copyFolderPathFromContextAction;
    QAction *copyImagePathFromContextAction;
    QAction *openWithMenuAction;
        QAction *manageAppAction;
        QList<QAction *> appActions;
    QAction *recentFoldersAction;
        QList<QAction *> recentFolderActions;
    QAction *ingestHistoryFoldersAction;
        QList<QAction *> ingestHistoryFolderActions;
    // QAction *subFoldersAction;
    QAction *collapseFoldersAction = nullptr;
    QAction *addBookmarkActionFromContext;
    QAction *removeBookmarkAction;
    QAction *refreshBookmarkAction;
    QAction *ingestAction;
    QAction *ejectActionFromContextMenu;
    QAction *eraseUsbAction;
    QAction *eraseUsbActionFromContextMenu;
    QAction *combineRawJpgAction;
    QAction *showAllVersionsAction = nullptr;
    QMenu *versionsMenu = nullptr;
    QAction *versionsGroupAct = nullptr;
    /*  STACKS (Main/mwstacks.cpp, storage Metadata/stacks.h): Edit > Stack, shared with
        the thumbnail context menu (the same QMenu, like Versions). Enabled, or greyed
        with the reason, by syncStackMenu as it opens. */
    QMenu *stackMenu = nullptr;
    QAction *stackGroupAct = nullptr;
    QAction *groupIntoStackAction = nullptr;
    QAction *removeFromStackAction = nullptr;
    QAction *unstackAction = nullptr;
    QAction *expandStackAction = nullptr;
    QAction *collapseStackAction = nullptr;
    /*  The stacks badge's flyout (showStackBadgeMenu): Expand, Collapse, Remove from
        Stack, Unstack -- the same actions as Edit > Stack. */
    QMenu *stackBadgeMenu = nullptr;
    QAction *newVersionAction;
    QAction *renameVersionAction;
    QAction *deleteVersionAction;
    QAction *setVersionAsMasterAction;
    /*  Open or close the current image's version group; on the versions badge's flyout
        (showVersionBadgeMenu) with New, Rename and Set as Master, and in Edit >
        Versions. */
    QAction *expandVersionsAction = nullptr;
    QAction *collapseVersionsAction = nullptr;
    QMenu *versionBadgeMenu = nullptr;
    QAction *refreshFoldersAction;
    /*  The catalog's two entry points, in the File menu. The Filter dock used to carry
        both -- a Folders|Catalog toggle and a "Manage..." button under its footer -- but
        picking a set to browse and choosing which folders are indexed are both File
        commands, not search-panel furniture. */
    QAction *openCatalogAction = nullptr;
    QAction *manageCatalogAction = nullptr;
    QAction *renameAction;
    QAction *showImageCountAction;
    QAction *runDropletAction;
    QAction *reportMetadataAction;
    QAction *findDuplicatesAction;
    QAction *tidyKeywordsAction;
    QAction *buildKeywordVocabAction;
    QAction *importLightroomKeywordsAction;
    QAction *exportKeywordsAction;
    QAction *helpKeywordListAction;
    QAction *mediaReadSpeedAction;
    QAction *reportHueCountAction;
    QAction *meanStackAction;
    QAction *focusStackAction;
    /* Thumbnail right-click Merge > Focus Stack: runs the stack directly (the Tools >
       Merge > Focus Stack submenu keeps Run and Copy winnet path). */
    QAction *focusStackContextAction;
    QAction *scanSelectionAction = nullptr;   // thumbnail right-click, see MW::scanSelection
    /* Tools > Merge (ImageMerge/): HDR is built; Panorama and HDR Panorama are
       listed, disabled with the reason, until they are. */
    QAction *hdrMergeAction;
    QAction *panoMergeAction;
    QAction *hdrPanoMergeAction;
    QAction *copyFocusStackWinnetPathAction;
    QAction *exitAction;

    // Open with menu in File menu

    // Edit menu
    QAction *undoAction = nullptr;
    QAction *redoAction = nullptr;
    QAction *selectAllAction;
    QAction *invertSelectionAction;
    QAction *copyFilesAction;
    QAction *copyImageAction;
    QAction *deleteImagesAction;
    QAction *deleteRejectedAction;      // shortcut Ctrl/Cmd + Delete or Backspace
    QAction *deleteActiveFolderAction;
    QAction *deleteBookmarkFolderAction;
    QAction *deleteFSTreeFolderAction;
    QAction *shareFilesAction;
    QAction *rejectAction;
    QAction *pickAction;                // shortcut "`" or "P"
    QAction *pickMouseOverAction;       // shortcut mouse forward/back buttons
    QAction *clearPicksAction;
    QAction *rejectUnpickedClearPicksAction;
    QAction *pickUnlessRejectedAction;
    QAction *filterPickAction;
    QAction *rotateLeftAction;
    QAction *rotateRightAction;
    QAction *prefAction;
    QAction *prefInfoAction;
    QAction *oldPrefAction;

    // Go Menu
    QAction *keyRightAction;
    QAction *keyLeftAction;
    QAction *keyUpAction;
    QAction *keyDownAction;
    QAction *keyPageUpAction;
    QAction *keyPageDownAction;
    QAction *keyHomeAction;
    QAction *keyEndAction;

    QAction *keyRightAddToSelectionAction;
    QAction *keyLeftAddToSelectionAction;
    QAction *keyUpAddToSelectionAction;
    QAction *keyDownAddToSelectionAction;
    QAction *keyPageUpAddToSelectionAction;
    QAction *keyPageDownAddToSelectionAction;
    QAction *keyHomeAddToSelectionAction;
    QAction *keyEndAddToSelectionAction;

    QAction *jumpAction;                    // shortcut "="
    QAction *gotoFolderAction;              // shortcut "Ctrl+Shift+G"

    QAction *keyScrollLeftAction;
    QAction *keyScrollRightAction;
    QAction *keyScrollDownAction;
    QAction *keyScrollUpAction;
    QAction *keyScrollPageDownAction;
    QAction *keyScrollPageUpAction;
    QAction *keyScrollHomeAction;
    QAction *keyScrollEndAction;
    QAction *keyScrollCurrentAction;
    QAction *syncFiltersFolderAction = nullptr;     // Library only: updateLibraryOnlyActions

    QAction *nextPickAction;
    QAction *prevPickAction;
    QAction *tokenTemplateEditorAction;
    QAction *rate0Action;
    QAction *rate1Action;
    QAction *rate2Action;
    QAction *rate3Action;
    QAction *rate4Action;
    QAction *rate5Action;
    QAction *label0Action;
    QAction *label1Action;
    QAction *label2Action;
    QAction *label3Action;
    QAction *label4Action;
    QAction *label5Action;

    // Filters

    QAction *filterSoloAction;
    QAction *filterGroupsAction = nullptr;
    QAction *filterUpdateAction;
    QAction *clearAllFiltersAction = nullptr;   // made in createActions, after the docks
    QAction *expandAllFiltersAction;
    QAction *collapseAllFiltersAction;
    QAction *expandCheckedFiltersAction;
    QAction *filterSearchAction;
    QAction *filterRating1Action;
    QAction *filterRating2Action;
    QAction *filterRating3Action;
    QAction *filterRating4Action;
    QAction *filterRating5Action;
    QAction *filterRedAction;
    QAction *filterYellowAction;
    QAction *filterGreenAction;
    QAction *filterBlueAction;
    QAction *filterPurpleAction;
    QAction *filterInvertAction;
    QAction *filterLastDayAction;

    // Sort Menu
    QActionGroup *sortGroupAction;
    QAction *sortFileNameAction;
    QAction *sortPickAction;
    QAction *sortLabelAction;
    QAction *sortRatingAction;
    QAction *sortFileTypeAction;
    QAction *sortFileSizeAction;
    QAction *sortCreateAction;
    QAction *sortModifyAction;
    QAction *sortCreatorAction;
    QAction *sortMegaPixelsAction;
    QAction *sortDimensionsAction;
    QAction *sortApertureAction;
    QAction *sortShutterSpeedAction;
    QAction *sortISOAction;
    QAction *sortModelAction;
    QAction *sortLensAction;
    QAction *sortFocalLengthAction;
    QAction *sortTitleAction;

    // Develop
    QAction *operationModeAction;   // D shortcut: enter Develop mode
    /* Which picture is shown outside Develop. Two controls, two scopes: Y (Show Edits)
       switches EVERY image between Developed and Original; "\" compares the CURRENT
       image only, on the loupe, and is never persisted. */
    QAction *togglePreviewSourceAction = nullptr;   // Y: Show Edits (all images)
    QAction *browseCompareAction = nullptr;         // "\": compare the current image
    QAction *toggleCameraPreviewAction = nullptr;   // Opt+"\": camera preview / developed
    QAction *buildDevPreviewsAction = nullptr;
    QAction *buildEditedDevPreviewsAction = nullptr;
    QAction *buildFilteredEditedDevPreviewsAction = nullptr;   // thumbView context menu
    QAction *clearDevPreviewCacheAction = nullptr;

    /* Develop mode local shortcuts (see loadDevelopShortcuts).  These actions carry NO
       QKeySequence -- their keys live in developShortcuts and are dispatched by
       developShortcutIntercept, so S/Q can also stay bound to Slideshow/Ingest
       globally. */
    QAction *developNewScopeAction;     // M
    QAction *developPasteLayerAction;   // Cmd+V in Develop (mwlayers.cpp)
    QAction *developMoveLayerAction;    // Cmd+T
    QAction *developEraseLayerAction;   // Shift+E
    QAction *developCleanEdgeAction;
    QAction *developPaintLayerAction;   // Shift+B
    QAction *developTextLayerAction;    // Shift+T
    QAction *developShapeLayerAction;   // Shift+U
    QAction *developMoveToLayerAction;  // the text or shape in hand, to a layer of its own
    QAction *developMergeLayerAction;
    QAction *developCopyToLayerAction = nullptr;    // Cmd+J
    QAction *developCopyPixelsAction = nullptr;     // Cmd+C, a Lasso or Marquee open
    QAction *developBakeLayersAction = nullptr;
    QAction *developAddToMaskAction;      // Opt+M
    QAction *developLassoAction = nullptr;      // L
    QAction *developMarqueeAction = nullptr;    // Shift+L
    QAction *developSpotAction;         // Q (Replace tool)
    QAction *developSoftProofAction = nullptr;    // S (global: Slideshow)
    QAction *developAutoToneAction = nullptr;     // Cmd+U
    QAction *developHidePinsAction = nullptr;     // H
    QAction *developWbSamplerAction = nullptr;    // W (Transform owns W while it is up)
    QAction *developBeforeAfterAction = nullptr;  // "\" (global: Original / Developed)
    QAction *developSavePresetAction = nullptr;   // Cmd+Shift+N (real, mode-gated)
    QAction *developCopySettingsAction = nullptr;  // Cmd+Shift+C (global: Copy Image)
    QAction *developPasteSettingsAction = nullptr; // Cmd+Shift+V
    QAction *developLastGlobalAction = nullptr;    // Cmd+Opt+V; mode + source gated
    QAction *developLastWholeAction = nullptr;     // no key; mode + source gated
    /* Title-bar toggle buttons that carry the blue "active" border while their panel /
       tool is on (kept in sync from the toggle handlers). */
    BarBtn *developTransformBtn = nullptr;
    BarBtn *developReplaceBtn = nullptr;
    BarBtn *developAnnotationBtn = nullptr;    // a menu: Paint, Text and the shapes
    BarBtn *developSamplerBtn = nullptr;   // color sampler (pipette)
    BarBtn *developClipBtn = nullptr;      // Clipping overlay (J), Scopes header
    BarBtn *developPeakBtn = nullptr;      // Focus peaking (Shift+J)
    BarBtn *developProofBtn = nullptr;     // Soft proof (S)
    enum class DevelopViewToggle { Clip, Peak, Proof };
    static QIcon developViewToggleIcon(DevelopViewToggle which, bool on);
    ScreenSampler *screenSampler = nullptr;
    QAction *colorSamplerAction = nullptr;
    ColorSamples *colorSamples = nullptr;
    SampleDetails *sampleDetails = nullptr;     // made when first opened
    bool sampleDetailsWanted = false;           // open, whenever Develop is
    bool colorSamplerOn = false;
    int samplesMaskTool = -1;              // the mask on the photo, -1 = none
    QString samplesPath;                   // the FILE whose points are in colorSamples
    void createColorSamples();
    void connectColorSampler();
    void setColorSampler(bool on);
    bool colorSamplerActive() const;
    QString colorSamplerBlocked() const;                    // why not now; empty = it can
    /* kind: ColorSamples::Kind. What waits for a color gets it; false = nothing does. */
    QString sampleWaitedFor(bool *needsPoint = nullptr) const;
    bool giveSample(int kind, int id);
    void showSampleWaiting();
    void openSampleDetails();
    void addSampleUses(QMenu *menu);                        // these: for the lit sample
    void addSampleCopies(QMenu *menu);
    void keepSample();
    void deleteSample();
    void clearAllSamples();
    void showSamplesMoreMenu(QPoint at);
    void rereadSamples();
    void loadSamples(const QString &fPath);
    void flushSamples();
    void rotateSamples(const QString &file, int degrees);
    BarBtn *developMaskTintBtn = nullptr;  // mask overlay tint on/off (O)
    BarBtn *developPresetBtn = nullptr;    // shows the Recipes panel's Presets section
    /* Scopes-strip layout = a ScopesView::ScopeLayout, or this sentinel for hidden. */
    static constexpr int kDevelopScopesHidden = -1;
    /* Scopes strip choice: one exclusive checkable action per state (layout x right-hand
       scope). They fill the Develop menu's Scopes submenu, the strip header's menu and
       every scope's right-click menu (no shortcut). Order = menu order. */
    enum DevelopScopesItem {
        ScopesHistOnly,
        ScopesVectOnly, ScopesWaveOnly, ScopesParadeOnly,
        ScopesBothVect, ScopesBothWave, ScopesBothParade,
        ScopesHide,
        ScopesItemCount
    };
    QActionGroup *developScopesGroup = nullptr;
    QAction *developScopesActions[ScopesItemCount] = {};
    QAction *developClipOverlayAction = nullptr;    // Develop > Show Clipping (J)
    QAction *developPeakOverlayAction = nullptr;    // Develop > Focus Peaking (Shift+J)
    // developTransformAction (R) and toggleMaskOverlayAction (O) live with the docks

    // Embellish
    QAction *embelNewTemplateAction;
    QAction *embelExportAction;
    QAction *embelSaveTemplateAction;
    QAction *embelReadTemplateAction;
    QAction *embelManageTilesAction;
    QAction *embelManageGraphicsAction;
    QAction *embelRevealWinnetsAction;
    QActionGroup *embelExportGroupAction;
    QList<QAction *> embelTemplatesActions;

    // View Menu
    QActionGroup *centralGroupAction;
    QAction *asGridAction;
    QAction *asTableAction;
    QAction *asLoupeAction;
    QAction *asCompareAction;
    QAction *slideShowAction;
    QAction *slideShowNextAction = nullptr;
    QAction *slideShowPrevRandomAction = nullptr;
    QAction *slideShowPauseAction = nullptr;
    QAction *slideShowWrapAction = nullptr;
    QAction *slideShowRandomAction = nullptr;
    QAction *slideShowKeysAction = nullptr;
    QActionGroup *slideShowIntervalGroup = nullptr;
    QList<QAction *> slideShowIntervalActions;
    QAction *randomImageAction; // req'd by slideshow
    QAction *fullScreenAction;
    QAction *escapeFullScreenAction;
    QAction *ratingBadgeVisibleAction;
    QAction *iconNumberVisibleAction;
    QAction *infoVisibleAction;
    QAction *infoSelectAction;
    QActionGroup *iconGroupAction;
    QAction *zoomToAction;
    QAction *zoomInAction;
    QAction *zoomOutAction;
    QAction *zoomToggleAction;
    QAction *limitFit100PctAction = nullptr;
    QActionGroup *zoomGroupAction;
    QAction *panFocusToggleAction;
    QAction *addToTargetCollectionAction = nullptr;
    /* Edit menu and thumbnail context menu: see removeSelectionFromShownCollections. */
    QAction *removeFromCollectionAction = nullptr;
    /* Library duplicates: okay (or un-okay) the selected ones. See mwduplicates.cpp. */
    QAction *duplicateOkAction = nullptr;
    /* A duplicate and its twins, as a filter (showDuplicateTwins). */
    QAction *showDuplicateTwinsAction = nullptr;
    /*  The thumbnail context menu's copies of the two: HIDDEN unless a selected image is
        a duplicate, where the Edit menu's are greyed with the reason. Copies because a
        hidden action's shortcut does not fire. */
    QAction *duplicateOkContextAction = nullptr;
    QAction *showDuplicateTwinsContextAction = nullptr;
    /* The current image's group, as the delegates have it (updateDuplicateTwins). */
    int duplicateTwinGroup = 0;
    /* Bursts (Main/mwbursts.cpp): select every frame of the selected images' bursts.
       The context copy is hidden unless a selected image is in one. */
    QAction *selectBurstAction = nullptr;
    QAction *selectBurstContextAction = nullptr;
    bool burstRefreshQueued = false;    // refreshBursts waiting out a filter build
    QMenu *targetCollectionMenu = nullptr;
    QAction *thumbsEnlargeAction;
    QAction *thumbsShrinkAction;
    QAction *regenerateThumbsAction;
    QAction *sortReverseAction;
    QAction *colorManageToggeAction;

    // Window Menu
    QAction *newWorkspaceAction;
    QAction *manageWorkspaceAction;
    QList<QAction *> workspaceActions;
    /*  The default workspaces (workflowLayoutOrder): Window > Workspace > Modify Default
        with Current Layout, Reset Default and (G::isRory only) Save as Winnow Default,
        one item per layout, indexed by WorkflowLayout.  Enabled state, visibility and
        tooltips are set by MW::syncWorkflowWorkspaceMenus.  updateCustomWorkspaceAction
        shows only while a custom workspace is in use. */
    QMenu *saveDefaultMenu = nullptr;
    QMenu *resetDefaultMenu = nullptr;
    QMenu *saveWinnowDefaultMenu = nullptr;
    QList<QAction *> saveDefaultActions;
    QList<QAction *> resetDefaultActions;
    QList<QAction *> saveWinnowDefaultActions;
    QAction *revertAllLayoutsAction = nullptr;
    QAction *updateCustomWorkspaceAction = nullptr;
    QAction *customWorkspacesSeparator = nullptr;      // above the title
    QAction *customWorkspacesTitleAction = nullptr;    // "Custom workspaces", disabled
    QAction *previousWorkspaceAction = nullptr;        // Opt/Alt+W, workspace history
    QAction *nextWorkspaceAction = nullptr;            // Shift+Opt/Alt+W
    QAction *keywordsWorkspaceAction = nullptr;     // "K"
    QAction *browseWorkflowAction = nullptr;        // Browse, in the view it was last in
    QAction *embellishWorkspaceAction = nullptr;    // no key yet
    QAction *slideShowWorkspaceAction = nullptr;    // layout + start; S = show only
    QAction *mapWorkspaceAction = nullptr;          // the Map module; no key yet
    QAction *resetLayoutAction = nullptr;           // reapply the workflow's layout
    QAction *syncBrowseDevelopAction = nullptr;     // same side widths in Browse/Develop
    /*  Window > Restore Previous Size and Position. One slot, not a stack: a move or
        resize that has settled (windowSettleTimer) makes the placement before it the
        previous one, so restoring it makes the current one previous and a second
        choice goes back. Session only. See MW::noteWindowPlacement. */
    WindowPlacement settledWindowPlacement;
    WindowPlacement previousWindowPlacement;
    QTimer *windowSettleTimer = nullptr;
    QAction *restorePreviousWindowAction = nullptr;
    QAction *resizeWindowExactAction = nullptr;
    QAction *showLibrarySourceAction = nullptr;     // Source = Library
    QAction *showFoldersSourceAction = nullptr;     // Source = Folders

    QAction *folderDockVisibleAction;
    QAction *favDockVisibleAction;
    QAction *filterDockVisibleAction;
    QAction *catalogDockVisibleAction;
    QAction *keywordsDockVisibleAction;
    QAction *collectionsDockVisibleAction = nullptr;
    QAction *queriesDockVisibleAction = nullptr;
    QAction *placesDockVisibleAction = nullptr;
    QAction *metadataDockVisibleAction;
    QAction *thumbDockVisibleAction;
    QAction *embelDockVisibleAction;
    QAction *developDockVisibleAction;
    QAction *historyDockVisibleAction = nullptr;   // Window > Recipes Panel
    QAction *moduleDockVisibleAction = nullptr;    // the top Module dock
    /* Mirrors the Recipes panel's Presets SECTION (no menu item, no key); persisted as
       the workspace field isPresetsDockVisible. */
    QAction *presetsDockVisibleAction = nullptr;
    /* F5-F8, as in Lightroom: hide/show every panel on one side of the window, exactly
       as clicking that side's ShowHideBar triangle does (MW::toggleDockArea). */
    QAction *toggleTopPanelsAction = nullptr;      // F5
    QAction *toggleBottomPanelsAction = nullptr;   // F6
    QAction *toggleLeftPanelsAction = nullptr;     // F7
    QAction *toggleRightPanelsAction = nullptr;    // F8
    QAction *developTransformAction;    // "R": toggle the Develop Transform (crop) panel
    QAction *toggleMaskOverlayAction;   // "O": hide/show the scope's mask overlay tint
//    QAction *windowTitleBarVisibleAction;
    QAction *menuBarVisibleAction;
    QAction *statusBarVisibleAction;

    QAction *metadataFixedSizeAction;

    // Workspace Menu

    // Help Menu
    QAction *checkForUpdateAction;
    QAction *whatsNewAction;
    QAction *manageModelsAction;
    QAction *auditKeywordsAction;
    QAction *aboutAction;
    QAction *helpAction;
    QAction *helpShortcutsAction;
    QAction *helpWelcomeAction;
    QAction *helpPerformanceTipsAction;
    QAction *helpFocusStackingTipsAction;
    QAction *helpPicturesAction = nullptr;  // Developed / Original / Camera explained
    QAction *helpCachingAction = nullptr;   // how thumbnails and previews are cached
    QAction *helpThumbnailSchematicAction = nullptr;  // Thumbnail Anatomy: badges, outlines
    QAction *helpFilmStripAction;  // to be removed, not used
    QAction *helpRevealLogFileAction;

    // Help Diagnostics Menu
    QAction *diagnosticsAllAction;
    QAction *diagnosticsCurrentAction;
    QAction *diagnosticsDevelopAction;
    QAction *diagnosticsMainAction;
    QAction *diagnosticsShortcutsAction;
    QAction *diagnosticsSelectionAction;
    QAction *diagnosticsWorkspacesAction;
    QAction *viewLogIssuesAction;
    QAction *viewSessionIssuesAction;
    // QAction *clearIssuesAction;
    QAction *viewLogAction;
    QAction *clearLogAction;
    QAction *mailLogAction;
    QAction *reportIssueAction;
    QAction *diagnosticsGridViewAction;
    QAction *diagnosticsFSTreeAction;
    QAction *diagnosticsThumbViewAction;
    QAction *diagnosticsImageViewAction;
    QAction *diagnosticsInfoViewAction;
    QAction *diagnosticsTableViewAction;
    QAction *diagnosticsCompareViewAction;
    QAction *diagnosticsMetadataAction;
    QAction *diagnosticsXMPAction;
    QAction *diagnosticsMetadataCacheAction;
    QAction *diagnosticsImageCacheAction;
    QAction *diagnosticsPipelineSyncAction;
    QAction *diagnosticsMemoryAction;
    QAction *diagnosticsColorsAction;
    QAction *diagnosticsDataModelAction;
    QAction *diagnosticsDataModelAllRowsAction;
    QAction *diagnosticsBlankRowsAction;
    QAction *diagnosticsEmbellishAction;
    QAction *diagnosticsFiltersAction;
    QAction *diagnosticsKeywordsAction;
    QAction *diagnosticsCatalogAction;
    QAction *diagnosticsFileTreeAction;
    QAction *diagnosticsBookmarksAction;
    QAction *diagnosticsPixmapAction;
    QAction *diagnosticsThumbAction;
    QAction *diagnosticsIngestAction;
    /*  Arms / disarms the ingest probe (Utilities/ingestprobe.h). Checkable, because
        the state matters: the probe records nothing until it is on, and a report read
        without it having been armed says so rather than showing zeros. */
    QAction *ingestProbeArmAction;
    QAction *diagnosticsPanelAction;
    /*  Arms / disarms the panel probe (Utilities/panelprobe.h). Checkable AND PERSISTED:
        the glitch it exists for -- panels that open narrow -- happens before the menu
        can be reached, so ticking it here arms the NEXT launch as well as this one. */
    QAction *panelProbeArmAction;
    QAction *diagnosticsZoomAction;

    // Testing Menu (under Help Diagnostics Menu)
    QAction *traverseFolderStressTestAction;
    QAction *bounceFoldersStressTestAction;

    // watch current folder in case it is deleted externally
    DirWatcher folderWatcher;
    QString lastFolderDeletedByWinnow = "";

    // Group actions
    QAction *fileGroupAct;
    QAction *ingestGroupAct;
    QAction *editGroupAct;
    QAction *goGroupAct;
    QAction *filterGroupAct;
    QAction *sortGroupAct;
    QAction *utilGroupAct;
    QAction *developGroupAct;
    QAction *embelGroupAct;
    QAction *focusStackGroupAct;
    QMenu *imageMergeMenu;
    QAction *imageMergeGroupAct;
    /* The thumbnail right-click Merge: disabled, with the reason as its tooltip, unless
       at least two images are selected. */
    QMenu *imageMergeContextMenu;
    QAction *imageMergeContextAct;
    QAction *viewGroupAct;
    QAction *windowGroupAct;
    QAction *helpGroupAct;

    // Context menus
    QList<QAction *> *fsTreeActions;
    QList<QAction *> *filterActions;

    // InfoView context menu
    QAction *copyInfoTextToClipboardAction;

    // General
    QAction *roryAction;                 // only available via shortcut key "Shift+Ctrl+Alt+."
    QAction *thriftyCacheAction;         // only available via shortcut key "F10"
    QAction *moderateCacheAction;        // only available via shortcut key "F11"
    QAction *greedyCacheAction;          // only available via shortcut key "F12"
    QAction *testAction;                 // only available via shortcut key "Shift+Ctrl+Alt+T"
    QAction *testAction1;                // only available via shortcut key "*"
    QAction *testNewFileFormatAction;    // only available via shortcut key "Shift+Ctrl+Alt+F"

    // Might need
    QAction *pasteFilesAction;
    QAction *pasteImageAction;

    // Not needed
    //    QAction *cutAction;
    //    QAction *copyAction;
    //    QAction *copyToAction;
    //    QAction *moveToAction;
    //    QAction *deleteAction;

    QScrollArea *welcome;       // welcome screen for first time use
    QWidget *messageView;
    QWidget *blankView = new QWidget;
    MapView *mapView = nullptr;         // the Map module's central page (MapTab)
    Ui::message msg;
    QLineEdit *filterBar;
    QProgressBar *progressBar;
    QLabel *statusLabel;
    BarBtn *reverseSortBtn;
    BarBtn *useRawBtn;
    /* Status-bar chip naming the picture on the loupe, and its menu (Show Edits, the
       compares, help). Amber while edits are hidden. See MW::syncPictureChip. */
    QToolButton *pictureChip = nullptr;
    /* Status-bar chip naming the sort column; its menu picks one (the Sort menu's
       columns, shortened labels). See MW::syncSortChip. */
    QToolButton *sortChip = nullptr;
    /*  The status-bar workflow switcher, indexed by Workflow (Slide Show has none, so its
        slot is null).  See MW::createStatusBar and MW::syncWorkflowSwitcher. */
    QList<QToolButton *> workflowBtns;
    /*  The file the window title names, kept so a source change can rebuild the title
        without a new selection.  See MW::updateWindowTitle. */
    QString titleFilePath;
    BarBtn *panToFocusToggleBtn;
    BarBtn *modifyImagesBtn;
    BarBtn *cacheMethodBtn;
    QLabel *filterStatusLabel;
    QLabel *subfolderStatusLabel;
    BarBtn *rawJpgStatusBtn;
    QLabel *slideShowStatusLabel;
    QLabel *cacheStatusLabel;
    Progress *progress = nullptr;    // created in createDataModel, before any row driver runs
    /* Progress rows added at runtime (ImageCache is owned by Progress itself).
       Each is driven with progress->updateProgress(id, ...)/clearProgress(id). */
    int progressMetaReadRow = -1;
    int progressFocusStackRow = -1;
    int progressRawDenoiseRow = -1;
    int progressDemosaicRow = -1;
    int progressDevPreviewRow = -1;
    /* A Develop preset's Auto settings being solved across the selection. */
    int progressPresetAutoRow = -1;
    /* Background catalog scan over the user's designated roots. */
    int progressCatalogRow = -1;
    /* Loading a catalog (Library) result into the model -- the status-bar companion to
       the central "x of y images loading" message. */
    int progressCatalogLoadRow = -1;
    /* An export run (ImageExporter): the dialog closes on Export and reports here. */
    int progressExportRow = -1;
    /* An Image Merge run (HdrMergeJob): decode, merge, preview, write. */
    int progressMergeRow = -1;
    /* The Library duplicates check (Cache/duplicates.h). */
    int progressDuplicatesRow = -1;
    int progressEditRow = -1;           // EditProgress: rating/label/keyword writes
    int statusBarBaseHeight = 0;     // status bar height before Progress; never go below
    QLabel *centralLabel;
    QLabel *statusBarSpacer;
    QLabel *statusBarSpacer1;
    QLabel *metadataThreadRunningLabel = new QLabel;
    QLabel *thumbThreadRunningLabel;
    QLabel *imageThreadRunningLabel;
    /* The cache running lights are SET ASIDE: built and kept updated, but not added to
       the status bar. Its far right holds the thumbnail sizer instead. Flip to
       reinstate. */
    static constexpr bool showCacheLights = false;
    ThumbSizeControl *thumbSizeControl = nullptr;
    /*  The workspace history arrows at the right end of the status bar, after the
        thumbnail sizer (MW::SyncWorkspaceHistory keeps them current). */
    BarBtn *workspaceBackBtn = nullptr;
    BarBtn *workspaceForwardBtn = nullptr;
    QLabel *cacheAmountLabel;
    DockWidget *folderDock;
    DockWidget *favDock;
    DockWidget *filterDock;
    /* NULL with G::useFilterPanel -- the Catalog is a scope of the Filter dock, not a
       dock of its own, so createCatalogDock returns before building it. Initialised here because
       createDocks and placeDocksAddedSince both reach for it before that is decided. */
    DockWidget *catalogDock = nullptr;
    /*  The Keywords dock: the vocabulary tree the user curates. Not created by default
        (shipped off, like catalogDock -- the left group is already four tabs deep), so
        every use is null-guarded. */
    DockWidget *keywordsDock = nullptr;
    DockWidget *collectionsDock = nullptr;
    DockWidget *queriesDock = nullptr;
    DockWidget *placesDock = nullptr;
    /*  THE MODULE DOCK: the source (Library | Folders) at the left and the workflow
        switcher (Browse | Develop | ... | Map) centred, across the top of the window. No title bar, not movable, not floatable, top area
        only; MW::placeShowHideBars pins it there. See MW::createModuleDock. */
    DockWidget *moduleDock = nullptr;
    QList<QToolButton *> moduleBtns;        // indexed by Workflow, like workflowBtns
    QList<QLabel *> moduleSeparators;       // the " | " between them, restyled with them
    /*  The Module dock's buttons again, in the window's title bar (macOS; null
        elsewhere). Trial: the Module dock keeps its row until this one is settled.
        See MW::createTitleModeBar. */
    TitleBarStrip *titleModeBar = nullptr;
    QList<QToolButton *> titleModeBtns;     // indexed by Workflow, like workflowBtns
    QToolButton *titleSourceLibraryBtn = nullptr;
    QToolButton *titleSourceFoldersBtn = nullptr;
    QToolButton *titleVersionMastersBtn = nullptr;
    QToolButton *titleVersionAllBtn = nullptr;
    DockWidget *metadataDock;
    DockWidget *thumbDock;
    DockWidget *propertiesDock = nullptr;
    DockWidget *embelDock;
    DockWidget *developDock;
    /* Develop edit history. Tabbed with developDock and shown/hidden with it (the two are
       one tool), so every developDock visibility change mirrors onto this. Its body is
       historyPanel: the History list AND the Presets list, each under its own section
       band (Presets was a third tab until it was folded in here). */
    DockWidget *historyDock = nullptr;

    /* ---- Show/hide bars (Lightroom's panel bars) -------------------------------------
       A thin strip on the left, right and bottom window rim, each carrying one solid
       triangle that collapses or restores every panel on that side. See showhidebar.h.

       THEY ARE TOOLBARS, NOT DOCKS. QMainWindow lays its toolbar areas out as a ring
       OUTSIDE the dock areas, which is exactly the window rim the bars want -- and it is
       the only way to get there, because a dock area can only be APPENDED to (no prepend
       in the public API), so a dock on the left lands between the panels and the photo
       rather than outboard of them. Being toolbars also keeps them clear of
       MW::docksInArea() and everything built on it (collapse, solo mode, dock tabs) with
       no exclusion lists to maintain. Not movable, not floatable, no handle and no
       context menu, so the user cannot take one apart. */
    QToolBar *leftBarDock   = nullptr;
    QToolBar *rightBarDock  = nullptr;
    QToolBar *bottomBarDock = nullptr;
    ShowHideBar *leftBar   = nullptr;
    ShowHideBar *rightBar  = nullptr;
    ShowHideBar *bottomBar = nullptr;
    QToolBar *topBarDock    = nullptr;       // over the Module dock
    ShowHideBar *topBar    = nullptr;
    /* For a COLLAPSED area, the docks that were showing when the bar collapsed it AND
       the size each one had. Restoring re-shows exactly these at exactly those sizes: a
       panel the user had already closed stays closed, and one that was 300px wide comes
       back 300px wide rather than at whatever width the dock area feels like handing a
       widget it has just been told to show again. An area absent from the map is
       expanded. Deliberately not expressed through the ...DockVisibleAction checked
       states: those are the user's own preference and the bar must not overwrite them. */
    struct CollapsedDock {
        QPointer<QDockWidget> dock;
        bool wasCurrentTab;      // it was the raised tab of its group, so raise it again
    };
    QHash<Qt::DockWidgetArea, QList<CollapsedDock>> areaCollapsed;
    /* The area's extent (width for left/right, height for the bottom) when it was
       collapsed, re-applied with resizeDocks on the way back. */
    QHash<Qt::DockWidgetArea, int> areaCollapsedExtent;
    /* The checkable action that says whether the user wants this panel at all -- the
       Window menu state. It is what distinguishes a panel the user CLOSED from one
       that is merely the back tab of a group: both are isHidden(), and collapsing has to
       bring back the second and leave the first alone. */
    QAction *dockVisibleAction(QDockWidget *dock) const;
    void createShowHideBars();               // build the three bars + their host docks
    void placeShowHideBars();                // re-assert them on the rim after a layout
    void toggleDockArea(Qt::DockWidgetArea area);   // a bar was clicked
    /* Hide the wanted docks in `area` and record them, `front` naming the front tabs. */
    void collapseDockArea(Qt::DockWidgetArea area, const QStringList &front, int extent);
    void syncShowHideBars();                 // triangles + which bars are on screen
    /* A side-toggle key (F5-F8): toggleDockArea, unless the side has nothing to hide. */
    void toggleDockAreaFromKey(Qt::DockWidgetArea area);
    void updateShowHideBarTips();            // tooltips name each bar's shortcut
    /* ---- Saving the collapse (session + workspaces) ----
       The four sides in AreaCollapse array order, each with the stem of its saved keys
       ("Left" -> isLeftAreaCollapsed, leftAreaExtent, leftAreaFront). */
    static const QList<QPair<Qt::DockWidgetArea, QString>> &collapsibleAreas();
    AreaCollapse areaCollapseState(Qt::DockWidgetArea area) const;
    void snapshotAreaCollapse(AreaCollapse *c) const;       // all four, from the live map
    void applyAreaCollapse(Qt::DockWidgetArea area, const AreaCollapse &c);
    void applyAreaCollapse(const AreaCollapse *c);          // all four
    static void areaCollapseToMap(const AreaCollapse *c, QVariantMap &m);
    static void areaCollapseFromMap(const QVariantMap &m, AreaCollapse *c);
    void writeSessionAreaCollapse();         // QSettings, at quit
    void applySessionAreaCollapse();         // QSettings, at startup
public:
    /* True while a bar is holding this area collapsed. The paths that push dock
       visibility back from the actions (setThumbDockVisibity, the Grid/Compare view-mode
       transitions, the workspace apply loop) ask this first: a collapsed area must stay
       collapsed, or the bar's click is undone a moment later by something unrelated. */
    bool isDockAreaCollapsed(Qt::DockWidgetArea area) const {
        return areaCollapsed.contains(area);
    }
private:
    /* The dock's normal features, captured at creation so setDevelopPanelEnabled() can
       strip them (lock float/move) while disabled and restore them when re-enabled. */
    QDockWidget::DockWidgetFeatures developDockFeatures = QDockWidget::NoDockWidgetFeatures;
    /* The tool button row (Scopes, Crop, Spot, Preset, Export) is a sibling of the panel
       inside the dock, so it must be greyed explicitly when the panel is unusable. */
    QWidget *developActionRow = nullptr;
    /* Two separate states: VISIBLE = the Develop tool is in play at all (Develop
       operation mode); USABLE = the current selection can actually be developed. A video
       cannot, so it stays visible but greyed -- the alert row has to remain on screen to
       say why. */
    void setDevelopPanelEnabled(bool visible, bool usable);
    /* The Develop panel is enabled only in Develop operation mode -- Preview mode always
       greys it out. Call after the mode, or whether the selection is a video, changes. */
    void syncDevelopPanelEnabled();
    /* Operation mode (G::operationMode): Preview (fast review) vs Develop (best-quality single
       image). setOperationMode applies a mode and syncs the status-bar dropdown. There is no
       toggle: D enters Develop (operationModeAction), and E / G leave it into the Loupe / Grid
       view (asLoupeAction / asGridAction); the status-bar dropdown goes either way. Behavior
       wiring (suspend read-ahead, raw re-decode on Develop) lives in setOperationMode. */
    void setOperationMode(G::OperationMode mode);
    /* Which of an image's two pictures the grid and the loupe show outside Develop mode.
       Rebuilds the icons and the image cache, because it changes what a cached decode
       MEANS -- the same modelling as toggleUseRaw. A no-op if already set. */
    void setPreviewSource(G::PreviewSource source);

    /* devPreview builder (Main/devpreviewbuilder.cpp). Renders devPreviews for images that
       are NOT open in Develop -- earlier-session edits, multi-image paste targets, and the
       DEFAULT RENDER of any raw with a sensor decoder -- one at a time on
       developPixelSource. Never runs unasked. */
    void buildDevPreviews(const QStringList &paths, const QString &src);
    void buildDevPreviewsForSelection();
    QStringList visibleThumbnailKeys();
    void buildEditedDevPreviews();
    void buildEditedDevPreviewsFiltered();
    void buildEditedDevPreviewsIn(bool honourSelection);
    void queueBackgroundDevPreviewBuild();
    void cancelDevPreviewBuild();
    void clearDevPreviewCache();
    /* The key fPath's devPreview should carry: the recipe hash when it has edits, the
       renderer hash (Metadata::defaultRenderKey) for an unedited raw, empty when it should
       have no preview at all. */
    QString devPreviewBuildKey(const QString &fPath) const;
    /* GUI-thread continuation of buildDevPreviews, once the off-thread cache filter has
       said which paths actually need rendering. instance guards against the folder having
       changed while that ran. */
    void startDevPreviewBuild(const QStringList &paths, const QString &src, int instance);
    void devPreviewBuildNext();
    /*  ONE STEP OF THE BUILD IS FINISHED, whatever happened to it. The loop is one image
        at a time and devPreviewStore is now asynchronous, so the advance cannot sit at the
        bottom of the render callback any more -- it has to be the single thing every exit
        path calls, or the build either stalls or runs two images at once. */
    void devPreviewBuildStepDone();
    /*  expectKey is the key captured when this render was dispatched; the write is dropped
        if the image has moved under it since.

        ASYNCHRONOUS: the scale and JPEG encode run on a pool thread and the writes resume
        on the GUI thread. Calls devPreviewBuildStepDone() on every path out -- including
        the early returns -- so it always advances the build exactly once. */
    void devPreviewStore(const QString &fPath, const QImage &full,
                         const QString &expectKey, bool reduced = false);
    void devPreviewBuildFinish(const QString &reason = QString());
    /* Take paths out of the build queue before they start (not the one rendering). */
    void dropQueuedDevPreviews(const QSet<QString> &paths);
    void updateDevPreviewBuildProgress();
    QStringList devPreviewBuildQueue;
    /* The render in flight. Not abortable, except an AUTO step's decode
       (autoDevPreviewCancel). */
    QString devPreviewBuildCurrent;
    /* Queued by a multi-image edit (src "sync"): the only paths the builder renders while
       Develop is open. See devPreviewBuildNext. */
    QSet<QString> devPreviewBuildSyncPaths;
    /* Queued by a flush (src "flush") of the image being edited while Develop is open:
       held here instead of being dropped by the Develop gate, and built when Develop is
       left (setOperationMode). A flush of an image already left is built at once.
       Cleared by MW::stop -- its paths belong to the folder being left. */
    QSet<QString> devPreviewBuildDeferred;
    /* Auto-settings batch images whose devPreview was written REDUCED (2560 px, for the
       batch's speed) under a larger size preference. Rebuilt at the preference's size
       once the batch is over (requestReducedDevPreviewRebuild), whether or not the
       background build is on: the preference is what the user asked for, and the
       reduced entry is only a stand-in. Cleared by MW::stop. */
    QSet<QString> devPreviewReducedPending;
    bool presetAutoBatchActive = false;  // presetAutoProgress total > 0
    void requestReducedDevPreviewRebuild();
    int devPreviewBuildTotal = 0;        // 0 = no build running
    int devPreviewBuildDone = 0;
    bool devPreviewBuildCancelled = false;
    /* True when the run came from Develop > Developed Previews > Build rather than from
       the background preference. Progress is shown the same way either way (the
       status-bar row), but only a run the user ASKED for reports its result in a popup --
       a background build that announces itself is the noise this row replaced. */
    bool devPreviewBuildFromMenu = false;

    /* autoDevPreviews (Main/autodevpreviews.cpp). Builds devPreviews for the thumbnails
       ON SCREEN, nearest the current image first, once the user has left the selection
       and the scroll alone for DevPreviewPolicy::kAutoDelayMs, and gives way to any input
       or load. Rides the builder above as src "auto": queued ahead of a background run,
       quiet (no progress row), one image per gate check. G::autoDevPreviews. */
    void initAutoDevPreviews();
    /* The user did something (selection, scroll, mode change, a load finished): drop the
       auto work queued, cancel the auto render in flight, and start the wait again. */
    void autoDevPreviewNudge(const QString &why);
    /* Drop the queued auto work and cancel the auto render in flight; no restart. */
    void interruptAutoDevPreviews(const QString &why);
    void autoDevPreviewTick();                  // the wait is over: queue a pass
    /* Every condition an auto step needs (Browse, read-ahead done, no memory or thermal
       pressure, room in the cache). why says which failed; retry says whether waiting
       another pause could change the answer (busy) or only an event can (Develop, a
       full cache). */
    bool autoDevPreviewGate(QString *why = nullptr, bool *retry = nullptr);
    void autoDevPreviewWatchTick();             // the performance watch, during a step
    void autoDevPreviewStepEnded(const QString &fPath, bool cancelled);
    /* Does this unedited row deserve a speculative build? (small-preview raws only;
       edited rows always do). GUI thread: reads the model and the screen. */
    bool devPreviewWanted(const QString &fPath) const;
    /* The loupe screen's long edge in device pixels, for the small-preview rule. */
    int devPreviewScreenEdge() const;
    /* HARVEST: keep a slow non-raw decode as its devPreview (ImageDecoder::harvestHook
       lands here, queued). Converts to Display P3 and encodes on
       devPreviewHarvestPool. */
    void harvestDevPreview(const QString &rowKey, const QImage &image,
                           const QByteArray &icc, qint64 ms);
    /* The cache is too full for speculative work: say so ONCE per session (the limit,
       the space used, the free disk and a suggested limit) and return true. */
    bool adviseDevPreviewCacheFull();
    QTimer *autoDevPreviewTimer = nullptr;
    QTimer *autoDevPreviewWatch = nullptr;
    QElapsedTimer autoDevPreviewWatchClock;
    QElapsedTimer autoDevPreviewStepClock;      // the step's own time, for the log
    int autoDevPreviewBusyTicks = 0;            // consecutive watch ticks, read-ahead busy
    QSet<QString> autoDevPreviewPaths;          // queued by "auto", not yet started
    QSet<QString> devPreviewBackgroundPaths;    // queued by "background", not started
    QString autoDevPreviewCurrent;              // the auto render in flight
    /* Cancels the auto render in flight at its next check (developPixelSource: before
       and during the decode, before the composite). New per step. */
    std::shared_ptr<std::atomic<bool>> autoDevPreviewCancel;
    QString autoDevPreviewCancelWhy;            // perf reason, or empty for input
    QHash<QString, int> autoDevPreviewPerfMisses;   // per path, this session
    QSet<QString> devPreviewNoSensor;   // unedited raws whose sensor decode failed, this session
    int autoDevPreviewBackoffMs = 0;            // grows after a performance cancel
    bool devPreviewBuildQuiet = false;          // an auto-only run: no progress row
    bool devPreviewCacheAdvised = false;        // the nearly-full dialog, once a session
    QThreadPool *devPreviewHarvestPool = nullptr;
    /* Images held by the harvest, at most 2. Reserved on the DECODER thread (the hook)
       before the pixels are queued to the GUI thread, so a riffle through a folder of
       TIFFs cannot pile full-size images up in the event queue. */
    std::atomic<int> devPreviewHarvestPending{0};
    QSet<QString> devPreviewHarvestPaths;       // pending: never kept twice
    void togglePreviewSource();
    /* Develop mode always shows the developed image, so the Original / Developed control
       is disabled there (and reads Developed). Called by setOperationMode and
       setPreviewSource; owns the combo row and the checked state of the menu pair. */
    void syncPreviewSourceEnabled();
    /* Re-read the thumbnails of developed images because which picture they should show
       has changed. The effective source is (Develop mode ? Developed : G::previewSource),
       so a MODE change moves it too -- not only setPreviewSource. */
    void refreshDevelopThumbs();
    DockTitleBar *folderTitleBar;
    DockTitleBar *favTitleBar;
    DockTitleBar *filterTitleBar;
    BarBtn *filterGroupsBtn = nullptr;      // title bar: shown while grouped
    BarBtn *filterFlatBtn = nullptr;        // title bar: shown while flat
    /*  FILTER HISTORY: each distinct Filters::persistableState a filterChange settles on,
        oldest first, with filterHistoryPos the one showing. Back/Forward re-apply an
        entry through the same Filters::restore path a folder change uses. Cleared by
        MW::reset, because the checks of another set mostly name values not in this one.
        See "Filter History" in notes/Documentation.txt. */
    /*  Each entry also carries the SELECTION that was showing under it, as image keys
        (G::KeyRole) with the current image first, written when the entry is LEFT
        (captureFilterHistorySelection) and re-applied by a Back/Forward onto it. */
    /*  IN FOLDERS THE HISTORY ALSO SPANS FOLDER CHANGES: each entry carries the folder
        roots it was made under, a folder selection change records an entry, and a
        Back/Forward onto other roots reloads them with that entry's filters and
        selection (stepFilterHistoryFolders). MW::reset keeps the history in Folders.
        Each scope keeps its own history: setScope swaps it with otherScopeHistory. See "Filter History" in notes/Documentation.md. */
    struct FilterHistoryEntry {
        QVariantMap state;          // Filters::persistableState
        QStringList selKeys;        // selected images, current first; empty = none saved
        QVector<FolderRoot> roots;  // Folders scope: the roots loaded; empty in Library
    };
    QList<FilterHistoryEntry> filterHistory;
    int filterHistoryPos = -1;
    bool filterHistoryStepping = false;     // a Back/Forward is applying: do not record
    bool filterHistoryFolderStep = false;   // a Back/Forward is selecting folders
    bool filterHistoryFolderBurst = false;  // folder changes this turn: one entry
    bool filterHistoryInPlace = false;      // a set's filters landing: update, not append
    QList<FilterHistoryEntry> otherScopeHistory;    // the scope not showing (setScope)
    int otherScopeHistoryPos = -1;
    void recordFilterHistory();
    void recordResortHistory(const QString &oldSpotKey);
    void recordFolderHistory(const QVector<FolderRoot> &prevRoots, bool resetDataModel);
    bool stepFilterHistoryFolders(int to);
    static bool sameFolderRoots(const QVector<FolderRoot> &a, const QVector<FolderRoot> &b);
    void captureFilterHistorySelection();
    QList<int> filterHistorySelectionRows();
    void clearFilterHistory();
    void stepFilterHistory(int delta);
    void syncFilterHistoryButtons();
    /*  The Previous / Clear filters / Clear picks / Next row pinned to the bottom of the Filters,
        Bookmarks, Collections and Queries panels -- one row per panel, so whichever tab
        of the group is raised shows it. syncFilterHistoryButtons keeps every copy of
        Previous / Next current. */
    QList<QPushButton*> filterNavBackBtns;
    QList<QPushButton*> filterNavForwardBtns;
    QList<QPushButton*> filterNavClearBtns;
    void sizeFilterNavButtons();
    /*  dock -> its copy of the row, built lazily. Only the lowest dock in each area
        holding a Browse panel shows its copy -- placeFilterNavBars. */
    QHash<DockWidget*, QWidget*> filterNavBars;
    bool filterNavReady = false;            // createFilterNavBars has run
    bool filterNavPlacementPending = false;
    QWidget *addFilterNavBar(DockWidget *dock);
    void scheduleFilterNavBarPlacement();
    void placeFilterNavBars();
    void createFilterNavBars();
    DockTitleBar *catalogTitleBar;
    DockTitleBar *keywordsTitleBar = nullptr;
    DockTitleBar *collectionsTitleBar = nullptr;
    DockTitleBar *metaTitleBar;
    DockTitleBar *embelTitleBar;
    DockTitleBar *developTitleBar;
    DockTitleBar *historyTitleBar = nullptr;
    BarBtn *embelRunBtn;
    FSTree *fsTree;
    BookMarks *bookmarks;
    Filters *filters;
    /* The Catalog dock's body: cross-folder search over the local index. NULL with
       G::useFilterPanel, which is the default -- createCatalogDock returns before
       building it, and the guards that check it (startCatalogScan, the scanner's finished signal)
       need it to be genuinely null rather than indeterminate. It was the one member of
       this group without an initialiser, and an uninitialised pointer passes `if (p)`. */
    CatalogView *catalogView = nullptr;
    KeywordVocab *keywordVocab = nullptr;
    KeywordTree *keywordTree = nullptr;
    KeywordTags *keywordTags = nullptr;
    QPushButton *keywordTagBtn = nullptr;       // keyword list: tag the selection
    QPushButton *keywordFilterBtn = nullptr;    // keyword list: filter on the keyword
    /* Walks the designated roots on its own low-priority thread. */
    CatalogScanner *catalogScanner = nullptr;
    /* Audit Keywords: the job (own thread, created on first use) and its review. */
    KeywordAuditJob *keywordAuditJob = nullptr;
    QPointer<KeywordAuditDlg> keywordAuditDlg;
    /* The Keywords panel's "Suggested" row (own thread, created with the panel), and the
       image its showing suggestions are for -- a reply for any other is stale. */
    KeywordSuggester *keywordSuggester = nullptr;
    QString keywordSuggestPath;
    QStringList keywordSuggestCarried;      // its keywords when last asked
    int keywordSuggestGeneration = 0;
    /* What the background scanner may walk: one ordered table of include/exclude rows,
       each with its own subfolder reach. In QSettings, NOT in the index database:
       CacheDb::moveAside discards that file without asking, and this is user intent
       rather than derived data. */
    CatalogScope catalogScope;
    /* Created files waiting for flushCatalogCreatedFiles; GUI thread only. */
    QStringList catalogCreatedPending;
    /* Images on disk under the scope table (the scanner's own walk), or -1 while the
       walk that counts them is still running. Compared with the catalog's own count, it
       is what says whether a Scan is owed. */
    int catalogScopeOnDisk = -1;
    /*  Files in scope the scanner can never catalogue -- zero-byte files and case or
        Unicode twins of a file already indexed -- as the last scan counted them.
        Persisted. catalogStatusText takes them out of the "press Scan" gap and names
        them instead, so the line stops asking for a scan that cannot help. */
    int catalogUncatalogable = 0;
    /* Disk space the local index and previews use, measured with the scope counts
       (off the GUI thread). valid is false until the first measurement lands. */
    CacheDb::StorageUsage catalogStorage;
    /*  Set when a scan starts, cleared when one completes or the user stops it; saved at
        once, so a quit or a crash in between leaves it set. See
        resumeIncompleteCatalogScan. */
    bool catalogScanIncomplete = false;
    /* The Stop button was pressed for the scan now ending: do not resume it. */
    bool catalogScanUserStopped = false;
    /* Bumped on every recount so a walk whose table has since been edited is dropped
       rather than shown. */
    int catalogCountGen = 0;
    /*  THE AUTOMATIC SCAN'S THROTTLE. Measured from the last automatic run STARTING, not
        finishing: a scan of a big library can outlast the interval, and timing from the
        end would make the gap depend on how long the work took. catalogAutoScanRan is
        what distinguishes "no automatic scan yet this session" from a zero elapsed time,
        which is the first selection of Library and must not be skipped. */
    QElapsedTimer catalogAutoScanElapsed;
    bool catalogAutoScanRan = false;
    /*  An automatic scan the throttle has allowed but the load has not yet let run.
        Fired by MW::folderChangeCompleted -- see MW::maybeAutoScanCatalog. */
    bool catalogAutoScanPending = false;
    /*  Whether the scan now running was asked for by the user or by maybeAutoScanCatalog.
        Only the second reports itself: a scan the user pressed a button for is already
        accounted for by the progress row they are watching. Same rule as the devPreview
        builder's fromMenu. */
    bool catalogScanIsAuto = false;
    /* Rows the pre-scan reconcile forgot, carried to the report at the end of the run. */
    int catalogScanForgotten = 0;
    /*  The scan now running walks only part of the scope (startCatalogScan's only), so
        what it counts is not the library's: catalogUncatalogable is left alone. */
    bool catalogScanPartial = false;
    /*  A scope applied while a scan was running: its gain, scanned when that run ends.
        queued says one is waiting (a narrowing-only apply has nothing to walk). */
    CatalogScope catalogScanQueued;
    bool catalogScanQueuedPending = false;
    /* Set once the "define a catalog scope" prompt has been offered this session, so it
       is offered once per session and not on every folder. Not persisted. */
    bool catalogScopePrompted = false;
    /* The prompt's "Don't show this message again" box. Persisted. */
    bool skipCatalogScopePrompt = false;
    /* Stale embedded thumbnails (Main/mwstalethumbs.cpp). Seen = reported once per
       session; pending = waiting for the debounced prompt; skip = the prompt's "Don't
       show this message again" (persisted). abort is non-null while a repair runs and
       is what Esc sets. */
    QSet<QString> staleThumbSeen;
    QSet<QString> staleThumbPending;
    QStringList staleThumbToMark;     // detections not yet written to stale_thumb
    void flushStaleThumbMarks();
    QTimer *staleThumbTimer = nullptr;
    bool skipStaleThumbPrompt = false;
    std::shared_ptr<std::atomic<bool>> staleThumbAbort;
    void showStaleThumbPrompt();
    void recallStaleThumbs();
    void checkCatalogStaleThumbs();
    void scheduleStaleThumbPrompt();
    bool staleThumbsRecalled = false;       // recallStaleThumbs ran this session
    void repairStaleThumbs(const QStringList &paths);
    /* The scope editor. Null until first opened; MW owns the list itself, so the dialog
       may come and go without the setting being at risk. */
    CatalogRootsDlg *catalogRootsDlg = nullptr;
    /* The unified Filter panel (G::useFilterPanel). When it exists it OWNS the layout the
       filters tree sits in, catalogDock/catalogView are never created, and the Catalog
       entry points (File > Open Catalog, Window > Search Catalog) switch its scope
       instead of showing
       a second dock. Null when the flag is off, in which case the two original panels are
       built exactly as before. */
    FilterPanel *filterPanel = nullptr;
    /*  LIBTREE IS BUILT BUT NOT SHOWN: the Folders panel holds FSTree only. It still
        feeds Bookmarks' Library counts (MW::updateLibraryTree). See Views/libtree.h.
        The Library | Folders buttons at the left of the Module dock are a view of
        G::scope, mirrored by MW::setScope. */
    LibTree *libTree = nullptr;
    QToolButton *sourceFoldersBtn = nullptr;
    QToolButton *sourceLibraryBtn = nullptr;
    QLabel *sourceSeparator = nullptr;       // the " | " between Library and Folders
    QToolButton *versionMastersBtn = nullptr;   // Masters | All, right of the dock
    QToolButton *versionAllBtn = nullptr;

    /*  COLLECTIONS AND QUERIES (Main/mwcollections.cpp, Views/collectiontree.h,
        Datamodel/collectionstore.h, Utilities/queryexpr.h, Dialogs/querybuilder.h).
        Both are FILTERS over the loaded Library: items in the Filters panel's
        Collections and Queries categories. A collection filters on G::CollectionsColumn,
        which DataModel answers from a membership side table MW keeps current
        (refreshCollectionMembership); a Query carries its query text and is evaluated
        live per row by the compiled predicate. Each panel is a second view of its
        category, as LibTree is of Folders: a click asks (applySetFilter) and
        syncCollectionTreeFromFilters pushes the result back to both panels after every
        filter change. Usable only in the Library. */
    CollectionTree *collectionTree = nullptr;
    CollectionTree *queryTree = nullptr;
    QLabel *collectionsReason = nullptr;     // why the panel is greyed, or empty
    QLabel *collectionsEmptyHint = nullptr;  // "none yet" and how to make one
    QLabel *queriesReason = nullptr;
    QLabel *queriesEmptyHint = nullptr;
    BarBtn *collectionsCancelBtn = nullptr;  // enabled only while one filters
    BarBtn *queriesCancelBtn = nullptr;
    /*  Collection names -> ids, for the query grammar's collection:"Name" (the
        Query::Resolver MW installs). Rebuilt when the collections change. */
    QHash<QString, QStringList> collectionIdsByName;
    /*  Build either panel -- its body, tree, reason line, empty hint and title bar. */
    DockWidget *buildLibrarySetDock(CollectionStore::Kind kind, const QString &tabText,
                                    const QString &objectName);
    CollectionTree *setTree(CollectionStore::Kind kind) const;
    QTreeWidgetItem *setCategory(CollectionStore::Kind kind) const;
    void applySetFilter(CollectionStore::Kind kind, const QVector<qint64> &ids,
                        bool withSub);
    void applyCollectionFilter(const QVector<qint64> &ids, bool withSub);
    void applyQueryFilter(const QVector<qint64> &ids, bool withSub);
    /*  Cancel (title bar button, context menu): clear that category only -- the whole
        Library, with every other filter kept. */
    void cancelSetFilter(CollectionStore::Kind kind);
    void syncCollectionTreeFromFilters();       // both panels
    void syncSetCancel(CollectionStore::Kind kind);
    /*  The Filters categories' items from the store (names, nesting, query text). */
    void refreshCollectionNodes();
    void refreshQueryNodes();
    /*  G::CollectionsColumn's side table from the store and the catalog, then the
        counts, then a refilter if a collection is filtering. */
    void refreshCollectionMembership();
    /*  Loaded images per collection / per query, into the categories and the panels
        (after every build). */
    void updateCollectionCounts();
    void updateQueryCounts();
    void addPathsToCollection(qint64 id, const QStringList &paths);
    void addSelectionToCollection(qint64 id);
    void removeSelectionFromCollection(qint64 id);
    /*  Edit > Remove Selected from Collection: the selection out of every collection
        checked in the Collections panel, i.e. the ones the grid is showing. */
    void removeSelectionFromShownCollections();
    /*  OPEN THE VERSION GROUPS A NEWLY CHOSEN COLLECTION HOLDS, so a collection shows
        every member -- a version is one in its own right -- rather than a master with
        a "1 >" badge. Called by filterChange; acts only when the collections filtered
        on CHANGE, so collapsing a group while looking at a collection sticks. */
    void expandVersionsForCollectionFilter();
    QStringList lastCollectionIncludes;         // what the last call saw
    /*  Grey both panels with their reason in Folders, show or hide the Filters
        categories, and refresh the empty hints. */
    void updateCollectionsAvailability();
    /*  Enable the Library-only menu items (Window > Collections Panel, Window > Queries
        Panel, File > Manage Catalog...) in the Library, and disable them with the reason
        in their tooltips in Folders. */
    void updateLibraryOnlyActions();
    /*  THE TARGET COLLECTION (Lightroom's), Main/mwcollections.cpp. The id lives in
        CollectionTree (it shows it) and in settings "TargetCollection".
        toggleSelectionInTargetCollection adds the selection, or removes it when every
        selected image is in it already. updateTargetCollectionActions names the
        target in Edit > Add to Target Collection and disables it, with the reason, in
        Folders or with no target. */
    void toggleSelectionInTargetCollection();
    void setTargetCollection(qint64 id);
    void fillTargetCollectionMenu();
    void updateTargetCollectionActions();
    void showCollectionsDock();
    void closeCollectionsDock();
    void createQueriesDock();
    void showQueriesDock();
    void closeQueriesDock();
    void setQueriesDockVisibility();

    /*  PLACES (Main/mwplaces.cpp, Views/Map/placelist.h, Dialogs/placedlg.h): areas the
        user draws on the map -- an ellipse or a polygon, with a name -- stored in
        userdata.db as CollectionStore::Kind::Place. Like a collection, a place is an
        item in a Filters category ("Places"), filtering on G::PlacesColumn, which
        DataModel answers from a side table refreshPlaceMembership works out from each
        row's GPS coordinates. NOT the Library's: usable over any folder too. The panel
        is a second view of the category; a click asks (applyPlaceFilter) and
        syncPlaceListFromFilters pushes the result back, and shows the checked places
        on the map. */
    PlaceList *placeList = nullptr;
    QLabel *placesEmptyHint = nullptr;
    QLabel *placesReason = nullptr;          // why + is greyed (userdata.db unusable)
    BarBtn *placesNewBtn = nullptr;
    BarBtn *placesCancelBtn = nullptr;
    PlaceDlg *placeDlg = nullptr;            // the non-modal New / Edit dialog
    QTimer *placeRefreshTimer = nullptr;     // debounces refreshPlaceMembership
    void createPlacesDock();
    void wirePlacesToMap();                  // once mapView exists (setupCentralWidget)
    void showPlacesDock();
    void closePlacesDock();
    void setPlacesDockVisibility();
    void refreshPlaceNodes();
    void refreshPlaceMembership();
    /*  LIBRARY DUPLICATES (Main/mwduplicates.cpp, engine Cache/duplicates.h). */
    void createDuplicates();
    void startLibraryDuplicatesCheck();
    void refreshDuplicateStatus();
    void updateDuplicateOkAction();
    void toggleDuplicateOk();
    void updateDuplicateTwins();
    void showDuplicateTwins();
    /*  BURSTS (Main/mwbursts.cpp, rule Utilities/burstgroups.h). */
    void refreshBursts();
    void updateSelectBurstAction();
    void selectBurst();
    /*  STACKS (Main/mwstacks.cpp). */
    void syncStackMenu();
    void groupIntoStack();
    void removeFromStack();
    void unstack();
    void expandStack();
    void collapseStack();
    /*  Collapse or expand these stacks (a collapsed stack shows only its top), then
        re-filter. Collapsing a stack the current image is hidden by moves to its top
        first. showStackBadgeMenu is opened by IconView (a friend) on a badge click. */
    void showStackBadgeMenu(const QModelIndex &sfIdx, const QPoint &globalPos);
    void setStacksCollapsed(const QSet<QString> &ids, bool collapsed);
    void showVersionBadgeMenu(const QModelIndex &sfIdx, const QPoint &globalPos);
    void expandVersions();
    void collapseVersions();
    bool versionGroupOpen(const QString &masterKey) const;
    /*  Set while a version or stack group is opened or closed (the group's master or
        top key): MW::filterChange then holds each icon view to the pixel on that cell
        (IconView::topAnchor) and does not scroll to the current image. */
    QString groupToggleKey;
    /*  The stack ids of the selected images. */
    QSet<QString> selectedStackIds() const;
    /*  The selected images as stack FRAMES: source paths in grid order, the current
        image first, a version folded into its master and a combined raw+JPG pair's
        hidden raw beside its JPG (partnerOf). */
    QStringList selectedStackFrames(QHash<QString, QString> *partnerOf = nullptr) const;
    /*  The loaded source files in stack id (not versions), by position. */
    QStringList stackMemberPaths(const QString &id) const;
    /*  Write refs to the sidecars and the model, restamp the catalog and re-sort.
        Returns the paths whose sidecar could not be written (told to the user). */
    QStringList applyStackRefs(const QHash<QString, StackRef> &refs, const QString &what);
    /*  Each path's stack as the model has it now (for Edit > Undo). */
    QHash<QString, StackRef> currentStackRefs(const QStringList &paths) const;
    void pushStackUndo(const QString &what, int images,
                       const QHash<QString, StackRef> &before,
                       const QHash<QString, StackRef> &after);
    void applyPlaceFilter(const QVector<qint64> &ids);
    void cancelPlaceFilter();
    void syncPlaceListFromFilters();
    void newPlace();
    void editPlace(qint64 id);
    void renamePlace(qint64 id);
    void deletePlace(qint64 id);
    void openPlaceDlg(qint64 id);
    void finishPlaceDlg(bool accepted);
    /*  DRAG TO GEOTAG (Main/mwgeotag.cpp): thumbnails dropped on the map get the drop's
        location in the library (G::GPSCoordColumn, the catalog) and in their sidecars
        (Metadata::writeGpsToSidecar) -- never in the image files. */
    void geotagRows(const QList<int> &dmRows, double lat, double lon);
    /*  THE QUERY BUILDER's entry points: the Search row's "Build query...", "Save as
        Query...", and the Queries panel's New / Edit. */
    void openQueryBuilderForSearch();
    /*  Name a query and add it to the Queries panel. notSaved: filter categories the
        query could not hold, named in the dialog (Filters "Save as a query..."). */
    void saveQueryAs(const Query::Expr &e, const QStringList &notSaved = {});
    void newQuery(qint64 parent);
    void editQuery(qint64 id);
    /*  What a builder value box offers as it is typed into: the values the loaded
        Library holds for that field. */
    QStringList querySuggestions(const QString &fieldKey);
    /*  The builder's Test: (matching, total) of the loaded rows. */
    QPair<int, int> countQueryMatches(const Query::Expr &e);
    /*  Once: the Search row's saved text queries (QSettings) become Queries. */
    void migrateSavedSearchQueries();
    /*  A LibTree click that arrived before the Library's filters were built, waiting
        for them. */
    struct PendingFolderFilter {
        bool pending = false;
        QStringList includes;
        QStringList excludes;
        bool clearOthers = false;
    } pendingLibraryFolderFilter;
    /*  What the Folders view had loaded when the Library was chosen, so the toggle's
        Folders button can go back to it. */
    QString lastFolderPath;
    bool lastFolderRecurse = false;
    /*  Filters saved by a folder add/remove, waiting for the rebuild to finish; see
        MW::folderSelectionChange and restoreFiltersAfterFolderChange. */
    bool restoreFiltersPending = false;
    /*  The pending restore is applyModelChange's (rows left or joined the SAME set), so
        Filters::restore keeps a check whose value no row carries now. */
    bool restoreKeepsMissing = false;
    /*  One Library-tree read in flight at a time; see updateLibraryTree. */
    bool libraryTreePending = false;
    bool libraryTreeAgain = false;
    QWidget *centralWidget;
    QGridLayout *compareLayout;
    QStackedLayout *centralLayout;
    DataModel *dm;
    Selection *sel;
    ImageCacheData *icd;
    // IconCacheData *iconCacheData;
    BuildFilters *buildFilters;
//    QItemSelectionModel *selectionModel;
    Metadata *metadata;
    IconView *thumbView = nullptr;
    IconView *gridView;
    TableView *tableView;
    ImageView *imageView;
    VideoView *videoView;
    /* The Embellish export in progress, else null.  One at a time; it locks the
       Embellish editor and menu until it finishes (see MW::beginEmbelExport). */
    EmbelExport *embelExporter = nullptr;
    /* An ImageExporter batch with an Embellish template is running or queued (see
       MW::runExport). It excludes an EmbelExport, as each sets the current template. */
    bool embellishExporting = false;
    QString embellishRestoreTemplate;
    EmbelCompose *embelCompose = nullptr;
    EmbelProperties *embelProperties;
    DevelopProperties *developProperties = nullptr;
    /* App-wide undo stack (Preview mode). Develop uses its own History. */
    UndoManager *undoManager = nullptr;
    /* Live Develop scopes (histogram + vectorscope) shown above the property tree in the
       Develop dock. Fed by updateDevelopScopes() from the displayed image / preview render;
       toggled by a button on the Develop action row and persisted
       (Develop/scopesVisible). */
    ScopesView *scopesView = nullptr;
    /* The Develop dock's scroll area (every subpanel below the action row) and the axis
       the current trackpad gesture over it is locked to (Qt::Vertical / Qt::Horizontal,
       0 = undecided). MW::eventFilter routes a vertical swipe to the scroll area even
       over a slider; see "DEVELOP PANEL SWIPE" there. */
    QScrollArea *developScroll = nullptr;
    int developSwipeAxis = 0;
    bool developScopesVisible = true;
    bool developClipOverlay = false;            // J, session only
    bool developPeakOverlay = false;            // Shift+J, session only
    /* The soft proof. on is session only; the rest is Develop/softProof* settings. */
    SoftProof::Spec developProof;
    QMenu *developSoftProofMenu = nullptr;

    /* THE RAW PANEL'S DECODE ROW: Faster / Better (RawRender::Quality, app-wide,
       Develop/rawrender.h) and the Assess checkbox (Develop/decodecompare.h).
       setDecodeQuality applies a radio click: sets the quality, then shows the kept
       frame of that choice if there is one (showCompareFrame), else re-renders -- from
       a kept base when Assess made it. Each faithful full-resolution frame is kept per
       quality while Assess is on (rememberCompareFrame), so a second visit is a swap,
       not a render. Persisted as Develop/rawDecodeQuality and Develop/rawDecodeAssess. */
    RawPanel *developRawPanel = nullptr;
    DecodeCompare *decodeCompare = nullptr;
    bool decodeAssess = false;
    struct CompareFrame {
        QImage out, shown;          // as onDevelopFullResReady had them
        QByteArray recipe;          // developRecipeKey when rendered
        Geometry geom;              // the geometry applied
    };
    QHash<int, CompareFrame> developCompareFrames;      // by int(RawRender::quality())
    QString developCompareFramesPath;                   // the image they are of
    void setDecodeQuality(bool better);
    void setDecodeAssess(bool on);
    /* The raw denoiser changed (Faster/Better): forget which images it could not denoise
       (rawDenoiseUnsupported / rawDenoiseFailed) -- an X-Trans raw Faster's PMRID cannot
       touch, Better's network can -- and re-grey the dock by the new answer. */
    void resetRawDenoiseVerdicts();
    void syncDecodeUi();
    void ensureDecodeCompare(const QString &fPath);
    void updateDecodeCompareTable();
    bool showCompareFrame();
    void rememberCompareFrame(const QString &fPath, const QImage &out, const QImage &shown,
                              const QByteArray &recipe, const Geometry &geom);
    void clearCompareFrames();
    /* With the compare on: the Denoise raw base for this variant blended NOW from the
       full-strength base the compare kept, so a flip never shows the clean picture
       while a blend runs. Null when there is none (the ordinary path then applies). */
    std::shared_ptr<const WorkingImage> adoptCompareDenoised(
        const QString &fPath, const EditParams &base,
        const std::shared_ptr<const WorkingImage> &clean);
    /* Which scopes the strip shows (ScopesView::ScopeLayout, persisted in
       Develop/scopesLayout) and what its right-hand slot holds (ScopesView::ScopeSlot,
       persisted in Develop/scopesSlot). */
    int developScopesLayout = 0;
    int developScopesSlot = 0;
    /* The History dock's list of develop actions (hover previews a state, a click reverts
       to it). DevelopProperties owns the timeline it views. */
    HistoryView *historyView = nullptr;
    /* The Presets section's list of saved develop presets (hover previews it applied, a
       click applies it). DevelopProperties owns the store it views. */
    PresetsView *presetsView = nullptr;
    /* The History dock's BODY: the two lists above under their collapsible section
       bands. It creates and owns both views; MW only binds them. */
    HistoryPanel *historyPanel = nullptr;
    /* Alert rows, directly below the Develop action row: colored text on the panel
       background, one row per live condition, refreshed from the selection by
       updateDevelopSelectionWarning. Conditions stack, each in its own row; the container
       hides when there is nothing to say.
       TWO SEVERITIES, and they are different things:
         ShowStopper  Develop cannot run at all on this selection (a video). RED. The
                      panel is greyed alongside, so the row explains dead controls.
         Warning      Develop works, but not the way an unwary user assumes: with more
                      than one image selected every edit and every Paste Settings lands
                      on ALL of them (DevelopProperties::flushPropagation), off-screen
                      and invisible. AMBER -- proceed, but know what you are doing.
       Show stoppers sort above warnings, so severity reads from position as well as
       color (which color-blind users may not get). */
    /* Severity, least first (rows sort most severe to the top). AlertInfo is news, not
       a problem: the "Settings updated" row for a migrated recipe. */
    enum DevelopAlert { AlertInfo, AlertWarning, AlertShowStopper };
    QWidget *developAlertRows = nullptr;
    QVBoxLayout *developAlertRowsLayout = nullptr;
    QList<QLabel *> developAlertLabels;      // pooled rows, surplus hidden not deleted
    void updateDevelopSelectionWarning();
    /* Fill the alert rows, one message per row, most severe first. Empty = hide. */
    void setDevelopAlerts(const QList<QPair<DevelopAlert, QString>> &alerts);
    /* Tooltip for the AlertInfo row (the migration's change lines), set by
       updateDevelopSelectionWarning; pooled rows of other severities get none. */
    QString developAlertInfoTip;
    /* A link in an alert row: "changes" opens the versions help, "dismiss" hides the
       current image's settings-updated row. */
    void developAlertLink(const QString &link);
    /* Develop Transform (crop + perspective) panel: a control strip below the scopes
       and above the property tree. Toggled by a button on the Develop action row and
       the "R" shortcut; visibility persists (Develop/transformVisible). */
    TransformPanel *transformPanel = nullptr;
    /* The Spot tool armed by S and chosen in the Replace menu (FillSpotGeom::Kind: Spot,
       Heal, Clone, Fill, Object); persists as Develop/Replace/mode. */
    int developSpotMode = FillSpotGeom::Spot;
    /* Develop Fill Replace panel: the controls for developSpotMode, below Transform.
       Shown while the spot tool is armed; its [X] turns the tool off. */
    ReplacePanel *replacePanel = nullptr;
    bool developTransformVisible = false;
    /* True while the crop tool is being edited: the render pipeline then SUPPRESSES the geometry
       (shows the full frame for the overlay); committing the crop clears it and re-renders cropped. */
    bool developCropEditing = false;
    /* Opt+"\" in Develop: the camera's own preview is on the loupe in place of the render.
       While it is up, render completions for developCameraPath leave the loupe alone; any
       new render request (an edit, navigation, a tool) takes it down. */
    bool developCameraShown = false;
    QString developCameraPath;
    /* Transform Preview eye "live result toggle" (only meaningful while developCropEditing): true =
       peek at the cropped/warped RESULT (overlay dropped, geometry applied in the render); false =
       normal editing (full frame + overlay). Reset on enter/exit crop. */
    bool developCropShowResult = false;
    // the render shows the full frame for the crop overlay (crop suppressed)
    bool developCropSuppressesCrop() const { return developCropEditing && !developCropShowResult; }
    /* Snapshot of the image's Geometry taken when the Transform panel opens
       (enterDevelopCrop) or the crop session moves to another image
       (developCropImageChanged), so Esc (cancelDevelopTransform) can restore it -- for
       the image on screen only. Straighten and
       warp are written live during a session, so a cancel must revert them, not just skip
       the pending overlay crop. */
    Geometry developCropGeometryBackup;
    /* developCropFold's capture: the image and the geometry its fold window came from. */
    mutable QString developCropFoldPath;
    mutable Geometry developCropFoldGeom;
    /* The QImage last pushed to the scopes (== what the loupe shows; implicitly shared, so
       holding it is free). Sampled per pixel for the cursor readout marker. */
    QImage developShownImage;
    /* The image developShownImage depicts (dm->currentKey when it was pushed), so a
       scopes refill can reuse it for that image only (developScopesSource). */
    QString developShownPath;
    /* Develop slider-drag preview pipeline. A drag re-renders only the cheap Develop +
       OutputTransform stage from the cached pre-develop WorkingImage. To stay interactive on
       large RAW files the drag renders a screen-resolution PROXY (developProxy, cached per
       path), coalesced so a fast drag collapses to one render; a settle timer then renders the
       full-resolution image once the slider stops. See MW::developParamsChange /
       renderDevelopPreview and notes/Documentation.txt "DEVELOP / IMAGE EDIT". */
    /* The developed frame last shown in the loupe, kept only so a preview that is derived
       from what is ON SCREEN (the sharpening mask preview) can be rebuilt without re-running
       the pipeline. Replaced by every applied proxy / full-res render. */
    QImage developFrame;
    QString developFramePath;
    /* The size developFrame stands for (the proxy is screen resolution, the picture it
       depicts full size): tagged on it when it seeds Browse (developFrameForBrowse). */
    QSize developFrameDisplaySize;
    /* developFrame depicts the STORED recipe (not a History hover, and with the Transform
       and Replace preview eyes on). Only a faithful frame may be cached as a preview. */
    bool developFrameFaithful = false;
    /* THE RECIPE THIS FRAME DEPICTS -- devPreviewKey of the blob captured when the render
       was LAUNCHED, or empty when the frame is not faithful.

       Path + faithful is not enough to say a retained frame may be cached as a preview.
       A frame is replaced only when a render COMPLETES, and a render completes only if
       one was armed and its result was still current when it landed; edit, then leave
       Develop / switch image / quit inside the settle window and the retained frame is
       the PREVIOUS recipe's -- with the same path and the same faithful flag. Writing it
       out stamps old pixels with the new recipe's hash, which is worse than having no
       preview: the key matches, so every staleness check downstream passes and nothing
       ever repairs it. The devPreview provider compares this against the recipe it is
       flushing and declines on a mismatch. */
    QByteArray developFrameRecipe;
    /* The FULL-RESOLUTION settle render, retained so the devPreview tier can be
       encoded at sensor resolution rather than from the screen-resolution proxy in
       developFrame. Set by onDevelopFullResReady under the same currency guard that
       decides the render may be shown. The devPreview provider prefers it and falls back
       to developFrame, which keeps a preview a byproduct of a render that happened
       anyway. */
    QImage developFullFrame;
    QString developFullFramePath;
    bool developFullFrameFaithful = false;
    QByteArray developFullFrameRecipe;      // see developFrameRecipe
    std::shared_ptr<WorkingImage> developProxy;
    QString developProxyPath;
    /* The base developProxy was downscaled from: a renderer switch swaps the base under
       the same path, and the proxy must follow (renderDevelopPreview). */
    std::weak_ptr<const WorkingImage> developProxySrc;
    /* Per-scope intermediates for the PROXY tick, so a mask drag re-rasterizes only the
       scope it is dragging (see Develop/developstackcache.h). GUI thread only -- the
       off-thread settle render passes nullptr and recomputes, which is what keeps this
       lock-free. Dropped with the proxy. */
    DevelopStackCache developStackCache;
    QTimer *developProxyRenderTimer = nullptr;   // coalesces rapid ticks into one proxy render
    QTimer *developFullResTimer = nullptr;       // fires once the drag settles (full-res render)
    /* Full-res settle render runs OFF the GUI thread (it is ~1.3s on a 50MP RAW and would
       otherwise freeze the drag). developRenderPool drives one such render at a time; the result
       is marshalled back to the GUI thread and applied only if still current. developParamsGen is
       bumped on every slider change so a finished render that no longer matches the latest params
       (or image) is discarded. See MW::renderDevelopFullResAsync. */
    static constexpr int kDevelopSettleMs = 160;  // full-res render fires this long after the drag pauses
    QThreadPool *developRenderPool = nullptr;
    quint64 developParamsGen = 0;                 // ++ on every Develop param change (staleness guard)
    bool developFullResInFlight = false;      // a background full-res render is running
    /* Interactive PROXY render, off the GUI thread. The brush cursor and every mask
       overlay are painted by ImageView on the GUI thread, so compositing there capped how
       smoothly the cursor could move no matter how cheap the render got. Its own 1-thread
       pool, separate from developRenderPool so a settled full-res render cannot block an
       interactive tick. developProxyPending is what makes it correct for the callers that
       re-render WITHOUT bumping developParamsGen (crop, warp, level): a request arriving
       mid-flight is remembered and re-armed on completion rather than dropped.
       developProxyReqGen identifies a frame that a newer request has superseded.

       A superseded frame is still SHOWN, as long as the geometry it was rendered with is
       still the geometry in force (developProxyGeomGen). A drag delivers mouse events far
       faster than a render completes, so every frame but the last is superseded -- and
       dropping them all meant the loupe did not update at all until the user paused,
       which is the lag itself. The frames are only tens of ms old and strictly ordered,
       so showing them gives a smooth stream. The ONE thing that must never be shown late
       is a frame whose geometry no longer applies: the crop tool alternates
       geometry-applied and geometry-suppressed renders and flashing the wrong one reads
       as a glitch. That is what the generation counter guards -- geometry, not age. */
    QThreadPool *developProxyPool = nullptr;

    /* Pixel layers (mwlayers.cpp). */
    struct LayerRequest {
        std::function<QImage(QString *err)> read;   // on the worker
        QString name, action, source;
        bool fromClipboard = false;
    };
    /* The current photo to look for a layer on. whole = all of it, at a long edge; patch =
       a rectangle of it at full size. Both render, and are for a worker. */
    struct LayerPhoto {
        QSize full;
        std::function<QImage(int longEdge)> whole;
        std::function<QImage(const QRect &rect)> patch;
    };
    bool canAddLayer();                             // false = said why
    void placeLayer(const LayerRequest &q);
    LayerPhoto layerPhoto();
    bool pixelCopyJob(DevelopProperties::PixelCopyJob &q);      // false = said why
    /* Render and cut out what q takes, in `space`. use gets the visible part, the point on
       the oriented uncropped photo where its corner goes, and that photo's size; it runs on
       the layer worker. fail gets a reason to show, on the GUI thread. */
    void cutOutPixels(const DevelopProperties::PixelCopyJob &q,
                      OutputTransform::Space space,
                      std::function<void(const QImage &cut, QPoint at, QSize photo)> use,
                      std::function<void(const QString &why)> fail);
    QSize layerPhotoSize(const QString &fPath) const;
    bool layersReady(const QString &fPath);         // false = reading them, then renders
    static QImage layerThumbOf(const PixelLayer::Source &pixels);
    static QImage layerThumbOf(const QImage &pixels);
    void readHiddenLayers(const QString &fPath, const QVector<PixelContent> &hidden);
    /* A render came to nothing. If the baked picture it started from cannot be read, say
       so and render the layers that was made of. */
    void renderWithoutFloor(const QString &fPath, const PixelContent &floor);
    QThreadPool *layerPool = nullptr;               // one thread: jobs run in order
    bool layerPlacing = false, layerPacking = false;
    bool layerReading = false, layerReadingShown = false;
    QString layerHiddenRead;                        // readHiddenLayers has run for it
    QString layerTriedFor;                          // assets asked for on this visit to
    QSet<QString> layerTried;                       //   this image
    QSet<QString> layersTouched;                    // images whose stored pixels changed
    QSet<QString> layersHeld;                       // a version of it is held by Undo
    QString layerFrameOf;
    QSize layerFrame;
    /* One-shot guard for the develop-preview cache sweep, run from
       folderChangeCompleted (see Cache/devpreviewcache.h). */
    /* True when the loupe placeholder currently showing is a cached DEVELOP preview
       rather than the camera's embedded JPG, so the rendering hint can say so. */
    bool developInterimIsDevPreview = false;
    bool devPreviewSweepDone = false;
    /* One-shot guard for the catalog sweep, run from folderChangeCompleted
       (see Cache/catalog.h). */
    bool catalogSweepDone = false;
    /*  MW::metadataComplete has run for the load now in progress. Cleared in
        MW::folderChanged, which runs once per completed fill and ahead of both of the
        places that call it. */
    bool metadataCompleteDone = false;
    /*  dm->folderListGen when the fill now in progress completed (MW::folderChanged).
        The catalog reconcile in MW::metadataComplete runs only while it still matches:
        a MetaRead::done from the PREVIOUS load can arrive while the next one is
        enumerating, and reconciling that half-built model demotes whatever it has not
        listed yet. Not dm->instance -- filter changes and applyModelChange bump that
        inside a single load, reconcileVersionRows among them. */
    quint64 reconcileFolderListGen = 0;
    bool developProxyInFlight = false;
    bool developProxyPending = false;
    quint64 developProxyReqGen = 0;
    quint64 developProxyGeomGen = 0;      // ++ when a request's geometry differs
    Geometry developProxyLastGeom;        // what developProxyGeomGen counts changes to
    bool developProxyHaveLastGeom = false;

    /* [DevTime] probe only (G::isReportDevelopTime): updateMaskOverlayTint accumulates
       here and renderDevelopPreview reports + resets. The COUNT matters as much as the
       ms -- more than one veil rebuild per render means the tint is not coalesced. */
    qint64 developTintMs = 0;
    int developTintCount = 0;
    /* (image, scope, focus submask) the veil last drew an outline for. The outline of the
       focus submask FLASHES -- shown, then faded out by ImageView -- only when this
       changes, so it marks a new selection without sitting on the photo while the user
       paints. Cleared whenever the veil is not drawn, so showing it again (or re-selecting
       the same submask) flashes it too. */
    QString developVeilFocusKey;

    /* Develop render verification (cheap, updated on each full-res settle; reported by
       the Develop diagnostics). Renders the base at a small fixed size TWICE -- the clean
       base with identity params vs the actual base (incl. raw denoise) with the recipe
       (geometry suppressed so sizes match) -- and measures the pixel difference. Confirms
       the develop pipeline truly changed pixels: a maxAbs of 0 means the render is pixel-
       identical to the un-developed original (the failure class behind the denoise +
       Apple-demosaic bugs). See renderDevelopFullResAsync. */
    int developVerifyMaxAbs = -1;    // max |edited-original| 0..255; -1 = not run
    double developVerifyMeanAbs = -1.0;   // mean |edited-original| 0..255
    // no non-geometry edits at verify time (so no change expected):
    bool developVerifyRecipeIdentity = true;
    // crop/warp present (changes pixels independently of the recipe):
    bool developVerifyGeometryActive = false;
    QString developVerifyPath;       // image the last recipe verification ran on

    /* Second verification axis -- the Develop DISPLAY vs the Preview (embedded)
       image. The Preview image is captured (downscaled) on entering Develop; each
       develop display (edited OR not, via updateDevelopScopes) is grid-sampled against
       it. This is what confirms the DECODE change (embedded preview -> demosaic) actually
       altered pixels, independent of any edits -- so it populates even for an unedited
       image (unlike the recipe check, which needs an edited settle). */
    // downscaled Preview (embedded) image; captured on Develop entry:
    QImage developVerifyPreviewBaseline;
    QString developVerifyPreviewBaselinePath;
    // max channel diff (0..255) display vs Preview; >0 = changed:
    int developVerifyVsPreviewMaxAbs = -1;
    double developVerifyVsPreviewMeanAbs = -1.0;
    // image the last display-vs-Preview verification ran on:
    QString developVerifyVsPreviewPath;
    /* Interactive "Denoise raw": PMRID is a heavy DNN run PRE-demosaic (Global-only, RAW-only,
       Winnow engine only). ensureRawDenoise re-decodes the raw with PMRID once to build the
       full-strength denoised base (developPmridFull, keyed path+iso), then blends clean<->PMRID by
       the two amounts (luma/chroma split) into developDenoised (keyed path+amounts+iso). So the
       model runs ONCE per image; amount changes only re-blend (cheap), and later exposure/tone
       edits reuse the base. With no denoise the render uses the clean cached image unchanged. See
       developRawDenoisedBase / ensureRawDenoise. */
    std::shared_ptr<const WorkingImage> developDenoised;
    QString developDenoisedKey;                   // "path|dnL|dnC|iso"; empty when clean
    QString developDenoiseInFlightKey;            // key currently being computed (coalesce guard)
    // full-strength PMRID base, reused across amounts
    std::shared_ptr<const WorkingImage> developPmridFull;
    QString developPmridKey;                      // "path|iso" for developPmridFull
    /* PMRID proved it cannot denoise: session-wide when the model itself cannot run (no
       ONNX Runtime / no pmrid.onnx -- nothing on any image will change that), per path
       when only that sensor's CFA is unsupported, or the model failed while running on
       that image (rawDenoiseFailed; the cause is in the issue log). All gate
       ensureRawDenoise so a failed denoise is not retried as a full raw re-decode on
       every settle. */
    bool rawDenoiseUnavailable = false;
    QSet<QString> rawDenoiseUnsupported;
    QSet<QString> rawDenoiseFailed;
    /* Assess rows ("path|better") whose failure the user has been told of by popup:
       updateDecodeCompareTable runs on every row change, the popup must come once. */
    QSet<QString> assessFailureTold;
    /* Diagnostic snapshot of the (k,b) noise-model tier (PMRID::resolveKB) that produced
       developPmridFull -- valid for exactly developPmridKey, so the Develop diagnostics
       report shows it ONLY for the current image's base, never a stale one. Set in
       ensureRawDenoise when PMRID decodes; cleared/reset with developPmridFull. */
    QString developPmridResSource;                // resolveKB tier name; "" = unset
    double  developPmridResK = 0.0;
    double  developPmridResB = 0.0;
    bool    developPmridResHadNP = false;
    QString developWorkInFlight;                  // path whose scene-linear decode is running (ensureDevelopWork coalesce)
    /* Entering Develop re-decodes the current raw in the image cache (~2-3 s), which
       developWorkInFlight does not see. Set on entry, cleared when that decode lands, so
       the loupe's rendering chip says the picture on screen is provisional. */
    QString developEntryDecodePath;
    QString developWorkTriedPath;                 // path already async-decoded but with no scene-linear result
    QHash<QString,bool> folderWritableCache;       // per-folder sidecar writability (currentImageFolderIsWritable)
                                                  // (display-referred format) -> render the fallback, don't loop
    /* Content-range mask (Luminance/Color Range) reference: a display-referred RGB map of the
       developed GLOBAL scope, registered by path (RangeMask::putRef) and sampled identically by
       the loupe overlay and the render. Global-only so a range mask cannot feed back on its own
       selection. Rebuilt only when the base params or the image change (range-slider ticks and
       color samples just re-threshold), tracked by path + a base-params signature. */
    void ensureRangeRef(const QString &fPath, const WorkingImage &work,
                        const EditParams &base, int degrees);
    QString developRangeRefPath;
    QByteArray developRangeRefBaseKey;
    /* AI "Select Subject" mask: the U^2-Net saliency map (SubjectMask store) built once per image by
       ensureSubjectMask. Keyed on path only (independent of develop sliders). The predictor loads
       u2net.onnx lazily on first use. */
    void ensureSubjectMask(const QString &fPath, const WorkingImage &work,
                           const EditParams &base, int degrees);
    /* Build the AI coverage + show the loupe tint the moment a Subject/Sky mask is selected -- the
       render path skips identity scopes, so it cannot be relied on to build the ref before the user
       has adjusted a slider. Connected to DevelopProperties::maskEditBegin; no-op for other tools. */
    void onAiMaskEditBegin(int tool, int op, bool inverted, const QString &paramsJson,
                           double feather);
    /* Popup when an automatic mask (Subject/Background/Sky/Depth) built from the user's
       gesture came back empty or failed -- otherwise it is indistinguishable from "not
       built yet". */
    void reportEmptyAiMask(int tool, const QString &fPath);
    /* A ready-made Lighting mask is about to be made (DevelopProperties::addLightVariant):
       get its models and find its shapes and its part of the photo. False, having said
       why, when it could not be made or would cover nothing. az is where its light
       should start. */
    bool readyLightVariant(const LightVariants::Variant &v,
                           const std::shared_ptr<const WorkingImage> &work, double &az);
    /* A mask build that failed or found nothing says so: a popup ONCE per key (tool +
       image, or tool + trace) -- the builders re-enter from every render -- plus the
       issue log. onAiMaskEditBegin removes the tool's key, so each add / select of the
       submask reports again. See "Mask Progress and Failure Notices" in Documentation.md. */
    void maskNotice(const QString &key, const QString &msg);
    QSet<QString> maskNoticeShown;
    /* Rebuild (or clear) the whole-mask coverage tint shown in the loupe while a
       submask is being defined: composite the active scope's submasks -- INCLUDING
       the pending one, with the op the modifiers are previewing -- into a
       single-color veil and hand it to ImageView. Cheap (capped resolution); a
       no-op when nothing is being edited. */
    void updateMaskOverlayTint();
    /* Build (or clear) the SHARPENING mask preview: while Opt is held during a Masking
       drag, show the sharpen edge gate in grayscale over the photo (white sharpened,
       black protected), as Lightroom's Alt-drag does. Derived from the developed frame on
       screen (developFrame), so it costs one blur + Sobel at proxy resolution and needs
       nothing from the render path. */
    void updateSharpenMaskPreview();
    /* Read Opt/Shift+Opt while a submask is being defined and push the previewed op into
       DevelopProperties (Opt = Subtract, Shift+Opt = Intersect, neither = Add). Ignored
       mid-stroke, where Opt means "erase from this stroke". */
    void syncPendingMaskOp();
    QString developSubjectRefPath;
    class SubjectPredictor *subjectPredictor = nullptr;
    /* LENS PROFILE vs the AI mask guides. A profile that moves pixels (distortion, TCA)
       must be applied to every guide the masks are built from, or a mask lands where the
       uncorrected subject was. correctGuideForLens does that to a guide image;
       noteLensGeometry, called first by every ensure* builder, drops the image's cached
       references when its lens GEOMETRY changes (developLensGeomKeys: path -> the
       geometry the references were built under), so they rebuild. */
    void correctGuideForLens(WorkingImage &guide, const QString &fPath,
                             const EditParams &base) const;
    void noteLensGeometry(const QString &fPath, const WorkingImage &work,
                          const EditParams &base);
    QHash<QString, QString> developLensGeomKeys;
    /* AI "Select Sky" mask: a sky alpha matte (SkyMask store) built once per image by
       ensureSkyMask (skyseg.onnx + sky_segformer.onnx, lazily loaded). Keyed on path
       only. Twin of the Subject mask. */
    void ensureSkyMask(const QString &fPath, const WorkingImage &work,
                       const EditParams &base, int degrees);
    QString developSkyRefPath;
    /* Paint missed sky: the coverage of a Sky submask whose paramsJson holds strokes
       (SkyPaint store), after ensureSkyMask. The session keeps what the next stroke on
       the same photo reuses. */
    void ensureSkyFill(const QString &fPath, const WorkingImage &work,
                       const EditParams &base, int degrees, const QString &paramsJson);
    std::shared_ptr<SkyPaint::Session> developSkyPaint;
    class SkyPredictor *skyPredictor = nullptr;
    /* AI depth field (DepthMask store, Depth Anything V2 Small) built once per image by
       ensureDepthMask (depth_anything.onnx, lazily loaded). Keyed on path only. The "Depth
       Range" mask selects a [near,far] band of it (like Luminance Range over depth); Lens
       Blur blurs by it. */
    void ensureDepthMask(const QString &fPath, const WorkingImage &work,
                         const EditParams &base, int degrees);
    QString developDepthRefPath;
    /* The image whose depth-model download prompt was declined: asked at most once per
       image, as a Lens Blur drag re-emits depthWanted on every tick. */
    QString depthModelDeclinedPath;
    class DepthPredictor *depthPredictor = nullptr;
    /* The shapes behind the Lighting mask (LightMask store, a map of surface normals),
       built once per image and orientation by ensureLightMask (surface_shapes.onnx,
       lazily loaded). */
    void ensureLightMask(const QString &fPath, const WorkingImage &work,
                         const EditParams &base, int degrees);
    QString developShapeRefPath;
    class NormalPredictor *normalPredictor = nullptr;
    /* AI "Object Mask" (SAM 2): a PROMPTABLE brush mask. Two-phase, unlike the other AI masks:
       ensureObjectMask encodes the developed base ONCE per image (cached in objectMaskPredictor)
       then decodes the component's brush stroke (paramsJson) into an ObjectRef. Because the coverage
       DEPENDS on the brush, the ObjectRef is keyed by path + brush signature (objectRefKey), so
       several object masks on one image coexist. Lazily loads sam2_encoder/decoder.onnx. */
    void ensureObjectMask(const QString &fPath, const WorkingImage &work,
                          const EditParams &base, int degrees, const QString &paramsJson);
    /* Lazily load the predictor and ensure a SAM 2 encoder embedding covering normRoi
       (output-normalized) is cached (Phase 1). The guide is scaled so
       that ROI resolves at ~1024 px and only the ROI is encoded -- fine structure needs the
       resolution, and the encoder's input is a fixed 1024^2 either way. Outputs the FULL oriented
       guide dims (gw,gh) plus the encoded sub-rect within them. False + nothing cached on failure. */
    /* sam21: Object (SAM 2.1)'s encoder (Sam21Predictor, sam21* below) instead. */
    bool ensureObjectEncoder(const QString &fPath, const WorkingImage &work,
                             const EditParams &base, int degrees, const QRectF &normRoi,
                             int &gw, int &gh, QRect &crop, bool sam21 = false);
    QString developObjectImagePath;   // path whose encoder embedding is cached in objectMaskPredictor
    /* What that cached embedding actually covers, so ensureObjectEncoder can reuse it instead of
       paying the ~1s encode again: the output-normalized region requested, the full guide dims it
       was computed at, and the crop within them that was fed to the encoder. */
    QRectF developObjectRoi;
    int    developObjectGuideW = 0, developObjectGuideH = 0;
    QRect  developObjectCrop;
    class ObjectMaskPredictor *objectMaskPredictor = nullptr;
    /* Object (SAM 2.1): an Object submask with "model":"sam2.1s" (Develop/modelmask.h)
       decodes on SAM 2.1 small instead, with its own cached encode (same fields). */
    class Sam21Predictor *sam21Predictor = nullptr;
    QString sam21ImagePath;
    QRectF  sam21Roi;
    int     sam21GuideW = 0, sam21GuideH = 0;
    QRect   sam21Crop;
    /* The model masks (MaskTool::Model, Develop/modelmask.h): the coverage of
       one Model submask -- BiRefNet's subject, an EoMT scene part, a SAM 3 people part --
       registered in the Object Mask's store under modelRefKey (path + model + part).
       Each model's per-image answer is kept (modelMaskCache: one image, the last
       orientation), so a second part of the same model costs no second run. Synchronous
       on the GUI thread, as ensureSkyMask; the models load on first use. Renders blank,
       logged, without the trials or the model. */
    void ensureModelMask(const QString &fPath, const WorkingImage &work,
                         const EditParams &base, int degrees, const QString &paramsJson);
    std::shared_ptr<ModelMaskCache> modelMaskCache;      // defined in mainwindow.cpp
    QHash<QString, int> modelMaskDegrees;       // modelRefKey -> degrees it was built at
    QSet<QString> modelMaskFailed;              // modelRefKey|degrees that failed to build
    /* REFINE EDGE (EditScope::maskRefine; Develop/edgematte.h): a matting model re-solves
       the band around a mask's edge, a few seconds on edgeMattePool's one thread. Every
       render and overlay tick asks (ensureEdgeMatte); the newest request runs once the
       mouse is up and things are still, the loupe's chip shows its progress, and the
       image and overlay are rebuilt when it lands. An export makes its own on its render
       worker. onRefineEdgeWanted is the gesture that may offer the model's download. */
    bool ensureEdgeMatte(const QString &fPath, const std::shared_ptr<const WorkingImage> &work,
                         const EditParams &base, int degrees,
                         const QVector<MaskComponent> &components, float radius,
                         const QString &strokes);
    bool ensureEdgeMattes(const QString &fPath, const std::shared_ptr<const WorkingImage> &work,
                          const DevelopProperties::StackRenderJob &job, int degrees);
    void startEdgeMatte();
    void onEdgeMatteDone(const std::shared_ptr<EdgeMatteRequest> &q, const QString &why);
    void onRefineEdgeWanted();
    /* Outline the band Refine Edge works in with marching ants, or (false) stop: the
       feedback while its slider is dragged, since the refine itself waits for the
       release. Independent of the mask overlay, which may be hidden. */
    void updateRefineAnts(bool on);
    std::shared_ptr<struct RefineAntsMask> refineAnts;  // the mask being outlined, or null
    /* Build every reference the submasks sample (range, AI, embedded). Cached: a no-op
       once they are there. */
    void ensureMaskRefs(const QString &fPath, const WorkingImage &work,
                        const EditParams &base, int degrees,
                        const QVector<MaskComponent> &components);
    QThreadPool *edgeMattePool = nullptr;
    QTimer *edgeMatteTimer = nullptr;           // starts the worker once things settle
    QTimer *edgeMatteTick = nullptr;            // refreshes the chip's percentage
    std::shared_ptr<EdgeMatteRequest> edgeMatteJob;              // running, or null
    QList<std::shared_ptr<EdgeMatteRequest>> edgeMatteWanted;    // since it started
    QSet<QString> edgeMatteFailed;              // requests not to try again
    QString edgeModelDeclinedPath;              // download refused on this image
    bool edgeModelAsking = false;               // the download question is on its way
    /* SEGMENTER (Utilities/segmenter.h): SAM 2 finds the objects in the image -- a few
       seconds, on segmenterJob's thread, once per image + orientation (segmenterKey) --
       and the result is cached here and handed to ImageView, whose clicks build the
       submask's outlines. Those outlines are all a render needs: ensureSegmenterMask
       rasterizes them and snaps them to the photo, no model involved.

       startSegmenter is idempotent and cheap once the objects are known or being found,
       which is what lets it be called from every maskEditBegin and render tick while the
       tool is open (segmenterWanted) -- the only way to catch the working image landing
       after the tool was opened. One search at a time: a different image's request
       cancels the run and onSegmenterDone starts the wanted one. */
    void startSegmenter();
    void onSegmenterDone(const QString &key, std::shared_ptr<const Segmenter::Segmentation> r,
                         const QString &error);
    void onSegmenterProgressTick();
    void segmenterNote(const QString &panel, const QString &canvas);
    QString segmenterKey(const QString &fPath, int degrees) const;
    /* The developed, output-oriented, UNCROPPED frame at longEdge -- what SAM 2 is shown,
       and (larger) what the outlines are snapped to. */
    QImage segmenterGuideImage(const QString &fPath, const WorkingImage &work,
                               const EditParams &base, int degrees, int longEdge);
    void ensureSegmenterMask(const QString &fPath, const WorkingImage &work,
                             const EditParams &base, int degrees, const QString &paramsJson);
    /* The coverage of one Embedded submask: the camera's matte read from the file
       (Develop/embeddedmask.h), rotated to the output orientation and registered in the
       Object Mask's store under embeddedRefKey. No model, ~10 ms; rebuilt when the
       orientation changes (embeddedMaskDegrees). */
    void ensureEmbeddedMask(const QString &fPath, const QString &paramsJson);
    QHash<QString, int> embeddedMaskDegrees;    // embeddedRefKey -> degrees it was built at
    QSet<QString> embeddedMaskFailed;   // embeddedRefKeys whose matte did not decode
    Segmenter::Job *segmenterJob = nullptr;
    QTimer *segmenterProgressTimer = nullptr;
    QHash<QString, std::shared_ptr<const Segmenter::Segmentation>> segmenterCache;
    QStringList segmenterCacheOrder;            // oldest first; capped at 3 images
    bool    segmenterWanted = false;            // a Segmenter submask is open
    QString segmenterWantKey;                   // ... on this image + orientation
    bool    segmenterModelDeclined = false;     // download refused this tool session
    QImage  developSegmenterGuide;              // ensureSegmenterMask's snap guide
    QString developSegmenterGuideKey;
    Preferences *pref = nullptr;
    StressTest *stressTest;
    QFrame *embelFrame;
    Embel *embel;
    InfoString *infoString;
    PropertyEditor *propertyEditor;
    QHeaderView *headerView;
    CompareImages *compareImages;
    MetaRead *metaRead;
    ScrollVerify *scrollVerify = nullptr;
    /*  Which drives are mounted, and when that changes. Utilities/volumemonitor.h. */
    VolumeMonitor *volumeMonitor = nullptr;
    /*  Paths whose row was cleared by MW::refreshStaleRows and not yet re-committed. The
        commit happens in folderChangeCompleted, which otherwise skips a hydrated catalog
        scope entirely -- these are the only rows in it the index has anything to learn
        from. */
    QSet<QString> staleRecommit;
    /*  Paces drainStaleRecommit while staleRecommit is non-empty. Single-shot and
        re-armed by the drain itself, so it stops as soon as the set is discharged. */
    QTimer *staleRecommitTimer = nullptr;
    /*  Consecutive drains that committed nothing while rows were still pending. Bounds
        the retry; see MW::drainStaleRecommit. */
    int staleRecommitAttempts = 0;
    /*  Master path -> ms since epoch of Winnow's last write to it or its sidecar
        (restampCatalogAfterOwnWrite). refreshStaleRows treats a stale verdict within
        kOwnWriteGraceMs of one as ours. */
    QHash<QString, qint64> ownSidecarWriteMs;
    static constexpr qint64 kOwnWriteGraceMs = 5000;
    /*  Paths MW::checkBlankRows has already reported this session (once each). */
    QSet<QString> blankRowsReported;
    Thumb *refreshThumb = nullptr;    // lazily created; refreshes a single icon after in-place replace
    ImageCache *imageCache;
    InfoView *infoView;
    Ingest *backgroundIngest = nullptr;
    IngestDlg *ingestDlg;
    /* Export: one engine + one preset store shared by the Develop export, the no-dialog
       preset export and File > Save Preview as. Created lazily by prepareExport(). */
    ImageExporter *imageExporter = nullptr;
    ExportPresets *exportPresets = nullptr;
    QMenu         *developExportPresetMenu = nullptr;
    QMenu         *developScopesMenu = nullptr;
    QMenu         *developNewLayerMenu = nullptr;   // addNewLayerMenus fills it
    QMenu         *developMaskMenu = nullptr;
    QMenu         *developLayerMenu = nullptr;
    LoadUsbDlg *loadUsbDlg;
    AboutDlg *aboutDlg;
    WorkspaceDlg *workspaceDlg;
    PreferencesDlg *preferencesDlg = nullptr;
    UpdateAppDlg *updateAppDlg;
    QNetworkAccessManager *updateNetManager = nullptr;
    bool isUpdatingApp = false;         // an update is downloading / installing
    ZoomDlg *zoomDlg = nullptr;
    QTimer *slideShowTimer;
    QTimer *resetTimer;
    QTimer *memoryWatchdog = nullptr;
    void memoryWatchdogTick();
    bool memoryDialogActive = false;
    bool memoryThrottleActive = false;  // ImageCache decode throttle engaged (pressure)
    QWidget *folderDockEmptyWidget;
    QWidget *favDockEmptyWidget;
    QWidget *filterDockEmptyWidget;
    QWidget *metadataDockEmptyWidget;
    QWidget *embelDockEmptyWidget;
    QWidget *thumbDockEmptyWidget;
    QVBoxLayout *imageViewContainer;
    Stack *meanStack;

    QStandardItemModel *imageModel;

    /* Pick/reject click.  Created on demand by playPickClick() and released a few
       seconds after the last play.  Qt 6.11 keeps a QSoundEffect's audio stream
       running for as long as a source is set, and on macOS a running stream crashes
       when its output device disconnects (Bluetooth headphones, device switch).
       See 2.13.6 in notes/Documentation.md. */
    QSoundEffect *pickClick = nullptr;
    QTimer *pickClickReleaseTimer = nullptr;
    float pickClickvolume = 0.25;
    void playPickClick();

    QHash<QString, bool> stopped;
    bool allIdle() const;

    // focus stack
    QPointer<FS> fsPipeline;   // current running pipeline (null when inactive)
    QThread *fsThread;

    // slideShow counter
    int slideCount = 0;
    bool prevUseImageCache = true;
    /*  MW::slideShowSyncFolders: each loaded folder's last-seen modified time, and the
        dm->folderListGen they were taken under (a different folder set re-baselines). */
    QHash<QString, QDateTime> slideShowFolderStamps;
    quint64 slideShowFolderGen = 0;
    bool slideShowFolderStampsValid = false;
    /*  The show was started by S in Develop mode: it ran in Preview (a slideshow never
        develops) and goes back to Develop when it stops. See MW::slideShow. */
    bool slideShowLeftDevelop = false;
    /*  Random order: the next kSlideShowAhead slides, picked in advance and shown in
        this order, and their decoded images (MW::slideShowFillRandomAhead), since the
        ImageCache is off in random order. The serial drops a superseded decode. */
    QStringList slideShowRandomAhead;
    QHash<QString, QImage> slideShowPrefetched;
    QSet<QString> slideShowPrefetchedDev;       // prefetched from the devPreview
    QHash<QString, quint64> slideShowPrefetchSerial;
    quint64 slideShowPrefetchCounter = 0;
    /*  The devPreviews the show queued for its next slides (MW::slideShowBuildAhead),
        so the ones it has passed can be dropped from the build queue again. */
    QSet<QString> slideShowDevPreviewAhead;
    /*  Slides read ahead: random picks prefetched, and devPreviews queued (both orders;
        the ImageCache reads further ahead than this in sequential order). */
    static constexpr int kSlideShowAhead = 5;
    /*  A slide is not shown before its picture is ready (MW::slideShowTick): the current
        one stays up, polled every kSlideShowWaitPollMs, for at most kSlideShowMaxWaitMs.
        slideShowWaitingFirst: the first slide is waiting, under a "Prefetching" popup;
        slideShowStartMsg is the start popup shown once it is up. */
    QTimer *slideShowWaitTimer = nullptr;
    QElapsedTimer slideShowWaitClock;
    bool slideShowWaitingFirst = false;
    QString slideShowStartMsg;
    static constexpr int kSlideShowWaitPollMs = 150;
    static constexpr int kSlideShowMaxWaitMs = 30000;

    // used in visibility and focus setting for docks
    enum {SetFocus, SetVisible} dockOption;

    QString prevScreenName;                 // the monitor being used be winnow
    QPoint prevScreenLoc = QPoint(-1,-1);   // the centroid of Winnow window in monitor
    qreal prevDevicePixelRatio = -1;

    // QList<QWidget*> openWindows;
    QList<QPointer<QWidget>> openWindows;
    QPointer<FindDuplicatesDlg> findDuplicatesDlg;     // modeless; one at a time
    QList<QPointer<QScrollArea>> shortcutsWindows;   // open Shortcuts help, for live font updates

    bool ignoreDockResize;
    bool wasThumbDockVisible;
    bool workspaceChange;
    bool isUpdatingState;
    bool embelDockTabActivated;

    bool isFilterChange = false;        // prevent fileSelectionChange
    bool iconRangeSettleQueued = false; // one pending scheduleIconRangeSettle at a time
    bool iconReorderResyncQueued = false; // one pending resyncIconLoaderAfterReorder
    bool followCurrentQueued = false;     // one pending followCurrentAfterReorder
    std::shared_ptr<QElapsedTimer> timelineClock;   // set by startCentralTimeline (probe)

    bool simulateJustInstalled;
    bool isSettings = false;
    /* First launch of a newer version than lastRunVersion (MW::checkVersionChange):
       the What's new notice is shown and the catalog prompt waits for a later session,
       so an updated Winnow opens exactly as the user left it. */
    bool isFirstRunAfterUpdate = false;
    /* The Windows installer repaired a broken install (recovery.ini, see
       MW::applyInstallRecovery): this launch starts in Folders / Browse with every side
       open instead of the saved layout. */
    bool isRecoveryLaunch = false;
    void checkVersionChange();
    void applyInstallRecovery();
    /* Preferences "Test factory settings" is running: settings.ini is a
       fresh one and the user's own waits in the test backup for "Restore my settings"
       (MW::applyPendingSettingsReset). */
    bool isFactorySettingsTest = false;
    // bool isStressTest;
    int stressSecToGoInFolder;
    bool hasGridBeenActivated;
//    bool isSlideshowPaused;
    bool isSlideShowHelpVisible;

    bool isLeftMouseBtnPressed = false;
    bool isMouseDrag = false;

    bool isZoomDlgVisible = false;

    bool ignoreAddThumbnailsDlg = false;

    bool sortMenuUpdateToMatchTable = false;

    QString imageCacheFilePath;

    bool newScrollSignal;           // used for scroll signal delay in case many/sec
    QTimer *metadataCacheScrollTimer;

    int prevCentralView;
    QString mouseOverFolderPath;        // current mouseover folder in folder dock used
                                    // in context menu to eject usb drives
    // the image right-clicked in thumbView (MW::eventFilter); cleared when Go opens
    QString contextThumbPath;

    QString rating = "";
    QString colorClass = "";
    bool isPick;
    bool isReject;

    QString folderDockTabText;
    QString folderDockTabRichText;
    QString favDockTabText;
    /*  GUI stall watchdog state -- see MW::armGuiStallWatchdog. Data members, so NOT in a
        slots section: moc rejects those with "Not a signal or slot declaration". */
    QTimer *guiStallTimer = nullptr;
    qint64 guiStallLastMs = 0;
    QElapsedTimer guiStallClock;
    /*  [PERF] click-to-loaded for a switch INTO the catalog, started in MW::setScope and
        read at the end of MW::folderChanged. Compares a switch from a loaded folder with
        the one at startup. */
    QElapsedTimer catalogSwitchClock;
    /*  Current-image watchdog state -- see MW::loupeWatchdog. */
    QTimer *loupeWatchTimer = nullptr;
    QString loupeWatchKey;
    int loupeWatchTries = 0;
    static constexpr int kLoupeWatchMs = 1000;
    static constexpr int kLoupeWatchMaxTries = 5;

    QString filterDockTabText;
    QString catalogDockTabText;
    QString keywordsDockTabText;
    QString collectionsDockTabText;
    QString queriesDockTabText;
    QString placesDockTabText;
    QString metadataDockTabText;
    QString embelDockTabText;
    QString developDockTabText;
    QString historyDockTabText;
    QString thumbDockTabText;

    QStringList dockTextNames;
    QList<QTabBar*> dockTabBars;
    //QList<RichTextTabBar*> dockRichTextTabBars;

    void createEmbel();
    void createDocks();
    void createFolderDock();
    void createFavDock();
    void createFilterDock();
    void createCatalogDock();
    void createKeywordsDock();
    void createCollectionsDock();
    void createModuleDock();
    void createTitleModeBar();
    QWidget *buildSourcePair(QWidget *parent, QToolButton *&libraryBtn,
                             QToolButton *&foldersBtn, QLabel **separator);
    QWidget *buildVersionPair(QWidget *parent, QToolButton *&mastersBtn,
                              QToolButton *&allBtn);
    void syncSourceButtons();
    /*  Build one row of workflow buttons (Browse ... Map) into `layout`, filling
        `btns` (indexed by Workflow) and, when `separators` is given, putting a " | "
        label between them. Shared by the Module dock and the (hidden)
        status-bar switcher so both trigger the same actions. */
    void buildWorkflowButtons(QHBoxLayout *layout, QList<QToolButton *> &btns,
                              QList<QLabel *> *separators);
    /*  The Module dock's look (Library | Folders and the modes, both styled by
        MW::styleWorkflowSwitcher): the
        selected option in G::selectedOptionColor (bold when boldSelected), the others in
        the default text color. fontPt <= 0 leaves the font size alone; vPad is the
        buttons' top and bottom padding in px. */
    QString segmentedOptionCss(int fontPt, bool boldSelected = true, int vPad = 1) const;
    /*  A vocabulary node was renamed or re-parented: retag every catalogued image
        that carries the old path, without asking. The model has already changed the
        NAME; this is only about the files. */
    void keywordPathChanged(const QString &oldPath, const QString &newPath);
    /*  Repaint the dock from the current selection -- the tags and the tree's dots.
        Cheap and guarded on the dock being visible; it ships off. */
    void refreshKeywordsDock();
    /*  Enable the keyword list's Tag and Filter buttons for the selected keywords and
        images, with the reason in the tooltip when one is greyed. */
    void updateKeywordListButtons();
    /*  Coalesced refresh for selectionChanged, which a rubber band emits per row. */
    void scheduleKeywordsDockRefresh();
    /*  Ask KeywordSuggester for the current image's suggestions -- only when the current
        image changed, unless force (a keyword was added, a suggestion dismissed, a new
        model learned). */
    void requestKeywordSuggestions(bool force = false);
    bool keywordsDockRefreshPending = false;
    /*  Coalesced keyword-count refresh for the dock becoming visible -- see
        MW::scheduleKeywordCountsRefresh. */
    void scheduleKeywordCountsRefresh();
    bool keywordCountsRefreshPending = false;
    /*  One pending restart at a time -- see MW::rebuildAbortedFilters. NOT in the
        private slots block above: a plain member there is moc'd as a slot declaration
        and the build fails with "Not a signal or slot declaration". */
    bool filterRebuildPending = false;
    /*  Consecutive aborted-rebuild retries, capped so a chain of full rebuilds cannot
        become a minute of apparent idleness. Cleared by filterBuildCompleted. */
    int filterRebuildAttempts = 0;
    /*  Launched into the Keywords workflow: focus the Keywords filters again when the
        first filter build completes, since the build fills the category after the
        layout was applied. */
    bool focusKeywordsFiltersAfterBuild = false;
    /*  Load the vocabulary if it is not loaded yet. Called from EVERY route by which the
        dock can become visible, because there are several and only one of them used to
        do it. Retries rather than latching: see the definition.
        withCounts = false for a caller that is about to change the counts itself. */
    void ensureKeywordVocabLoaded(bool withCounts = true);
    void keywordsDockVisibilityChange(bool visible);
    /*  Tag specific image PATHS (dropped on a keyword node) rather than the selection. */
    void applyKeywordToPaths(const QString &keywordPath, const QStringList &imagePaths);
    /*  Merge an unfiled keyword BRANCH from the Filters panel into the keyword list,
        tails and all. The one operation neither the drag nor KeywordVocab's own merge
        could do -- see the definition. */
    void mergeUnfiledKeyword(const QString &unfiledPath);
    /*  What retagKeywordPath does to oldPath and the paths beneath it. Rename: both are
        re-prefixed to newPath. Remove: both are dropped, and newPath is ignored. */
    enum class RetagMode { Rename, Remove };
    /*  Rewrite oldPath to newPath on every image carrying it or anything beneath it,
        optionally restricted to one folder. Driven from the CATALOG, so it reaches
        images the datamodel has never loaded. Returns how many files were written. */
    int retagKeywordPath(const QString &oldPath, const QString &newPath,
                         const QString &folder = QString(),
                         RetagMode mode = RetagMode::Rename);
    /*  "Delete keyword" > Remove: take path and everything beneath it off every
        catalogued image. */
    void removeKeywordEverywhere(const QString &path);
    /*  TIDY FLAT KEYWORDS: open the review list of every depth-1 keyword the catalog
        holds, then carry out what the user approved. See Dialogs/keywordtidydlg.h for
        what a flat keyword and an unfiled branch are, and why the list is reviewed
        rather than applied. */
    void tidyKeywords();
    /*  Carry out an approved tidy: ONE pass over the affected images, applying every
        move and removal at once. vocabFold is the folded vocabulary the review was
        built against, so the apply walks the same images. Returns how many files were
        written. */
    int applyKeywordTidyPlan(const QList<KeywordTidyAction> &plan,
                             const QSet<QString> &vocabFold);
    /*  An image's keywords have been written to its file: put the new lists into the
        MODEL if the row is loaded, and into the INDEX either way. Shared by the retag
        and the tidy, which differ in what they compute and not at all in how the result
        is published. */
    void publishKeywordWrite(const CatalogRow &r, const QStringList &subject,
                             const QStringList &hierarchical);
    /*  EDIT > UNDO OF CATALOG-WIDE KEYWORD REWRITES (Undo plan P4). Every rewrite --
        retag, remove everywhere, tidy, audit fixes -- writes each file through
        rewriteKeywords (writeKeywordsToSidecar, then publishKeywordWrite when written
        or publishAlways), which logs the file's old and new lists while a rewrite is
        open. endKeywordRewrite pushes the log as one step; applyKeywordRewrite writes
        it back. Nestable: the outermost begin/end owns the step. */
    bool rewriteKeywords(const CatalogRow &r, const QStringList &subject,
                         const QStringList &hierarchical, bool publishAlways = true);
    void beginKeywordRewrite();
    void endKeywordRewrite(const QString &what);
    void applyKeywordRewrite(const QList<KeywordRewrite> &log, bool undo);
    int keywordRewriteDepth = 0;
    std::shared_ptr<QList<KeywordRewrite>> keywordRewriteLog;
    /*  AUDIT KEYWORDS: open the review (Dialogs/keywordauditdlg.h) of images whose
        keywords do not match how they look, compared with the user's own keyworded
        images (Utilities/visualaudit.h). */
    void auditKeywords();
    /*  Write the changes the user approved in the audit -- per image, the keywords to
        remove and add -- from the CATALOG rows, so unloaded images are reached. Returns
        files written; failed receives the ones that could not be (offline, read-only). */
    int applyKeywordAuditFixes(const QVector<KeywordAuditDlg::Fix> &fixes, int &failed);
    void createMetadataDock();
    void createThumbDock();
    void createEmbelDock();
    void createDevelopDock();
    void createHistoryDock();
    QTabBar* tabifiedBar();
    bool isDockTabified(QDockWidget *dock);
    QString dockTabToolTip(const QString &tabText);
    void tabBarAssignRichText(QTabBar *richTextTabBar);
    bool tabBarContainsDocks(QTabBar *tabBar);
    bool isSelectedDockTab(QDockWidget *dock);
    /*  Which panel is the front tab in each tab group, per workspace, so returning to a
        workspace comes back to the panel last used there rather than the one that
        happened to be front when the layout was captured (see MW::frontDockTabs). */
    QStringList frontDockTabs();
    void rememberDockTabSelection(const QString &wsName);
    void restoreDockTabSelection(const QString &wsName);
    QHash<QString, QStringList> frontDockTabsByWorkspace;
    /*  Set by Reset Winnow defaults around its invokeWorkspace: drop the remembered front
        tabs of the workspace being applied, so it comes back with the captured ones. */
    bool isFrontDockTabsReset = false;
    void updateDockTabGraphics(QTabBar *tabBar);   // responsive text/graphic dock tab titles
    void scheduleDockTabUpdate();                  // deferred re-eval of all dock tab bars
    void moveDroppedDockLast();  // a dock dropped into a tab group lands last
    QDockWidget* dockForTabText(const QString &tabText);
    QHash<quint64, QString> dockTabTitleByKey;     // QMainWindow tab key -> dock title (learned)
    QHash<QString, int> dockTabTextWidthByTitle;   // dock title -> its tab width in TEXT mode (learned)
    void folderDockVisibilityChange();
    void embelDockActivated(QDockWidget *dockWidget);
    void embelDockVisibilityChange();
    void developDockVisibilityChange();
    void historyDockVisibilityChange();
    /* The Develop action-row Preset button reads as a checked toolbutton while the
       Presets SECTION is open in the front tab. A TABIFIED dock keeps isVisible() == true
       when a sibling tab is selected, so visibilityChanged alone cannot see a tab switch
       -- this is called from there AND from tabifiedDockWidgetActivated /
       showPresetsDock / the panel's presetsExpandedChanged. */
    void updateDevelopPresetBtn();

public:
    // dock collapse/expand area-scoped helpers (used by DockTitleBar context menu)
    QList<DockWidget*> docksInArea(Qt::DockWidgetArea area) const;
    void collapseDocksInArea(Qt::DockWidgetArea area);
    void expandDocksInArea(Qt::DockWidgetArea area);
    void setDockSoloModeForArea(Qt::DockWidgetArea area, bool on);
    bool dockSoloModeForArea(Qt::DockWidgetArea area) const;
    void enforceDockSoloMode(DockWidget *justExpanded);
    void applyDockCollapseState();   // restores per-dock collapsed flag from QSettings
    /*  Thumbnail right-click "Scan selection": greys the item with its reason, or
        enables it. Called by IconView as its context menu opens, since whether a catalog
        scan can run changes without a selection change. */
    void syncScanSelectionAction();
private:
    QHash<Qt::DockWidgetArea, bool> m_dockSoloMode;
    void updateState();
    void deleteViewerImage();
    // actions
    void addMenuSeparator(QWidget *widget);
    void createActions();
    void createFileActions();
    void createIngestActions();
    void createEditActions();
    void createGoActions();
    void createFilterActions();
    void createSortActions();
    void createUtilActions();
    void createViewActions();
    void createWindowActions();
    void createHelpActions();
    void createMiscActions();
    void createBookmarks();
    void createLinearMetaRead();
    void createMetaRead();
    void createCatalogScanner();
    void createImageCache();
    void createCentralWidget();
    void createCompareView();
    void createDataModel();
    void createFilterView();
    void createFSTree();
    void createImageView();
    void createVideoView();
    void createInfoView();
    void createInfoString();
    // menus
    void createMenus();
    void createFileMenu();
    void createIngestMenu();
    void createEditMenu();
    void createGoMenu();
    void createFilterMenu();
    void createSortMenu();
    void createSlideShowActions();
    void createDevelopMenu();
    void createUtilMenu();
    void createViewMenu();
    void createWindowMenu();
    void createHelpMenu();
    void createMainMenu();
    void createMainContextMenu();
    void createFSTreeContextMenu();
    void createBookmarksContextMenu();
    void createFiltersContextMenu();
    void createInfoViewContextMenu();
    void createThumbViewContextMenu();
    void createFocusStackMenu();
    void createImageMergeMenu();
    void createEmbellishMenu();

    void createTableView();
    void createThumbView();
    void createGridView();
    void createSelectionModel();
    void createSelection();
    void createStatusBar();
    int availableSpaceForProgressBar();
    void updateProgressBarWidth();
    /* Gate the cache progress rows (ImageCache + MetaRead) as a group, honoring
       the "Show caching progress" preference. */
    void setCacheProgressEnabled(bool on);
    void updateStatusBar();
    void createMessageView();
    void createPreferences();
    void createStressTest();
    void createAppStyle();
    void setupCentralWidget();
    void initialize();
    void migrateOldSettings();
    /* Factory reset (buttons at the bottom of PreferencesDlg).  request writes the step for the next
       launch and restarts Winnow; apply carries it out before settings.ini is opened.
       Steps: "reset", "test" (factory settings, own kept aside), "restore". */
    void requestSettingsReset(const QString &step);
    void applyPendingSettingsReset();

    /* FACTORY SETTINGS (the "Factory settings" section of MW::loadSettings).  Each
       factory value is keyed by its QSettings key.  factorySetting takes the value tuned
       by a factory test (factoryOverrides, from Settings/factory.ini) or else the code
       value, records both (every launch, so a factory test can compare against them) and
       assigns it when apply (a new user). */
    QHash<QString, QVariant> factoryOverrides;
    QMap<QString, QVariant> factoryValues;          // key -> factory value now
    QMap<QString, QVariant> factoryCodeValues;      // key -> value in code
    template <typename T>
    void factorySetting(T &var, const QString &key, const std::type_identity_t<T> &code,
                        bool apply)
    {
        const T v = factoryOverrides.contains(key)
                  ? factoryOverrides.value(key).template value<T>() : code;
        factoryCodeValues.insert(key, QVariant::fromValue(code));
        factoryValues.insert(key, QVariant::fromValue(v));
        if (apply) var = v;
    }
    QString factoryOverridesPath(bool *inSourceTree = nullptr) const;
    void loadFactoryOverrides();
    bool saveFactoryOverrides(const QStringList &keys, QString &path, QString &err);
    int confirmRestoreAndFactory(QWidget *parent);   // 0 cancel, 1 ok, -1 nothing changed
    void migrateSortColumnLayout();
    void migrateInfoFieldNames();
    void setupPlatform();
    void recoverGeometry(const QByteArray &geometry, RecoverGeometry &r) const;
    void checkRecoveredGeometry(const QRect &availableGeometry, QRect *restoredGeometry,
                               int frameHeight);
    void setfsModelFlags();
    void removeDeprecatedSettings();
    void writeSetting(QString key, QVariant value);
    void writeSettings();
    bool loadSettings();
    void loadShortcuts(bool defaultShortcuts);
    /* Build the Develop mode local shortcut table (key -> action).  Called at the end of
       loadShortcuts, once every action exists. */
    void loadDevelopShortcuts();
    /* Develop mode shortcut arbiter, called from eventFilter on QEvent::ShortcutOverride.
       Returns true when it has consumed the key. */
    bool developShortcutIntercept(QEvent *event);
    bool thumbViewHasFocus() const;     // the selection keys' gate in Develop mode
    /* Grey the Develop menu's mode-local items outside Develop mode (aboutToShow). */
    void syncDeveloperTestMenu();
    void syncDevelopMenuEnabled();
    /* Last global / Last + masks: enabled in Develop with an earlier edited image to
       take from; the tooltip names it, or says why there is none. */
    void syncDevelopLastActions();
    void startLog();
    void closeLog();
    void clearLog();
    void startErrLog();
    void closeErrLog();
    void trimErrLog(QFile &errorLog, int daysToKeep);

    bool isValidPath(QString &path);
    QString getSelectedPath();

    // located in fileoperations.cpp
    void copyFiles();
    void pasteFiles(QString folderPath = "");
    void shareFiles();
    void copyFolderPathFromContext();
    void copyImagePathFromContext();
    void renameSelectedFiles();
    /*  THE ONE PIPELINE for changing the loaded datamodel on the fly (fileoperations.cpp).
        insertFiles, refresh and refreshAfterRemoval are thin callers; see the definition
        for the order and why it is fixed. reconcileDisk also diffs the loaded folders
        against the disk (DataModel::refresh) -- the menu Refresh, not a known change. */
    void applyModelChange(const QStringList &added, const QStringList &removed,
                          const QString &src, bool reconcileDisk = false);
    /*  VERSIONS (virtual copies) in the grid (Main/mwversions.cpp). reconcileVersionRows
        adds and drops version rows to match the versions the masters' sidecars list
        (DataModel::versionRowChanges) and refills the rest; it runs once when a load
        completes and, coalesced, whenever a master is re-read after it. The expand
        calls record the collapse state on the proxy and re-filter through filterChange.
        atLoadEnd is MW::metadataComplete's call, which is itself the "load finished"
        signal the other callers are gated on. */
    void reconcileVersionRows(const QString &src, bool atLoadEnd = false);
    void scheduleVersionReconcile();
    void setVersionsExpanded(const QString &masterKey, bool expanded);
    void toggleVersionsExpanded(const QString &key);
    void setShowAllVersions(bool show);
    /*  The Module dock's Masters | All pair. Masters is the outermost scope:
        SortFilter::mastersOnly hides every version row, under any filter (persisted
        as "versionMastersOnly"). All lifts it and shows every row. A badge click
        or Show All Versions under Masters lifts it too; syncVersionModeButtons pushes
        the state back to the buttons. */
    void setVersionMastersOnly(bool on);
    void syncVersionModeButtons();
    bool versionReconcilePending = false;
    /*  The version operations (Edit > Versions, the thumbnail context menu). All
        write the master's sidecar (Metadata/versions.h) and then bring the grid in line;
        none ever touches the image file. */
    void newVersion();
    void renameVersion();
    void deleteVersion();
    void deleteVersionRecords(const QStringList &keys, bool confirm = true);
    void setVersionAsMaster();
    /*  EDIT > UNDO OF THE VERSION OPERATIONS (Main/mwversions.cpp). A version taken away
        -- deleted, or a New Version undone -- is snapshotted whole first: record with
        its preview, saved History, loupe preview and collections. */
    QList<VersionSnapshot> snapshotVersions(const QStringList &keys);
    bool removeVersions(const QStringList &keys, const QString &src);
    void restoreVersions(const QList<VersionSnapshot> &snaps);
    bool setVersionName(const QString &key, const QString &name);
    bool swapVersionWithMaster(const QString &key);
    void rereadLoadedMasters(const QStringList &masters, const QString &src);
    void syncVersionsMenu();
    void rereadVersionMasters(const QStringList &masters, const QString &src);
    void writeVersionValues(const QStringList &versionKeys);
    /*  Writes the display number of every catalogued version that has none yet into
        its sidecar and the catalog, once a session after the first load. */
    void storeVersionNumbers();
    bool versionNumbersStored = false;      // storeVersionNumbers ran this session
    void selfTestNavigate();            // WINNOW_SELFTEST_NAV, Main/selftestnav.cpp
    void insertFiles(QStringList fPaths);
    void deleteSelectedFiles();
    void deleteRejectedFiles();
    void deleteFiles(QStringList paths);
    /*  EDIT > UNDO OF FILE OPERATIONS (Main/mwfileundo.cpp). The trash is the undo
        buffer: a delete keeps where each file went and what the stores purged. */
    QList<TrashedImage> keepForTrashUndo(const QStringList &paths);
    bool trashForUndo(QList<TrashedImage> &items);
    bool restoreTrashed(const QList<TrashedImage> &items);
    void showRestoredFiles(const QStringList &paths, const QString &src);
    void recordTrashStep(const QString &what, const QList<TrashedImage> &kept,
                         const QHash<QString, QList<QPair<QString, QString>>> &inTrash);
    void recordNewFilesStep(const QString &what, const QStringList &paths);
    void renameModelRow(const QString &oldPath, const QString &newPath);
    bool applyFileRenames(const QList<QPair<QString, QString>> &renames);
    bool relocateImages(const QList<QPair<QString, QString>> &moves, bool copy,
                        const QString &src);
    /*  The model and Library tail of a move or copy onto a Folders row, shared with its
        undo: moved -> added (parallel), removed = destination rows overwritten. */
    void afterImagesRelocated(const QStringList &moved, const QStringList &added,
                              const QStringList &removed, bool copy, const QString &src);
    /*  Thumbnails dropped on a Filters Folders row (Library scope): confirm, move (or,
        with copy, copy) each image and its sidecars into folder, then refresh the model
        and the filters. rowKeys are the dragged rows, to name a version dragged without
        its master. */
    void moveImagesToFolder(const QStringList &paths, const QStringList &rowKeys,
                            const QString &folder, bool copy = false);
    /*  The context menu of a Filters Folders row in the Library
        (Filters::addFolderActions): rename the folder in place, move it under a folder
        the user picks, or send it to the trash. Rename and move go through
        relocateLibraryFolder. */
    void renameLibraryFolder(const QString &folder);
    /*  A Library Folders row's "New folder inside...": make an empty folder in parent
        and show it in the Folders tree so images can be dragged onto it. */
    void newLibraryFolder(const QString &parent);
    void moveLibraryFolder(const QString &folder);
    void trashLibraryFolder(const QString &folder);
    /*  A Library Folders row's Scan: catalog scan of folder and its subfolders only.
        catalogScanBlockedReason greys the menu item with its reason. */
    void scanLibraryFolder(const QString &folder);
    QString catalogScanBlockedReason(const QString &folder) const;
    /*  Thumbnail right-click "Scan selection": a catalog scan of the folders holding the
        selected images, each folder only (not its subfolders). scanSelectionFolders
        returns those folders (normalized, unique) that the catalog scope admits;
        scanSelectionBlockedReason says why the scan cannot run, or is empty; it walks
        the selection for its folders (into *folders) only once the cheap checks pass. */
    void scanSelection();
    QStringList scanSelectionFolders() const;
    QString scanSelectionBlockedReason(QStringList *folders = nullptr) const;
    /*  Rename or move a Library folder from -> to on disk, then carry everything keyed
        on its paths (FileOps::onFolderMoved), the scope table rows, bookmarks and the
        loaded rows. verb ("Rename" / "Move") words the messages. */
    bool relocateLibraryFolder(const QString &from, const QString &to,
                               const QString &verb);
    void deleteFolder();
    // the body of deleteFolder, for a path already chosen
    void deleteFolderPath(const QString &dirToDelete);
    void deleteAllImageMemCard(QString rootPath, QString name);
    void eraseMemCardImages();
    void eraseMemCardImagesFromContextMenu();

    bool removeDirOp(QString dirToDelete);
    void addBookmark(QString path);
    void populateWorkspace(int n, QString name);
    void syncWorkspaceMenu();
    /* The Workspace menu text for a workspace: the name, plus " *" when the workspace
       restores the window position and size (WorkspaceData::isGeometryIncluded). */
    QString workspaceMenuName(const WorkspaceData &w) const;
    void syncEmbellishMenu();
    void getSubfolders(QString fPath);
    QString getPosition();
    QString getZoom();
    /*  MW::isPreviewCacheFolderLoaded's answer and the dm->folderListGen it was for.
        Here, not beside that function: it is declared under slots:, and a data member
        there fails AUTOMOC. */
    mutable bool previewCacheLoadedAnswer = false;
    mutable quint64 previewCacheLoadedGen = ~quint64(0);
    QString getPicked();
    /*  Rating / label edits: refilter only when a sort or active filter reads the column;
        otherwise just repaint the visible thumbnails. See the definitions. */
    bool editNeedsRefilter(int column);
    void repaintIconViews();
    /*  getPicked's count over the FILTERED rows, and what it was counted against. See
        the definition: with a filter active the count can only be had by a walk, so it
        is walked once per change rather than once per status refresh. */
    int pickedSfCount = 0;
    quint64 pickedSfGen = ~quint64(0);
    int pickedSfInstance = -1;
    int pickedSfRows = -1;
    QString getRawRendered();
    // the current image's size after its develop crop; the file's size if undeveloped
    QString getCroppedDimensions();
    bool cropStatusPending = false;     // coalesces live crop drags into one updateStatus
    /* Which picture of the current image is on screen: "Preview" (the camera's embedded
       preview), "Original" (the file itself, or Develop's Before) or "Developed". */
    QString getPictureShown();
    QString getSelectedFileSize();
    double macActualDevicePixelRatio(QPoint loc, QScreen *screen);
    bool isFolderValid(QString fPath, bool report, bool isRemembered = false);
    void addRecentFolder(QString fPath);

    QRect testR;

    qulonglong memoryReqdForPicks();
    qulonglong memoryReqdForSelection();

    FocusPointTrainer *focusPointTrainer = new FocusPointTrainer;

    void fitDiagnostics(QDialog *dlg, QTextBrowser *textBrowser);
    void diagnosticsAll();
    void diagnosticsCurrent();
    QString diagnostics();
    QString developDiagnostics();
    QString pipelineSyncCounters();   // Help > Diagnostics > Pipeline sync counters
    /*  The keyword system at all four levels -- files, datamodel, catalog links
        and the authored vocabulary -- with the comparisons between them that
        every keyword fault so far has been. See the implementation. */
    QString keywordDiagnostics();
    void diagnosticsDevelop();
    void diagnosticsMain();
    /*  Shortcut coverage: every action with a key must be reachable from a menu.
        shortcutCoverage() builds the report; with reportFailures it also writes a
        SHORTCUT COVERAGE FAIL line per problem to stderr for --selftest / ctest. */
    void diagnosticsShortcuts();
    QString shortcutCoverage(bool reportFailures);
    void diagnosticsSelection();
    void diagnosticsWorkspaces();
    void diagnosticsGridView();
    void diagnosticsThumbView();
    void diagnosticsImageView();
    void diagnosticsInfoView();
    void diagnosticsTableView();
    void diagnosticsCompareView();
    void diagnosticsMetadata();
    void diagnosticsXMP();
    void diagnosticsMetadataCache();
    void diagnosticsImageCache();
    void diagnosticsPipelineSync();
    void diagnosticsMemory();
    void diagnosticsColors();
    void diagnosticsDataModel();
    void diagnosticsDataModelAllRows();
    void diagnosticsBlankRows();
    void diagnosticsEmbellish();
    void diagnosticsErrors();
    void diagnosticsFilters();
    void diagnosticsKeywords();
    void diagnosticsFSTree();
    void diagnosticsBookmarks();
    void diagnosticsPixmap();
    void diagnosticsThumb();
    void diagnosticsIngest();
    void toggleIngestProbe();
    void diagnosticsPanel();
    void togglePanelProbe();
    /*  Register every dock with the panel probe and arm it if the persisted flag or
        --panelprobe says so.  Called from the constructor, before the first show, which
        is the only place early enough to catch the startup sizing sequence. */
    void setupPanelProbe();
    /*  The panel probe's auditor: does the thumbView viewport still hold a whole icon
        cell?  Only MW can ask the delegate for the cell height. */
    QString panelProbeThumbAudit();
    QString panelProbeStripBlockers();      // docks at min height holding the strip
    void diagnosticsZoom();
    void diagnosticsReport(QString reportString, QString title = "Winnow Diagnostics");
    void allIssuesReport();
    void sessionIssuesReport();
    void logReport();
    void mailLogs();
    void mailReport(bool hideFolders);
    QString prepareReport(bool hideFolders);  // Log/Report/WinnowReport.txt
    void reportIssue();               // Help > Report issues or feedback: GitHub or email
    QString issueSystemInfo() const;  // version, OS, CPU, build date for a report

    // HTML Help
    void helpPerformanceTips();
    void helpFocusStackingTips();
    void helpPictures();          // Developed / Original / Camera, Show Edits, Compare
    void helpCaching();           // thumbnails, devPreviews, the image cache, the limits
    void helpKeywordList();       // the Keyword list, for someone new to keywords
    void helpTopic(const QString &name, const QString &label);  // Help > Topics entry

    void mediaReadSpeed();
    void findDuplicates();
    void reportHueCount();
    void generateMeanStack();

    // Focus Stack Utility
    QString fsMethod;
    bool fsRemoveTemp = true;
    bool fs8bit = true;
    bool fsLocalAlign = false;      // focus stack tile flow after ECC (FocusStack/fslocalalign.h)
    void focusStackFromSelection();

    // Image Merge (Main/mwimagemerge.cpp, ImageMerge/)
    HdrMergeJob *hdrMergeJob = nullptr;
    void hdrMergeFromSelection();
    void onHdrMergeStage(int cell, int cells, const QString &what);
    void onHdrMergeFinished(const HdrMergeJob::Result &result);
    PanoMergeJob *panoMergeJob = nullptr;
    void panoMergeFromSelection();
    void onPanoMergeStage(int cell, int cells, const QString &what);
    void onPanoMergeFinished(const PanoMergeJob::Result &result);
    bool mergeRunning() const;
    /* The new file into the folder view or the catalog, then msg (HDR and Panorama). */
    void mergeJoined(const QString &out, const QString &msg);
    bool askFocusStackGrouping(bool &autoGroup);
    void groupFocusStacks(QList<QStringList> &groups, const QStringList &paths,
                          bool autoGroup);
    void generateFocusStack(const QStringList paths, QString method,
                            const bool isLocal);
    void copyFocusStackWinnetPath();

    void scrollImageViewStressTest(int ms, int pauseCount, int msPauseDelay);
    void traverseFolderStressTestFromMenu();
    void traverseFolderStressTest(int msPerImage = 0, double secPerFolder = 0,
                                  bool uturn = true);
    void bounceFoldersStressTestFromMenu();
    void bounceFoldersStressTest(int msPerImage = 0, double secPerFolder = -1);
    template<typename T> void test2(T& io, int x);
    void ingestTest(QWidget *target);
    void testNewFileFormat();       // for debugging

    QString readSvgFileToString(const QString &filePath);

    QElapsedTimer testTime;
    bool testCrash = false;

    QByteArray geo;
    QByteArray sta;
    void toggleRory();
    void rory();

};
#endif // MAINWINDOW_H
